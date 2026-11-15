// File of the 1-Wire plugin (docs/clu-plugins.md 13.3): reads /plugins/onewire.json with lib/plugins/onewire_model
// in the cluplug task at start (before the ESP32 plugin takes its pins, so the bus pin is known), keeps the
// saved configuration for the web page and the settings backup, publishes the pins the buses take and hands
// a configuration to the cluio task.  The write itself goes through write_file() (the cluplug task).
//
// Thread safety: s_saved (about 90 B) is written by the cluplug task at start and by the HTTP handler after a
// save, read by any task, always under s_mu (bounded wait).  s_pending, s_scan, s_state, s_pins and
// s_loaded are std::atomic (internal RAM); s_loaded is set after s_saved and s_mu exist.

#include "plugins/onewire/onewire_plugin.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

#include <atomic>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "plugins/host/host_internal.h"

namespace plugins
{
namespace
{

constexpr const char *kTag = "onewire";

onewire_model::Config s_saved;
StaticSemaphore_t s_mu_buf;
SemaphoreHandle_t s_mu = nullptr;
std::atomic<bool> s_loaded{false};
std::atomic<bool> s_pending{false};
std::atomic<bool> s_scan{false};
std::atomic<uint8_t> s_state{static_cast<uint8_t>(BoardConfigState::Missing)};
// Pin each bus of the saved configuration takes (kNoPin: off or no bus at that index).  Four entries, the largest bus
// list of any board (a board with fewer buses keeps kNoPin in the rest: 2 B, cheaper than a generated initialiser).
constexpr std::size_t kPinSlots = 4;
static_assert(onewire_model::kBusMax <= kPinSlots, "s_pins holds every bus of the list");
std::atomic<uint8_t> s_pins[kPinSlots] = {onewire_model::kNoPin, onewire_model::kNoPin, onewire_model::kNoPin,
                                          onewire_model::kNoPin};

// Publishes the pins of `cfg` (every index; unused ones kNoPin).
void publish_pins(const onewire_model::Config &cfg)
{
  for (uint8_t i = 0; i < onewire_model::kBusMax; ++i)
  {
    const uint8_t pin = i < cfg.bus_count ? onewire_model::active_pin(cfg.buses[i]) : onewire_model::kNoPin;
    s_pins[i].store(pin, std::memory_order_release);
  }
}

// Board view of the pin check: the board tables with the board function modes in effect.
onewire_model::BoardView board_view(const board_model::BoardConfig &active)
{
  return onewire_model::BoardView{board::kSpec.id,    board::kSpec.pins,
                                  board::kSpec.pin_count, board::kSpec.functions,
                                  board::kSpec.function_count, active.mode, board::kSpec.bus_max.onewire};
}

// Reads and parses the file into `out` (defaults unless Loaded).
BoardConfigState read_file(onewire_model::Config &out)
{
  onewire_model::config_defaults(out);
  if (!core_fs::is_mounted())
  {
    return BoardConfigState::NoFiles;
  }
  if (!core_fs::present(kOneWireConfigPath))
  {
    // No file: the factory 1-Wire buses of the board spec (board::kSpec), off.
    onewire_model::config_from_spec(board::kSpec, out);
    return BoardConfigState::Missing;
  }
  File file = LittleFS.open(kOneWireConfigPath, "r");
  if (!file)
  {
    LOGE(kTag, "%s: open failed", kOneWireConfigPath);
    return BoardConfigState::ReadError;
  }
  JsonDocument doc(psram::json());
  const DeserializationError err = deserializeJson(doc, file);
  file.close();
  if (err == DeserializationError::NoMemory)
  {
    LOGE(kTag, "%s: no memory to parse", kOneWireConfigPath);
    return BoardConfigState::ReadError;
  }
  if (err)
  {
    LOGW(kTag, "%s: not JSON (%s), plugin off", kOneWireConfigPath, err.c_str());
    return BoardConfigState::Invalid;
  }
  onewire_model::Config parsed;
  const onewire_model::ConfigResult r =
      onewire_model::parse_config(doc.as<JsonVariantConst>(), board_view(board_config_active()), parsed);
  if (r.error == onewire_model::ConfigError::Ok)
  {
    out = parsed;
    return BoardConfigState::Loaded;
  }
  if (r.error == onewire_model::ConfigError::File && r.file == InstanceFileError::WrongBoard)
  {
    LOGW(kTag, "%s: made for another board, plugin off", kOneWireConfigPath);
    return BoardConfigState::OtherBoard;
  }
  LOGW(kTag, "%s: invalid (error %u, pin check %u), plugin off", kOneWireConfigPath, static_cast<unsigned>(r.error),
       static_cast<unsigned>(r.pin));
  return BoardConfigState::Invalid;
}

} // namespace

namespace onewire
{

// Creates the mutex, loads the file, publishes the pins and raises the hand-off for the cluio task.
void load_config()
{
  s_mu = xSemaphoreCreateMutexStatic(&s_mu_buf);
  onewire_model::Config loaded;
  const BoardConfigState state = read_file(loaded);
  s_saved = loaded;
  s_state.store(static_cast<uint8_t>(state), std::memory_order_release);
  publish_pins(loaded);
  s_pending.store(true, std::memory_order_release);
  s_loaded.store(true, std::memory_order_release);
  LOGI(kTag, "config: %s, %u bus(es)", board_config_state_name(state), static_cast<unsigned>(loaded.bus_count));
}

// The hand-off flag (after the start load).
bool config_pending()
{
  return s_loaded.load(std::memory_order_acquire) && s_pending.load(std::memory_order_acquire);
}

// Copy under the mutex; the flag stays when the mutex is busy (the next loop tries again).
bool take_pending_config(onewire_model::Config &out)
{
  if (!s_loaded.load(std::memory_order_acquire) || !s_pending.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kOneWireViewLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  out = s_saved;
  s_pending.store(false, std::memory_order_release);
  return true;
}

// Clears the request it reports.
bool take_scan_request()
{
  return s_scan.exchange(false, std::memory_order_acq_rel);
}

} // namespace onewire

// Copy under the mutex; the defaults before the load or while the mutex is busy.
bool onewire_config_saved(onewire_model::Config &out)
{
  onewire_model::config_defaults(out);
  if (!s_loaded.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kOneWireViewLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  out = s_saved;
  return true;
}

// Load state of the file at start.
BoardConfigState onewire_config_state()
{
  return static_cast<BoardConfigState>(s_state.load(std::memory_order_acquire));
}

// The pins of the configuration in effect for the ESP32 plugin (taken even while a bus has a conflict).
bool onewire_pin_taken(uint8_t gpio)
{
  if (gpio == onewire_model::kNoPin)
  {
    return false;
  }
  for (const std::atomic<uint8_t> &pin : s_pins)
  {
    if (pin.load(std::memory_order_acquire) == gpio)
    {
      return true;
    }
  }
  return false;
}

// Stores the saved configuration, publishes its pins and raises the hand-off flag (the file is written).
bool note_onewire_config_saved(const onewire_model::Config &config)
{
  if (!s_loaded.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kCluPlugFileWaitMs));
  if (!lock.locked())
  {
    LOGE(kTag, "config saved but not handed over (mutex busy); applies after a restart");
    return false;
  }
  s_saved = config;
  publish_pins(config);
  s_pending.store(true, std::memory_order_release);
  host::bump_board_rev();
  return true;
}

// Raised for the cluio task; refused while no bus is on in the saved configuration.
bool onewire_request_scan()
{
  bool any = false;
  for (const std::atomic<uint8_t> &pin : s_pins)
  {
    any = any || pin.load(std::memory_order_acquire) != onewire_model::kNoPin;
  }
  if (!any)
  {
    return false;
  }
  s_scan.store(true, std::memory_order_release);
  return true;
}

} // namespace plugins

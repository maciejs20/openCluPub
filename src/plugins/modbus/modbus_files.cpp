// Files of the Modbus channel plugin (docs/clu-plugins.md 16): reads /plugins/modbus.json with
// lib/plugins/modbus_model at the start of the cluio task, keeps the saved configuration for the web page and hands a
// configuration saved from the web page to the cluio task.  The writes go through write_file() (the cluplug task).
//
// Thread safety: *s_saved is written by the cluio task at start and by the HTTP handler after a save, read by any
// task, always under s_mu (bounded wait).  s_pending and s_state are std::atomic (load/store only); s_loaded is set
// after *s_saved and s_mu exist.

#include "plugins/modbus/modbus_plugin.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

#include <atomic>
#include <new>
#include <string>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"

namespace plugins
{
namespace
{

constexpr const char *kTag = "modbus";

modbus_model::Config *s_saved = nullptr; // PSRAM, allocated once at start
StaticSemaphore_t s_mu_buf;
SemaphoreHandle_t s_mu = nullptr;
std::atomic<bool> s_loaded{false};
std::atomic<bool> s_pending{false};
std::atomic<uint8_t> s_state{static_cast<uint8_t>(BoardConfigState::Missing)};

// Operating limit of the channel file (the board limit).
constexpr modbus_model::Limits kLimits{cfg::kModbusMaxChannels};

// The board limit must fit the structure, and the largest file the file and request-body limit.
static_assert(cfg::kModbusMaxChannels <= modbus_model::kChannelCap, "kModbusMaxChannels above the structure bound");
// A board build that lowers the structure bound (MODBUS_MODEL_CHANNEL_CAP in its board.ini) lowers it to its limit.
static_assert(modbus_model::kChannelCap == 32 || modbus_model::kChannelCap == cfg::kModbusMaxChannels,
              "MODBUS_MODEL_CHANNEL_CAP differs from the board limit modbus_channels");
static_assert(modbus_model::config_text_max(kLimits, std::char_traits<char>::length(board::kSpec.id)) + 1 <=
                  cfg::kModbusFileMaxBytes,
              "the largest Modbus channel file does not fit kModbusFileMaxBytes");

// Reads and parses the file into `out` (defaults unless Loaded).
BoardConfigState read_file(modbus_model::Config &out)
{
  modbus_model::config_defaults(out);
  if (!core_fs::is_mounted())
  {
    return BoardConfigState::NoFiles;
  }
  if (!core_fs::present(kModbusConfigPath))
  {
    return BoardConfigState::Missing;
  }
  File file = LittleFS.open(kModbusConfigPath, "r");
  if (!file)
  {
    LOGE(kTag, "%s: open failed", kModbusConfigPath);
    return BoardConfigState::ReadError;
  }
  JsonDocument doc(psram::json());
  const DeserializationError err = deserializeJson(doc, file);
  file.close();
  if (err == DeserializationError::NoMemory)
  {
    LOGE(kTag, "%s: no memory to parse", kModbusConfigPath);
    return BoardConfigState::ReadError;
  }
  if (err)
  {
    LOGW(kTag, "%s: not JSON (%s), no channels", kModbusConfigPath, err.c_str());
    return BoardConfigState::Invalid;
  }
  const modbus_model::ConfigResult r =
      modbus_model::parse_config(doc.as<JsonVariantConst>(), board::kSpec.id, kLimits, out);
  if (r.error == modbus_model::ConfigError::Ok)
  {
    return BoardConfigState::Loaded;
  }
  modbus_model::config_defaults(out);
  if (r.error == modbus_model::ConfigError::File && r.file == InstanceFileError::WrongBoard)
  {
    LOGW(kTag, "%s: made for another board, no channels", kModbusConfigPath);
    return BoardConfigState::OtherBoard;
  }
  LOGW(kTag, "%s: invalid (error %u, channel %u), no channels", kModbusConfigPath, static_cast<unsigned>(r.error),
       static_cast<unsigned>(r.channel));
  return BoardConfigState::Invalid;
}

} // namespace

namespace modbus
{

// Mutex, saved copy (PSRAM first), file read into it; the copy is handed to the plugin like a save.  Logs the state
// once.  The copy stays for the whole run: the web page edits the channels also while none are configured.
BoardConfigState load_config()
{
  s_mu = xSemaphoreCreateMutexStatic(&s_mu_buf);
  void *mem = psram::allocate(sizeof(modbus_model::Config), "modbus config copy", kTag);
  if (mem == nullptr)
  {
    LOGE(kTag, "config copy alloc failed: the web page shows no channels, saves are refused");
    s_state.store(static_cast<uint8_t>(BoardConfigState::ReadError), std::memory_order_release);
    return BoardConfigState::ReadError;
  }
  s_saved = new (mem) modbus_model::Config();
  const BoardConfigState state = read_file(*s_saved);
  s_state.store(static_cast<uint8_t>(state), std::memory_order_release);
  s_loaded.store(true, std::memory_order_release);
  s_pending.store(true, std::memory_order_release);
  LOGI(kTag, "modbus config: %s, %u channels", board_config_state_name(state), static_cast<unsigned>(s_saved->count));
  return state;
}

// The hand-off flag.
bool config_pending()
{
  return s_pending.load(std::memory_order_acquire);
}

// Copies the saved configuration when the flag is up and the mutex free; otherwise the next loop.
bool take_pending_config(modbus_model::Config &out)
{
  if (!s_pending.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kModbusViewLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  out = *s_saved;
  s_pending.store(false, std::memory_order_release);
  return true;
}

// Only the flag: the saved copy is still the configuration to apply.
void retry_pending_config()
{
  s_pending.store(true, std::memory_order_release);
}

} // namespace modbus

// The board limit (kLimits above).
modbus_model::Limits modbus_limits()
{
  return kLimits;
}

// Copy under the mutex; defaults before the start or while the mutex is busy.
bool modbus_config_saved(modbus_model::Config &out)
{
  if (!s_loaded.load(std::memory_order_acquire))
  {
    modbus_model::config_defaults(out);
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kModbusViewLockWaitMs));
  if (!lock.locked())
  {
    modbus_model::config_defaults(out);
    return false;
  }
  out = *s_saved;
  return true;
}

// Load state at start.
BoardConfigState modbus_config_state()
{
  return static_cast<BoardConfigState>(s_state.load(std::memory_order_acquire));
}

// Stores the saved configuration and raises the hand-off flag; the handler waits for the mutex at most
// cfg::kCluPlugFileWaitMs.
bool note_modbus_config_saved(const modbus_model::Config &config)
{
  if (!s_loaded.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kCluPlugFileWaitMs));
  if (!lock.locked())
  {
    LOGE(kTag, "modbus config saved but not handed over (mutex busy); applies after a restart");
    return false;
  }
  *s_saved = config;
  s_pending.store(true, std::memory_order_release);
  return true;
}

} // namespace plugins

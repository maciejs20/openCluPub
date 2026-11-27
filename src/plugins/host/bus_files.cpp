// Bus files of the plugin host (docs/clu-plugins.md 4.3, formats in docs/api.md): reads /plugins/rs485-<n>.json,
// /plugins/i2c.json and /plugins/pcf<n>.json with lib/plugins/plugins_model (bus_config.h) in the cluplug task at
// start, keeps the saved lists for the web page and the settings backup, counts the board revision and builds the
// claims of all plugins for check_resources() (resource_view()).  A missing kind takes the default buses of the
// board.  The own I2C buses and the expanders run in the PCF857x plugin (src/plugins/pcf857x/, applied live on a
// revision change); the RS485 buses run in the RS485 transport (src/plugins/rs485/, applied live on a revision
// change).  In the GATE identity the first RS485 bus is always enabled (Z-551): a stored file with it off is corrected
// in the loaded copy at start (the file itself changes with the next save).
//
// Thread safety: *s_saved (PSRAM, allocated once at start) is written by the cluplug task at start and by an HTTP
// handler after a save, read by any task, always under s_mu (bounded wait).  s_loaded, s_state and s_rev are
// std::atomic in internal RAM (s_rev uses fetch_add); s_loaded is set after s_saved and s_mu exist.

#include "plugins/plugins.h"
#include "plugins/host/host_internal.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

#include <atomic>
#include <cstdio>
#include <new>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "grenton/grenton.h"

namespace plugins
{
namespace
{

constexpr const char *kTag = "cluplug";

board_model::BusesConfig *s_saved = nullptr;
StaticSemaphore_t s_mu_buf;
SemaphoreHandle_t s_mu = nullptr;
std::atomic<bool> s_loaded{false};
std::atomic<uint8_t> s_state{static_cast<uint8_t>(BoardConfigState::Missing)};
std::atomic<uint16_t> s_rev{1};

// Reads `path` into `doc`: Loaded, Missing, ReadError or Invalid (not JSON).
BoardConfigState read_doc(const char *path, JsonDocument &doc)
{
  if (!core_fs::present(path))
  {
    return BoardConfigState::Missing;
  }
  File file = LittleFS.open(path, "r");
  if (!file)
  {
    LOGE(kTag, "%s: open failed", path);
    return BoardConfigState::ReadError;
  }
  const DeserializationError err = deserializeJson(doc, file);
  file.close();
  if (err)
  {
    LOGW(kTag, "%s: not JSON (%s), bus left out", path, err.c_str());
    return err == DeserializationError::NoMemory ? BoardConfigState::ReadError : BoardConfigState::Invalid;
  }
  return BoardConfigState::Loaded;
}

// State of a parse result: Loaded, OtherBoard or Invalid (logged once at start).
BoardConfigState parse_state(const char *path, const board_model::BusResult &r)
{
  if (r.error == board_model::BusError::Ok)
  {
    return BoardConfigState::Loaded;
  }
  const bool other = r.error == board_model::BusError::OtherBoard;
  LOGW(kTag, "%s: %s (%s), bus left out", path, other ? "other board" : "invalid", r.field);
  return r.error == board_model::BusError::OtherBoard ? BoardConfigState::OtherBoard : BoardConfigState::Invalid;
}

// The worse of two load states: any failure wins over Loaded, Loaded wins over Missing.
BoardConfigState worse(BoardConfigState a, BoardConfigState b)
{
  if (b == BoardConfigState::Missing)
  {
    return a;
  }
  if (a == BoardConfigState::Missing || a == BoardConfigState::Loaded)
  {
    return b;
  }
  return a;
}

// RS485 files 1..kMaxRs485Buses in order; the first missing number ends the list, an invalid file stays as a
// disabled placeholder (Z-863 A4-06).  No file: the defaults stay.  The
// files replace the defaults entry by entry (the stack holds one bus, never a whole configuration).
BoardConfigState load_rs485(board_model::BusesConfig &cfg, JsonDocument &doc)
{
  BoardConfigState state = BoardConfigState::Missing;
  uint8_t count = 0;
  char path[cfg::kCluPlugFilePathMax] = {};
  for (uint8_t i = 0; i < board_model::kMaxRs485Buses; ++i)
  {
    rs485_path(i, path, sizeof path);
    doc.clear();
    const BoardConfigState read = read_doc(path, doc);
    if (read == BoardConfigState::Missing)
    {
      break;
    }
    char id[board_model::kBusIdMax + 1] = {};
    std::snprintf(id, sizeof id, "rs485-%u", static_cast<unsigned>(i + 1));
    board_model::Rs485Bus bus;
    const BoardConfigState got =
        read != BoardConfigState::Loaded
            ? read
            : parse_state(path, board_model::parse_rs485_file(doc.as<JsonVariantConst>(), board::kSpec.id, id, bus));
    if (got != BoardConfigState::Loaded)
    {
      // Kept at its position (Z-863 A4-06): the next bus never takes this one's id.
      board_model::rs485_placeholder(i, bus);
    }
    cfg.rs485[count++] = bus;
    state = worse(state, got);
  }
  if (state != BoardConfigState::Missing)
  {
    cfg.rs485_count = count;
  }
  return state;
}

// The I2C file; without it the defaults stay.  An invalid file leaves no own bus.
BoardConfigState load_i2c(board_model::BusesConfig &cfg, JsonDocument &doc)
{
  doc.clear();
  const BoardConfigState read = read_doc(kI2cBusesPath, doc);
  if (read == BoardConfigState::Missing)
  {
    return read;
  }
  const BoardConfigState got =
      read != BoardConfigState::Loaded
          ? read
          : parse_state(kI2cBusesPath, board_model::parse_i2c_file(doc.as<JsonVariantConst>(), board::kSpec.id, cfg));
  if (got != BoardConfigState::Loaded)
  {
    cfg.i2c_count = 0;
  }
  return got;
}

// Expander files 1..kBuildExpanderPlugins in order (after the I2C buses: an expander names its bus); a board without
// operator expanders reads none.
BoardConfigState load_expanders(board_model::BusesConfig &cfg, JsonDocument &doc)
{
  BoardConfigState state = BoardConfigState::Missing;
  char path[cfg::kCluPlugFilePathMax] = {};
  cfg.expander_count = 0;
  for (uint8_t i = 0; i < kBuildExpanderPlugins; ++i)
  {
    expander_path(i, path, sizeof path);
    doc.clear();
    const BoardConfigState read = read_doc(path, doc);
    if (read == BoardConfigState::Missing)
    {
      break;
    }
    char id[board_model::kBusIdMax + 1] = {};
    std::snprintf(id, sizeof id, "pcf%u", static_cast<unsigned>(i + 1));
    board_model::Expander &e = cfg.expanders[cfg.expander_count];
    const BoardConfigState got =
        read != BoardConfigState::Loaded
            ? read
            : parse_state(path, board_model::parse_expander_file(doc.as<JsonVariantConst>(), board::kSpec.id, id, cfg,
                                                                 e));
    cfg.expander_count = static_cast<uint8_t>(cfg.expander_count + (got == BoardConfigState::Loaded ? 1 : 0));
    state = worse(state, got);
  }
  return state;
}

// GATE MODBUS identity (Z-551; never in a gatealarm image, which has no RS-485): the first RS485 bus, the port of the
// GATE objects, is enabled in the loaded copy; one log line
// when it was off (board defaults) or missing.  Cluplug task at start.
void force_gate_rs485(board_model::BusesConfig &cfg)
{
  if (!grenton::kGateAvailable || !grenton::gate_mode() || board_model::rs485_first_enabled(cfg))
  {
    return;
  }
  // The defaults in PSRAM: a BusesConfig (about 0.9 KB) does not belong on the cluplug stack.
  const psram::Array<board_model::BusesConfig> defaults = psram::make_array<board_model::BusesConfig>(1);
  if (!defaults)
  {
    LOGE(kTag, "GATE: rs485-1 is off and the defaults could not be allocated");
    return;
  }
  board_model::BusesConfig &def = *new (&defaults[0]) board_model::BusesConfig();
  board_model::buses_defaults(board::kSpec, def);
  if (board_model::force_first_rs485(def, cfg))
  {
    LOGW(kTag, "GATE: rs485-1 was off - enabled (stored file corrected in memory)");
  }
  else
  {
    LOGE(kTag, "GATE: no rs485-1 bus configured and no board default - the Modbus objects have no port");
  }
}

// Copy of the saved lists under the mutex; false while busy or before the load.
bool copy_saved(board_model::BusesConfig &out)
{
  if (!s_loaded.load(std::memory_order_acquire) || s_saved == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kCluPlugFileWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  out = *s_saved;
  return true;
}

} // namespace

namespace host
{

// Defaults of the board, then the files over them.
void load_bus_files()
{
  s_mu = xSemaphoreCreateMutexStatic(&s_mu_buf);
  void *mem = psram::allocate(sizeof(board_model::BusesConfig), "bus config copy", kTag);
  if (mem == nullptr)
  {
    LOGE(kTag, "bus config copy alloc failed: the web page shows the defaults, saves are refused");
    note_start_fault(StartFault::BoardCopyNoMemory);
    return;
  }
  s_saved = new (mem) board_model::BusesConfig();
  board_model::buses_defaults(board::kSpec, *s_saved);
  BoardConfigState state = BoardConfigState::Missing;
  if (core_fs::is_mounted())
  {
    JsonDocument doc(psram::json());
    state = worse(state, load_rs485(*s_saved, doc));
    state = worse(state, load_i2c(*s_saved, doc));
    state = worse(state, load_expanders(*s_saved, doc));
  }
  else
  {
    state = BoardConfigState::NoFiles;
  }
  force_gate_rs485(*s_saved);
  s_state.store(static_cast<uint8_t>(state), std::memory_order_release);
  s_loaded.store(true, std::memory_order_release);
  LOGI(kTag, "bus files: %s, rs485 %u, i2c %u, expanders %u", board_config_state_name(state),
       static_cast<unsigned>(s_saved->rs485_count), static_cast<unsigned>(s_saved->i2c_count),
       static_cast<unsigned>(s_saved->expander_count));
}

// Wraps at 65535 like any counter; the page only compares for equality.
void bump_board_rev()
{
  s_rev.fetch_add(1, std::memory_order_acq_rel);
}

} // namespace host

// The list storage of plugins_model (BOARD_MODEL_*_CAP of board.ini) holds what the board allows, and a board that
// lowers it lowers it to exactly that (at least one entry): no copies sized for more than the board has.
constexpr uint8_t one_or(uint8_t n)
{
  return n > 0 ? n : 1;
}
static_assert(board_model::kMaxOneWireBuses == 4 ||
                  board_model::kMaxOneWireBuses == one_or(board::kSpec.bus_max.onewire),
              "BOARD_MODEL_ONEWIRE_BUS_CAP differs from bus_max.onewire");
static_assert(board_model::kMaxRs485Buses == 2 || board_model::kMaxRs485Buses == one_or(board::kSpec.bus_max.uart),
              "BOARD_MODEL_RS485_BUS_CAP differs from bus_max.uart");
static_assert(board_model::kMaxI2cBuses == 2 || board_model::kMaxI2cBuses == one_or(board::kSpec.bus_max.i2c_own),
              "BOARD_MODEL_I2C_BUS_CAP differs from bus_max.i2c_own");
static_assert(board_model::kMaxExpanders == 8 || board_model::kMaxExpanders == one_or(kBuildExpanderPlugins),
              "BOARD_MODEL_EXPANDER_CAP differs from the operator expanders of the board");
static_assert(board::kSpec.bus_max.onewire <= board_model::kMaxOneWireBuses &&
                  board::kSpec.bus_max.uart <= board_model::kMaxRs485Buses &&
                  board::kSpec.bus_max.i2c_own <= board_model::kMaxI2cBuses &&
                  kBuildExpanderPlugins <= board_model::kMaxExpanders,
              "a bus list storage below the board's bus_max");

// The build's plugins against the board's bus_max; own I2C buses and expanders only with the i2c_expander feature,
// RS485 buses only with the rs485 and modbus features (the transport of src/plugins/rs485/).
board_model::ResourceLimits build_limits()
{
  constexpr bool kI2c = board::kFeatures.i2c_expander;
  constexpr bool kUart = board::kFeatures.rs485 && board::kFeatures.modbus;
  return board_model::build_limits(board::kSpec, kUart ? kBuildUartPlugins : 0, kBuildOneWirePlugins,
                                   kI2c ? kBuildI2cPlugins : 0,
                                   kI2c ? kBuildExpanderPlugins : 0);
}

// Position + 1 in the name.
void rs485_path(uint8_t index, char *out, size_t cap)
{
  std::snprintf(out, cap, "/plugins/rs485-%u.json", static_cast<unsigned>(index + 1));
}

// Position + 1 in the name.
void expander_path(uint8_t index, char *out, size_t cap)
{
  std::snprintf(out, cap, "/plugins/pcf%u.json", static_cast<unsigned>(index + 1));
}

// The defaults of the board when the copy is not available.
bool buses_saved(board_model::BusesConfig &out)
{
  if (copy_saved(out))
  {
    return true;
  }
  board_model::buses_defaults(board::kSpec, out);
  return false;
}

// Stores the lists (the 1-Wire list is not kept here) and changes the revision.
bool note_buses_saved(const board_model::BusesConfig &cfg)
{
  if (!s_loaded.load(std::memory_order_acquire) || s_saved == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kCluPlugFileWaitMs));
  if (!lock.locked())
  {
    LOGE(kTag, "bus config saved but not recorded (mutex busy)");
    return false;
  }
  *s_saved = cfg;
  s_saved->onewire_count = 0;
  host::bump_board_rev();
  return true;
}

// Load state at start.
BoardConfigState buses_config_state()
{
  return static_cast<BoardConfigState>(s_state.load(std::memory_order_acquire));
}

// Current revision.
uint16_t board_rev()
{
  return s_rev.load(std::memory_order_acquire);
}

// Saved lists, the 1-Wire file as the 1-Wire list (with the 1-Wire plugin), the ESP32 channels; claims ESP32 first
// (the existing owner).
bool resource_view(ResourceView &out)
{
  const bool buses_ok = copy_saved(out.buses);
  if (!buses_ok)
  {
    board_model::buses_defaults(board::kSpec, out.buses);
  }
  // Without the 1-Wire plugin there is no 1-Wire file: the list keeps what the bus file holds.
  bool onewire_ok = true;
  if constexpr (board::kFeatures.onewire)
  {
    onewire_ok = onewire_config_saved(out.onewire);
    onewire_model::config_to_buses(out.onewire, out.buses);
  }
  out.esp32 = esp32_config_saved();
  // Only the counts: a ClaimSet{} temporary would put 1.5 KB on the caller's stack.
  out.claims.claim_count = 0;
  out.claims.group_count = 0;
  return buses_ok && onewire_ok && board_model::claims_add_esp32(out.esp32, out.claims) &&
         board_model::claims_add_buses(out.buses, out.claims);
}

} // namespace plugins

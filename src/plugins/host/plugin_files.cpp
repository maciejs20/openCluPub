// Plugin configuration files of the host (docs/clu-plugins.md 4.2, 4.7): reads /plugins/esp32.json
// at start with the lib/plugins/plugins_model parser, lists the other files of /plugins/ (a file of an
// unknown type stays on disk and is shown as an irregularity), keeps the saved ESP32 configuration
// for the web page and the settings backup, and hands a configuration saved from the web page to the
// cluplug task.
//
// Thread safety: *s_saved is written by the cluplug task at start and by the HTTP handler after a
// save, read by any task, always under s_mu (bounded wait).  s_pending is the hand-off flag
// (std::atomic).  s_state and s_file_issues / s_file_issue_count are written once by the cluplug
// task at start before s_listed is set; readers check s_listed first.

#include "plugins/plugins.h"
#include "plugins/host/host_internal.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

#include <atomic>
#include <new>
#include <cstdio>
#include <cstring>

#include "grenton_devices.h"

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "plugins/host/json_file.h"
#include "core/psram.h"
#include "core/rtos_lock.h"

namespace plugins
{
namespace
{

constexpr const char *kTag = "cluplug";

// Directory of the plugin files and the suffix of a plugin file.
constexpr char kDir[] = "/plugins";
constexpr char kJsonSuffix[] = ".json";

// Types of the registry (docs/clu-plugins.md 4.2): the built-in ESP32 plugin, the MQTT channel plugin (only where the
// board links it, not in the gatealarm image: an instance file of type "mqtt" in an image without it is an unknown
// type; the ESP32 id stands in for the slot, the list takes no null), 1-Wire and Modbus plugins.  /plugins/mqtt.json
// itself is never classified (owned_elsewhere): a leftover one in the gatealarm image stays on disk unread and
// unlisted, and works again after a return to a full image (an update keeps the data).
const char *const kKnownTypes[] = {kEsp32PluginId, kMqttChannels ? mqtt_model::kPluginId : kEsp32PluginId,
                                   onewire_model::kPluginId, modbus_model::kPluginId};

// Saved configuration, allocated once at start (PSRAM first); nullptr until then or without memory.
Esp32Config *s_saved = nullptr;
StaticSemaphore_t s_mu_buf;
SemaphoreHandle_t s_mu = nullptr;
std::atomic<bool> s_pending{false};
std::atomic<uint8_t> s_state{static_cast<uint8_t>(BoardConfigState::Missing)};

PluginFileIssue s_file_issues[cfg::kCluPlugFileIssueMax] = {};
uint8_t s_file_issue_count = 0;
std::atomic<bool> s_listed{false};

// The board has locked bindings (Z-794): only then the lock code of plugins_model is called and linked
// (op. 2026-10-23).
constexpr bool kLockedBindings = board_model::has_locked_binding(board::kModuleSet);

// Default configuration of this board: the board's channels, with the inputs of a fixed module set enabled when the
// spec asks for it (ModuleSet::factory_inputs, Z-717) and the channels of locked bindings in their wired mode (Z-794).
Esp32Config defaults()
{
  Esp32Config cfg;
  esp32_config_defaults(board::kSpec.pins, board::kSpec.pin_count, board::kSpec.functions,
                        board::kSpec.function_count, cfg);
  if constexpr (board::kModuleSet.count > 0 && board::kModuleSet.factory_inputs)
  {
    esp32_enable_fixed_inputs(cfg, board::kModuleSet, &grenton::devices::port_is_input, board::kSpec.pins,
                              board::kSpec.pin_count);
  }
  if constexpr (kLockedBindings)
  {
    esp32_apply_locked(cfg, board::kModuleSet, &grenton::devices::port_is_input, board::kSpec.pins,
                       board::kSpec.pin_count);
  }
  return cfg;
}

// Reads and parses /plugins/esp32.json.  Pins of board functions are checked as in mode "gpio": a
// channel the active mode makes unavailable is an irregularity of the plugin, not of the file.
// Returns the load state; `out` holds the defaults unless Loaded; `legacy` is true for a loaded file written
// with the old debounce default (no "debounce_default_ms").
BoardConfigState read_esp32(Esp32Config &out, bool &legacy)
{
  legacy = false;
  out = defaults();
  JsonDocument doc(psram::json());
  const BoardConfigState read = load_json_file(kEsp32Path, doc, kTag, "channels off");
  if (read != BoardConfigState::Loaded)
  {
    return read;
  }
  const Esp32ConfigResult r = esp32_config_parse(doc.as<JsonVariantConst>(), board::kSpec.id,
                                                 board::kSpec.pins, board::kSpec.pin_count,
                                                 board::kSpec.functions, board::kSpec.function_count,
                                                 nullptr, out);
  if (r.error == Esp32ConfigError::Ok)
  {
    legacy = r.legacy_debounce;
    // A file edited by hand against the board wiring: the locked channels take their wired mode again (Z-794).
    if constexpr (kLockedBindings)
    {
      if (esp32_apply_locked(out, board::kModuleSet, &grenton::devices::port_is_input, board::kSpec.pins,
                             board::kSpec.pin_count) > 0)
      {
        LOGW(kTag, "%s: locked board channels restored to their wired mode", kEsp32Path);
      }
    }
    return BoardConfigState::Loaded;
  }
  // Locked board I/O keeps its factory configuration while the file is irregular; other boards keep channels off.
  if constexpr (kLockedBindings)
  {
    esp32_load_result(r, board::kSpec.pins, board::kSpec.pin_count, board::kSpec.functions,
                      board::kSpec.function_count, board::kModuleSet, &grenton::devices::port_is_input, out);
  }
  if (r.error == Esp32ConfigError::File && r.file == InstanceFileError::WrongBoard)
  {
    LOGW(kTag, "%s: made for another board, factory channels", kEsp32Path);
    return BoardConfigState::OtherBoard;
  }
  LOGW(kTag, "%s: invalid (error %u, channel %u, field %u), factory channels", kEsp32Path,
       static_cast<unsigned>(r.error), static_cast<unsigned>(r.channel), static_cast<unsigned>(r.field));
  return BoardConfigState::Invalid;
}

// One-time migration of a file written when the debounce default was 20 ms (operator 2026-10-14, N-7): channels
// with exactly 20 get 0, the file is saved once with the new marker, so it is never migrated again; one log line.
// A failed save keeps the migrated values in effect and tries again at the next start.
void migrate_esp32_debounce(Esp32Config &cfg)
{
  const uint8_t changed = esp32_migrate_debounce(cfg);
  psram::Array<char> text = psram::make_array<char>(cfg::kCluPlugFileMaxBytes);
  if (!text)
  {
    LOGE(kTag, "%s: debounce migration: no memory for the file text", kEsp32Path);
    return;
  }
  JsonDocument doc(psram::json());
  const size_t n = esp32_config_write(cfg, board::kSpec.id, doc, text.get(), cfg::kCluPlugFileMaxBytes);
  const bool saved = n > 0 && host::write_file_now(kEsp32Path, text.get(), n);
  LOGI(kTag, "%s: debounce 20 ms -> 0 on %u channels (one-time migration), file %s", kEsp32Path,
       static_cast<unsigned>(changed), saved ? "saved" : "NOT saved");
}

// Classifies one other file of the directory at `path` ("/plugins/pcf1.json").
InstanceIssue classify_file(const char *path)
{
  File file = LittleFS.open(path, "r");
  if (!file)
  {
    return InstanceIssue::NotObject;
  }
  JsonDocument doc(psram::json());
  const DeserializationError err = deserializeJson(doc, file);
  file.close();
  if (err)
  {
    return InstanceIssue::NotObject;
  }
  return classify_instance_file(doc.as<JsonVariantConst>(), board::kSpec.id, kKnownTypes,
                                sizeof kKnownTypes / sizeof kKnownTypes[0]);
}

// True for a file of the bus lists (bus_files.cpp): i2c.json, rs485-<n>.json and pcf<n>.json of a number in range.
bool is_bus_file(const char *path)
{
  char bus[cfg::kCluPlugFilePathMax] = {};
  for (uint8_t i = 0; i < board_model::kMaxRs485Buses; ++i)
  {
    rs485_path(i, bus, sizeof bus);
    if (std::strcmp(path, bus) == 0)
    {
      return true;
    }
  }
  for (uint8_t i = 0; i < board_model::kMaxExpanders; ++i)
  {
    expander_path(i, bus, sizeof bus);
    if (std::strcmp(path, bus) == 0)
    {
      return true;
    }
  }
  return std::strcmp(path, kI2cBusesPath) == 0;
}

// True for a file of /plugins/ another reader owns: board.json, esp32.json, mqtt.json, onewire.json, modbus.json,
// onewire-cal.json and the bus files (see list_directory()).
bool owned_elsewhere(const char *path)
{
  return std::strcmp(path, kBoardConfigPath) == 0 || std::strcmp(path, kEsp32Path) == 0 ||
         std::strcmp(path, kMqttConfigPath) == 0 || std::strcmp(path, kOneWireConfigPath) == 0 ||
         std::strcmp(path, kModbusConfigPath) == 0 || std::strcmp(path, kOneWireCalPath) == 0 || is_bus_file(path);
}

// True when directory entry `name` (`len` characters) is a "<id>.json" file, not a directory.
bool is_json_file(const char *name, std::size_t len, bool is_dir)
{
  const std::size_t sfx = sizeof kJsonSuffix - 1;
  return !is_dir && len > sfx && std::strcmp(name + len - sfx, kJsonSuffix) == 0;
}

// Lists /plugins/: every "<id>.json" except board.json, esp32.json, mqtt.json and modbus.json (read by the cluio
// task), onewire.json (onewire_files.cpp), onewire-cal.json (onewire_cal.cpp, read by the cluio task) and the bus
// files (bus_files.cpp) is classified; a file that is not a working plugin is kept on the issue list (at most
// cfg::kCluPlugFileIssueMax, the rest only in the log).  Temporary files of an interrupted write (".tmp") are not
// plugin files.
void list_directory()
{
  if (!core_fs::is_mounted())
  {
    return;
  }
  File dir = LittleFS.open(kDir);
  if (!dir || !dir.isDirectory())
  {
    return;
  }
  char path[cfg::kCluPlugFilePathMax] = {};
  for (File f = dir.openNextFile(); f; f = dir.openNextFile())
  {
    // The framework frees the entry path in close(): copy the name first and use only the copy.
    char name[cfg::kCluPlugFilePathMax] = {};
    const char *raw = f.name();
    const bool fits = raw != nullptr && std::strlen(raw) < sizeof name;
    if (fits)
    {
      std::memcpy(name, raw, std::strlen(raw) + 1);
    }
    const bool is_dir = f.isDirectory();
    f.close();
    if (!fits)
    {
      LOGW(kTag, "plugin directory entry name too long or missing");
      continue;
    }
    const std::size_t len = std::strlen(name);
    const std::size_t sfx = sizeof kJsonSuffix - 1;
    if (!is_json_file(name, len, is_dir))
    {
      continue;
    }
    if (std::snprintf(path, sizeof path, "%s/%s", kDir, name) >= static_cast<int>(sizeof path))
    {
      LOGW(kTag, "plugin file name too long: %s", name);
      continue;
    }
    if (owned_elsewhere(path))
    {
      continue;
    }
    const InstanceIssue issue = classify_file(path);
    LOGW(kTag, "plugin file %s not used (issue %u)", path, static_cast<unsigned>(issue));
    if (s_file_issue_count < cfg::kCluPlugFileIssueMax)
    {
      PluginFileIssue &e = s_file_issues[s_file_issue_count++];
      std::snprintf(e.id, sizeof e.id, "%.*s", static_cast<int>(len - sfx), name);
      e.issue = issue == InstanceIssue::Ok ? InstanceIssue::Invalid : issue;
    }
  }
  dir.close();
}

} // namespace

namespace host
{

// Creates the mutex, loads the ESP32 file and lists the directory.  Returns the configuration to
// start the plugin with.
Esp32Config load_plugin_files()
{
  s_mu = xSemaphoreCreateMutexStatic(&s_mu_buf);
  Esp32Config loaded;
  bool legacy = false;
  const BoardConfigState state = read_esp32(loaded, legacy);
  if (legacy)
  {
    migrate_esp32_debounce(loaded);
  }
  s_state.store(static_cast<uint8_t>(state), std::memory_order_release);
  void *mem = psram::allocate(sizeof(Esp32Config), "esp32 config copy", kTag);
  if (mem == nullptr)
  {
    LOGE(kTag, "esp32 config copy alloc failed: the web page shows the defaults, saves are refused");
    note_start_fault(StartFault::Esp32CopyNoMemory);
  }
  else
  {
    s_saved = new (mem) Esp32Config(loaded);
  }
  list_directory();
  s_listed.store(true, std::memory_order_release);
  // "missing" reads like an error, but it is the normal state of an openClu device that never saved a plugin
  // configuration: all channels stay off (defaults).
  if (state == BoardConfigState::Missing)
  {
    LOGI(kTag, "esp32 config: none saved, all channels off");
  }
  else
  {
    LOGI(kTag, "esp32 config: %s", board_config_state_name(state));
  }
  return loaded;
}

// True and `out` filled when a saved configuration waits to be applied.
bool take_pending_esp32(Esp32Config &out)
{
  if (s_saved == nullptr || !s_pending.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kCluPlugViewLockWaitMs));
  if (!lock.locked())
  {
    return false; // the flag stays; the next loop tries again
  }
  out = *s_saved;
  s_pending.store(false, std::memory_order_release);
  return true;
}

} // namespace host

// Copy under the mutex; the defaults when the mutex does not exist yet or is busy for longer than
// cfg::kCluPlugViewLockWaitMs (callers show those only for a moment).
Esp32Config esp32_config_saved()
{
  if (!s_listed.load(std::memory_order_acquire) || s_saved == nullptr)
  {
    return defaults();
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kCluPlugViewLockWaitMs));
  return lock.locked() ? *s_saved : defaults();
}

// Parse with the spec, then the lock check of the spec's module set (pure, no lock).
Esp32ConfigResult esp32_parse_client(JsonVariantConst root, const uint8_t *fn_modes, Esp32Config &out)
{
  const Esp32ConfigResult r = esp32_config_parse(root, board::kSpec.id, board::kSpec.pins, board::kSpec.pin_count,
                                                 board::kSpec.functions, board::kSpec.function_count, fn_modes, out);
  if constexpr (kLockedBindings)
  {
    if (r.error == Esp32ConfigError::Ok)
    {
      return esp32_check_locked(out, board::kModuleSet, &grenton::devices::port_is_input, board::kSpec.pins,
                                board::kSpec.pin_count);
    }
  }
  return r;
}

// Load state of the file at start.
BoardConfigState esp32_config_state()
{
  return static_cast<BoardConfigState>(s_state.load(std::memory_order_acquire));
}

// Stores the saved configuration and raises the hand-off flag.  The write itself was already done by
// the cluplug task (write_file() returned Ok); the handler waits for the mutex at most
// cfg::kCluPlugFileWaitMs.  Returns false when the configuration could not be handed over (no copy,
// mutex busy): the file is written and applies after a restart.
bool note_esp32_config_saved(const Esp32Config &config)
{
  if (!s_listed.load(std::memory_order_acquire) || s_saved == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kCluPlugFileWaitMs));
  if (!lock.locked())
  {
    LOGE(kTag, "esp32 config saved but not handed over (mutex busy); applies after a restart");
    return false;
  }
  *s_saved = config;
  s_pending.store(true, std::memory_order_release);
  return true;
}

// Issues found when the directory was listed at start.
size_t plugin_file_issue_count()
{
  return s_listed.load(std::memory_order_acquire) ? s_file_issue_count : 0;
}

// One issue of the list.
bool plugin_file_issue_at(size_t index, PluginFileIssue &out)
{
  if (!s_listed.load(std::memory_order_acquire) || index >= s_file_issue_count)
  {
    return false;
  }
  out = s_file_issues[index];
  return true;
}

} // namespace plugins

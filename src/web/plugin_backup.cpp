// Plugin files in the settings backup and their restore (docs/clu-plugins.md 4.7): writes the backup
// part from the saved configurations into the streamed reply, one file at a time (no file read in the httpd task,
// Z-743; the thermometer correction file, which has no saved copy in memory while the correction is off, is read by
// the cluplug task through read_file()), validates a restore with the lib/plugins parsers and has the cluplug task
// write the changed files through write_file().

#include "web/plugin_backup.h"
#include "web/api_board.h"

#include <cstdio>
#include <new>

#include "app/app_config.h"
#include "bsp/board.h"
#include "plugins/plugins.h"
#include "plugin_text.h"
#include "core/log.h"
#include "core/psram.h"
#include "grenton/grenton.h"

namespace web
{
namespace
{

constexpr const char *kTag = "api";

// Logs the failed restore write of `path` and returns its Polish message (retry hint when retryable).
const char *restore_write_error(const char *path, plugins::FileWriteResult r)
{
  LOGW(kTag, "restore: %s not written (%u)", path, static_cast<unsigned>(r));
  return plugins::write_retryable(r) ? "zapis pliku wtyczki nie zdążył – spróbuj ponownie"
                                     : "zapis pliku wtyczki nieudany";
}

// Writes `text` of `len` bytes to `path` through the cluplug task.  Returns nullptr or the message.
const char *write(const char *path, const char *text, std::size_t len, supervisor::WdtRequestGuard &wdt)
{
  const plugins::FileWriteResult r = plugins::write_file(path, text, len, wdt);
  if (r == plugins::FileWriteResult::Ok)
  {
    return nullptr;
  }
  return restore_write_error(path, r);
}

// Writes one plugin file document as member `key` of the open "plugins" object: `filled` false (an invalid saved
// configuration) or a text longer than `cap` (cannot happen with this board; the file writer refuses the same) leave
// it out with a log entry naming `key`.
void add_file(JsonReply &r, const char *key, const JsonDocument &file, bool filled, std::size_t cap)
{
  if (filled && plugins::json_fits(file, cap))
  {
    r.put_member(key, file);
  }
  else
  {
    LOGE(kTag, "backup: %s config does not fit", key);
  }
}

// The saved Modbus channel file as member "modbus".  Only on a board with the rs485 and modbus features (if constexpr
// at the caller).
void add_modbus(JsonReply &r)
{
  const psram::Array<modbus_model::Config> mem = psram::make_array<modbus_model::Config>(1);
  if (!mem)
  {
    LOGE(kTag, "backup: no memory for the modbus config");
    return;
  }
  modbus_model::Config &saved = *new (&mem[0]) modbus_model::Config();
  plugins::modbus_config_saved(saved);
  JsonDocument file(psram::json());
  const bool filled = modbus_model::fill_config(saved, board::kSpec.id, file);
  add_file(r, "modbus", file, filled, cfg::kModbusFileMaxBytes);
}

// The saved MQTT file as member "mqtt"; false when its configuration block could not be allocated.
bool add_mqtt(JsonReply &r)
{
  const psram::Array<mqtt_model::Config> mqtt = psram::make_array<mqtt_model::Config>(1);
  if (!mqtt)
  {
    LOGE(kTag, "backup: no memory for the mqtt config");
    return false;
  }
  mqtt_model::Config &saved = *new (&mqtt[0]) mqtt_model::Config();
  plugins::mqtt_config_saved(saved);
  JsonDocument file(psram::json());
  const bool filled = mqtt_model::fill_config(saved, board::kSpec.id, file);
  add_file(r, "mqtt", file, filled, cfg::kMqttFileMaxBytes);
  return true;
}

// The saved board, ESP32 and 1-Wire files, each from its own document freed before the next one.
void add_board_files(JsonReply &r)
{
  {
    JsonDocument file(psram::json());
    const bool filled = board_model::board_config_fill(plugins::board_config_saved(), board::kSpec.id,
                                                       board::kSpec.functions, board::kSpec.function_count, file);
    add_file(r, "board", file, filled, cfg::kCluPlugFileMaxBytes);
  }
  {
    JsonDocument file(psram::json());
    plugins::esp32_config_fill(plugins::esp32_config_saved(), board::kSpec.id, file);
    add_file(r, "esp32", file, !file.overflowed(), cfg::kCluPlugFileMaxBytes);
  }
}

// The saved 1-Wire file as member "onewire".
void add_onewire(JsonReply &r)
{
  onewire_model::Config onewire;
  plugins::onewire_config_saved(onewire);
  JsonDocument file(psram::json());
  const bool filled = onewire_model::fill_config(onewire, board::kSpec.id, file);
  add_file(r, "onewire", file, filled, cfg::kCluPlugFileMaxBytes);
}

// Correction table capacity: the board's sensor limit (the plugin's table holds the same).
constexpr uint8_t kCalCap = static_cast<uint8_t>(board::kLimits.sensors);

// Reads /plugins/onewire-cal.json through the cluplug task and parses it into `out` (kCalCap entries).  Returns true
// with `count` when the file exists and is valid; false when it is missing (`missing` set), unreadable or invalid
// (logged).  httpd task.
bool read_cal_file(onewire_model::CalEntry *out, uint8_t &count, bool &missing, supervisor::WdtRequestGuard &wdt)
{
  count = 0;
  missing = false;
  char *text = nullptr;
  std::size_t len = 0;
  const plugins::FileWriteResult r = plugins::read_file(plugins::kOneWireCalPath, text, len, wdt);
  if (r == plugins::FileWriteResult::NotFound)
  {
    missing = true;
    return false;
  }
  if (r != plugins::FileWriteResult::Ok)
  {
    LOGW(kTag, "%s not read (%u)", plugins::kOneWireCalPath, static_cast<unsigned>(r));
    return false;
  }
  JsonDocument doc(psram::json());
  const DeserializationError de = deserializeJson(doc, text, len);
  psram::release(text);
  if (de)
  {
    LOGW(kTag, "%s: invalid JSON", plugins::kOneWireCalPath);
    return false;
  }
  const onewire_model::CalResult pr = onewire_model::parse_calibration(doc.as<JsonVariantConst>(), out, kCalCap, count);
  if (pr.error != onewire_model::CalError::Ok)
  {
    LOGW(kTag, "%s: invalid table (%u)", plugins::kOneWireCalPath, static_cast<unsigned>(pr.error));
    count = 0;
    return false;
  }
  return true;
}

// The thermometer correction file as member "onewire_cal" (0.5.10), in the file's own format; left out when the file
// is missing, and left out with a log entry when it cannot be read or is invalid.  httpd task.
void add_onewire_cal(JsonReply &r)
{
  const psram::Array<onewire_model::CalEntry> table = psram::make_array<onewire_model::CalEntry>(kCalCap);
  const psram::Array<char> text = psram::make_array<char>(onewire_model::cal_text_max(kCalCap));
  if (!table || !text)
  {
    LOGE(kTag, "backup: no memory for the correction table");
    return;
  }
  supervisor::WdtRequestGuard wdt("http_backup_cal");
  uint8_t count = 0;
  bool missing = false;
  if (!read_cal_file(table.get(), count, missing, wdt))
  {
    if (!missing)
    {
      LOGE(kTag, "backup: correction table left out");
    }
    return;
  }
  const std::size_t n =
      onewire_model::write_calibration(table.get(), count, text.get(), onewire_model::cal_text_max(kCalCap));
  JsonDocument file(psram::json());
  if (n == 0 || deserializeJson(file, text.get(), n))
  {
    LOGE(kTag, "backup: correction table does not fit");
    return;
  }
  r.put_member("onewire_cal", file);
}

} // namespace

// The plugin files written one at a time into the "plugins" member of the reply (Z-743): each file document is
// written straight into the reply, so no file text and no copy of the whole part is held.  A file that does not fit
// (cannot happen with this board) is left out with a log entry.
void plugin_backup_write(JsonReply &r)
{
  r.open_object("plugins");
  add_board_files(r);
  // The MQTT and 1-Wire parts only with their plugins (G6: an absent feature's group is not stored as JSON).
  if constexpr (plugins::kMqttChannels)
  {
    if (!add_mqtt(r))
    {
      r.close();
      return;
    }
  }
  if constexpr (board::kFeatures.onewire)
  {
    add_onewire(r);
  }
  const psram::Array<board_model::BusesConfig> buses = psram::make_array<board_model::BusesConfig>(1);
  if (!buses)
  {
    LOGE(kTag, "backup: no memory for the bus lists");
    r.close();
    return;
  }
  board_model::BusesConfig &saved_buses = *new (&buses[0]) board_model::BusesConfig();
  plugins::buses_saved(saved_buses);
  saved_buses.onewire_count = 0; // the 1-Wire bus is in "onewire"
  JsonObject lists = r.doc()["buses"].to<JsonObject>();
  board_model::buses_to_json(lists, saved_buses);
  lists.remove("onewire");
  r.put();
  if constexpr (board::kFeatures.rs485 && board::kFeatures.modbus)
  {
    add_modbus(r);
  }
  if constexpr (board::kFeatures.onewire)
  {
    add_onewire_cal(r);
  }
  r.close();
}

namespace
{

// Validates the "mqtt" part of a restore into `out` (lib/plugins/mqtt_model, the limits of app_config.h) and
// decides whether it differs from the saved one.  Returns nullptr or the Polish message with `field`.
const char *mqtt_restore_check(JsonVariantConst mqtt, PluginRestore &out, char *field, std::size_t field_cap)
{
  out.mqtt_present = !mqtt.isNull();
  if (!out.mqtt_present)
  {
    return nullptr;
  }
  const mqtt_model::ConfigResult r =
      mqtt_model::parse_config(mqtt, board::kSpec.id, plugins::mqtt_limits(), out.mqtt);
  if (r.error == mqtt_model::ConfigError::File && r.file == plugins::InstanceFileError::WrongBoard)
  {
    std::snprintf(field, field_cap, "plugins.mqtt.board");
    return "kopia z innej płytki";
  }
  if (r.error != mqtt_model::ConfigError::Ok)
  {
    if (r.channel != 0xFF)
    {
      std::snprintf(field, field_cap, "plugins.mqtt.channels[%u]", static_cast<unsigned>(r.channel));
    }
    else
    {
      std::snprintf(field, field_cap, "plugins.mqtt");
    }
    return mqtt_model::config_result_text(r, cfg::kMqttTopicMax, out.error_text, sizeof out.error_text);
  }
  const psram::Array<mqtt_model::Config> saved = psram::make_array<mqtt_model::Config>(1);
  if (!saved)
  {
    return "brak pamięci";
  }
  mqtt_model::Config &cur = *new (&saved[0]) mqtt_model::Config();
  plugins::mqtt_config_saved(cur);
  out.mqtt_changed = !mqtt_model::config_equal(cur, out.mqtt);
  return nullptr;
}

// Validates the "onewire" part of a restore into `out` with the board modes of the backup and refuses a
// bus pin that an ESP32 channel of the restored (or, without one, the saved) configuration uses.
const char *onewire_restore_check(JsonVariantConst onewire, PluginRestore &out, char *field, std::size_t field_cap)
{
  out.onewire_present = !onewire.isNull();
  if (!out.onewire_present)
  {
    return nullptr;
  }
  const onewire_model::BoardView board{board::kSpec.id,         board::kSpec.pins,
                                       board::kSpec.pin_count,   board::kSpec.functions,
                                       board::kSpec.function_count, out.board.mode,
                                       board::kSpec.bus_max.onewire};
  const onewire_model::ConfigResult r = onewire_model::parse_config(onewire, board, out.onewire);
  if (r.error == onewire_model::ConfigError::File && r.file == plugins::InstanceFileError::WrongBoard)
  {
    std::snprintf(field, field_cap, "plugins.onewire.board");
    return "kopia z innej płytki";
  }
  if (r.error != onewire_model::ConfigError::Ok)
  {
    std::snprintf(field, field_cap, "plugins.onewire");
    return onewire_model::config_error_text(r.error);
  }
  const plugins::Esp32Config esp = out.esp32_present ? out.esp32 : plugins::esp32_config_saved();
  const int bus = onewire_model::conflict_bus(esp, out.onewire);
  if (bus >= 0)
  {
    std::snprintf(field, field_cap, "plugins.onewire.buses[%d].gpio", bus);
    return "pin magistrali 1-Wire jest też kanałem wtyczki ESP32 w kopii";
  }
  onewire_model::Config cur;
  plugins::onewire_config_saved(cur);
  out.onewire_changed = !onewire_model::config_equal(cur, out.onewire);
  return nullptr;
}

// Validates the "buses" part of a restore into `out`: the lists replace the saved ones, then every claim (the ESP32
// channels and the 1-Wire bus of the restore, or the saved ones) is checked with the board modes of the backup.
// Returns nullptr or the Polish message with `field` ("plugins.buses.rs485[0].tx").
const char *buses_restore_check(JsonVariantConst buses, PluginRestore &out, char *field, std::size_t field_cap)
{
  out.buses_present = !buses.isNull();
  if (!out.buses_present)
  {
    return nullptr;
  }
  // Work memory in PSRAM (about 2.7 KB): [0] the saved lists, [1] the restored lists with the 1-Wire bus.
  const psram::Array<board_model::ClaimSet> set = psram::make_array<board_model::ClaimSet>(1);
  const psram::Array<board_model::BusesConfig> lists = psram::make_array<board_model::BusesConfig>(2);
  if (!set || !lists)
  {
    return "brak pamięci";
  }
  board_model::BusesConfig &saved = *new (&lists[0]) board_model::BusesConfig();
  plugins::buses_saved(saved);
  saved.onewire_count = 0;
  out.buses = saved;
  const board_model::BusResult r = board_model::parse_buses_body(buses, out.buses);
  if (r.error != board_model::BusError::Ok)
  {
    std::snprintf(field, field_cap, "plugins.buses.%s", r.field);
    return board_model::bus_error_text(r.error);
  }
  // GATE MODBUS identity (Z-551): a restore cannot turn the first RS485 bus off either (no RS-485 in a gatealarm
  // image).
  if (grenton::kGateAvailable && grenton::gate_mode() && !board_model::rs485_first_enabled(out.buses))
  {
    std::snprintf(field, field_cap, "plugins.buses.rs485[0].enabled");
    return board_model::kGateRs485RequiredText;
  }
  out.buses.onewire_count = 0;
  board_model::ClaimSet &claims = *new (&set[0]) board_model::ClaimSet();
  board_model::BusesConfig &with_ow = *new (&lists[1]) board_model::BusesConfig(out.buses);
  onewire_model::Config ow;
  if (out.onewire_present)
  {
    ow = out.onewire;
  }
  else if constexpr (board::kFeatures.onewire)
  {
    plugins::onewire_config_saved(ow);
  }
  onewire_model::config_to_buses(ow, with_ow);
  const plugins::Esp32Config esp = out.esp32_present ? out.esp32 : plugins::esp32_config_saved();
  if (!board_model::claims_add_esp32(esp, claims) || !board_model::claims_add_buses(with_ow, claims))
  {
    std::snprintf(field, field_cap, "plugins.buses");
    return "za dużo wpisów";
  }
  const board_model::AllocResult a = board_model::check_resources(board::kSpec, out.board, claims.groups,
                                                                  claims.group_count, plugins::build_limits());
  if (a.error != board_model::AllocError::Ok)
  {
    char inner[32] = {};
    board_model::claim_field(claims, a, inner, sizeof inner);
    std::snprintf(field, field_cap, "plugins.buses.%s", inner);
    board_model::alloc_error_text(a, board::kSpec, claims.groups, claims.group_count, out.error_text,
                                  sizeof out.error_text);
    return out.error_text;
  }
  out.buses_changed = !board_model::buses_equal(saved, out.buses);
  return nullptr;
}

// Validates the "modbus" part of a restore into `out` (lib/plugins/modbus_model restore_check) against the RS485 list
// in effect after the restore: the backup's list when it has one, else the saved one.  Called after
// buses_restore_check().  Returns nullptr or the Polish message with `field`.
const char *modbus_restore_check(JsonVariantConst modbus, PluginRestore &out, char *field, std::size_t field_cap)
{
  out.modbus_present = !modbus.isNull();
  if (!out.modbus_present)
  {
    return nullptr;
  }
  // Work memory in PSRAM: [0] the saved bus lists (when the backup has none), [0] of `cur` the saved channels.
  const psram::Array<board_model::BusesConfig> lists = psram::make_array<board_model::BusesConfig>(1);
  const psram::Array<modbus_model::Config> cur = psram::make_array<modbus_model::Config>(1);
  if (!lists || !cur)
  {
    return "brak pamięci";
  }
  board_model::BusesConfig &saved_buses = *new (&lists[0]) board_model::BusesConfig();
  if (!out.buses_present)
  {
    plugins::buses_saved(saved_buses);
  }
  const board_model::BusesConfig &buses = out.buses_present ? out.buses : saved_buses;
  const modbus_model::ConfigResult r = modbus_model::restore_check(modbus, board::kSpec.id, plugins::modbus_limits(),
                                                                   buses.rs485, buses.rs485_count, out.modbus);
  if (r.error == modbus_model::ConfigError::File && r.file == plugins::InstanceFileError::WrongBoard)
  {
    std::snprintf(field, field_cap, "plugins.modbus.board");
    return "kopia z innej płytki";
  }
  if (r.error != modbus_model::ConfigError::Ok)
  {
    if (r.channel != 0xFF)
    {
      std::snprintf(field, field_cap, "plugins.modbus.channels[%u]", static_cast<unsigned>(r.channel));
    }
    else
    {
      std::snprintf(field, field_cap, "plugins.modbus");
    }
    return modbus_model::config_result_text(r, plugins::modbus_limits().max_channels, out.error_text,
                                            sizeof out.error_text);
  }
  modbus_model::Config &saved = *new (&cur[0]) modbus_model::Config();
  plugins::modbus_config_saved(saved);
  out.modbus_changed = !modbus_model::config_equal(saved, out.modbus);
  return nullptr;
}

// Validates the "onewire_cal" part of a restore (the file format of /plugins/onewire-cal.json,
// lib/plugins/onewire_model) into `out` and decides whether it differs from the saved file (read through the cluplug
// task; a missing or invalid file counts as different).  Returns nullptr or the Polish message with `field`
// ("plugins.onewire_cal.items[2].a").  httpd task.
const char *cal_restore_check(JsonVariantConst cal, PluginRestore &out, char *field, std::size_t field_cap)
{
  out.cal_present = !cal.isNull();
  if (!out.cal_present)
  {
    return nullptr;
  }
  const onewire_model::CalResult r = onewire_model::parse_calibration(cal, out.cal, kCalCap, out.cal_count);
  if (r.error != onewire_model::CalError::Ok)
  {
    char inner[24] = {};
    onewire_model::cal_error_field(r, inner, sizeof inner);
    if (inner[0] != '\0')
    {
      std::snprintf(field, field_cap, "plugins.onewire_cal.%s", inner);
    }
    else
    {
      std::snprintf(field, field_cap, "plugins.onewire_cal");
    }
    return onewire_model::cal_error_text(r.error);
  }
  const psram::Array<onewire_model::CalEntry> saved = psram::make_array<onewire_model::CalEntry>(kCalCap);
  if (!saved)
  {
    return "brak pamięci";
  }
  supervisor::WdtRequestGuard wdt("http_restore_cal");
  uint8_t count = 0;
  bool missing = false;
  const bool have = read_cal_file(saved.get(), count, missing, wdt);
  out.cal_changed = !have || !onewire_model::cal_tables_equal(saved.get(), count, out.cal, out.cal_count);
  return nullptr;
}

// Writes the restored correction file and tells the plugin to read it again.  Returns nullptr or the Polish message.
const char *write_cal(const PluginRestore &r, char *text, supervisor::WdtRequestGuard &wdt)
{
  static_assert(onewire_model::cal_text_max(kCalCap) <= cfg::kCluPlugWriteMaxBytes,
                "correction file above the file writer limit");
  const std::size_t n = onewire_model::write_calibration(r.cal, r.cal_count, text, cfg::kCluPlugWriteMaxBytes);
  const char *err = n == 0 ? "zapis pliku wtyczki nieudany" : write(plugins::kOneWireCalPath, text, n, wdt);
  if (err == nullptr)
  {
    plugins::note_onewire_cal_saved();
  }
  return err;
}

// One restorable plugin file: its serialiser, path, text cap and the hand-over to the running plugin.
template <typename Config> struct RestoreFile
{
  std::size_t (*serialize)(const Config &, const char *, JsonDocument &, char *, std::size_t);
  const char *path;
  std::size_t cap;
  bool (*note)(const Config &);
};

constexpr RestoreFile<modbus_model::Config> kModbusFile{ modbus_model::write_config, plugins::kModbusConfigPath,
                                                         cfg::kModbusFileMaxBytes, plugins::note_modbus_config_saved };
constexpr RestoreFile<mqtt_model::Config> kMqttFile{ mqtt_model::write_config, plugins::kMqttConfigPath,
                                                     cfg::kMqttFileMaxBytes, plugins::note_mqtt_config_saved };
constexpr RestoreFile<onewire_model::Config> kOneWireFile{ onewire_model::write_config, plugins::kOneWireConfigPath,
                                                           cfg::kCluPlugFileMaxBytes,
                                                           plugins::note_onewire_config_saved };

// Writes the restored file of `config` as `file` describes and hands it over; `restart` is set when the hand-over
// failed (the file applies after a restart).  Returns nullptr or the Polish message.
template <typename Config>
const char *write_restored(const RestoreFile<Config> &file, const Config &config, JsonDocument &scratch, char *text,
                           supervisor::WdtRequestGuard &wdt, bool &restart)
{
  const std::size_t n = file.serialize(config, board::kSpec.id, scratch, text, file.cap);
  const char *err = n == 0 ? "zapis pliku wtyczki nieudany" : write(file.path, text, n, wdt);
  if (err == nullptr && !file.note(config))
  {
    restart = true;
  }
  return err;
}

// Writes the restored bus files that differ from the saved lists and records the lists.  Returns nullptr or the
// Polish message.
const char *write_buses(const board_model::BusesConfig &next, char *text, supervisor::WdtRequestGuard &wdt)
{
  const psram::Array<board_model::BusesConfig> mem = psram::make_array<board_model::BusesConfig>(1);
  if (!mem)
  {
    return "brak pamięci";
  }
  board_model::BusesConfig &saved = *new (&mem[0]) board_model::BusesConfig();
  plugins::buses_saved(saved);
  char path[cfg::kCluPlugFilePathMax] = {};
  const plugins::FileWriteResult r = write_bus_files(saved, next, text, path, sizeof path, wdt);
  if (r != plugins::FileWriteResult::Ok)
  {
    return restore_write_error(path, r);
  }
  if (!plugins::note_buses_saved(next))
  {
    return "konfiguracja zapisana, zadziała po ponownym uruchomieniu";
  }
  return nullptr;
}

// Writes the changed MQTT, 1-Wire, bus, Modbus and correction files of a validated restore, in this order (the Modbus
// channels name the restored buses).  Returns nullptr or the
// Polish message of the first failure.
const char *write_slow_plugins(const PluginRestore &r, JsonDocument &scratch, char *text,
                               supervisor::WdtRequestGuard &wdt, bool &restart)
{
  const char *err = nullptr;
  if constexpr (plugins::kMqttChannels)
  {
    err = r.mqtt_changed ? write_restored(kMqttFile, r.mqtt, scratch, text, wdt, restart) : nullptr;
  }
  if constexpr (board::kFeatures.onewire)
  {
    if (err == nullptr && r.onewire_changed)
    {
      err = write_restored(kOneWireFile, r.onewire, scratch, text, wdt, restart);
    }
  }
  if (err == nullptr && r.buses_changed)
  {
    err = write_buses(r.buses, text, wdt);
  }
  if constexpr (board::kFeatures.rs485 && board::kFeatures.modbus)
  {
    if (err == nullptr && r.modbus_changed)
    {
      err = write_restored(kModbusFile, r.modbus, scratch, text, wdt, restart);
    }
  }
  if constexpr (board::kFeatures.onewire)
  {
    if (err == nullptr && r.cal_changed)
    {
      err = write_cal(r, text, wdt);
    }
  }
  return err;
}

} // namespace

// Board first: the ESP32 channels are checked with the board function modes of the backup (those
// will be in effect after the restart).
const char *plugin_restore_check(JsonVariantConst plugins, PluginRestore &out, char *field, std::size_t field_cap)
{
  const board_model::BoardConfig saved_board = plugins::board_config_saved();
  out.board = saved_board;
  if (!plugins.is<JsonObjectConst>())
  {
    std::snprintf(field, field_cap, "plugins");
    return "część „plugins” kopii musi być obiektem";
  }
  const JsonVariantConst board = plugins["board"];
  out.board_present = !board.isNull();
  if (out.board_present)
  {
    const board_model::BoardConfigResult r =
        board_model::board_config_parse(board, board::kSpec.id, board::kSpec.functions,
                                        board::kSpec.function_count, out.board);
    if (r.error == board_model::BoardConfigError::OtherBoard || r.error == board_model::BoardConfigError::MissingBoard)
    {
      std::snprintf(field, field_cap, "plugins.board.board");
      return "kopia z innej płytki";
    }
    if (r.error != board_model::BoardConfigError::Ok)
    {
      std::snprintf(field, field_cap, "plugins.board");
      return "błędna konfiguracja płytki w kopii";
    }
    out.board_changed = !board_model::board_config_equal(saved_board, out.board, board::kSpec.function_count);
  }

  const JsonVariantConst esp32 = plugins["esp32"];
  out.esp32_present = !esp32.isNull();
  if (out.esp32_present)
  {
    // Parse and the rule of the locked board bindings (a wired channel keeps its mode and invert, Z-794).
    const plugins::Esp32ConfigResult r = plugins::esp32_parse_client(esp32, out.board.mode, out.esp32);
    if (r.error != plugins::Esp32ConfigError::Ok)
    {
      char inner[48] = {};
      const char *text = plugins::esp32_config_error_text(r, out.esp32, inner, sizeof inner);
      if (inner[0] != '\0')
      {
        std::snprintf(field, field_cap, "plugins.esp32.%s", inner);
      }
      else
      {
        std::snprintf(field, field_cap, "plugins.esp32");
      }
      return text;
    }
    out.esp32_changed = !plugins::esp32_config_equal(plugins::esp32_config_saved(), out.esp32);
  }
  // The MQTT, 1-Wire and correction parts only with their plugins; without them those keys are ignored (G6).
  const char *err = nullptr;
  if constexpr (plugins::kMqttChannels)
  {
    err = mqtt_restore_check(plugins["mqtt"], out, field, field_cap);
  }
  if constexpr (board::kFeatures.onewire)
  {
    err = err != nullptr ? err : onewire_restore_check(plugins["onewire"], out, field, field_cap);
  }
  err = err != nullptr ? err : buses_restore_check(plugins["buses"], out, field, field_cap);
  if constexpr (board::kFeatures.rs485 && board::kFeatures.modbus)
  {
    err = err != nullptr ? err : modbus_restore_check(plugins["modbus"], out, field, field_cap);
  }
  if constexpr (board::kFeatures.onewire)
  {
    err = err != nullptr ? err : cal_restore_check(plugins["onewire_cal"], out, field, field_cap);
  }
  return err;
}

// Unchanged files are not written.  The board modes are recorded as saved (they apply after the
// restart the caller schedules); the ESP32 configuration applies at once.
const char *plugin_restore_write(const PluginRestore &r, supervisor::WdtRequestGuard &wdt, bool &restart)
{
  restart = false;
  if (!r.any_changed())
  {
    return nullptr;
  }
  const psram::Array<char> text = psram::make_array<char>(cfg::kCluPlugWriteMaxBytes);
  if (!text)
  {
    return "brak pamięci";
  }
  JsonDocument scratch(psram::json());
  if (r.board_changed)
  {
    const std::size_t n = board_model::board_config_write(r.board, board::kSpec.id, board::kSpec.functions,
                                                          board::kSpec.function_count, scratch, text.get(),
                                                          cfg::kCluPlugFileMaxBytes);
    const char *err = n == 0 ? "zapis pliku wtyczki nieudany"
                             : write(plugins::kBoardConfigPath, text.get(), n, wdt);
    if (err != nullptr)
    {
      return err;
    }
    plugins::note_board_config_saved(r.board);
    restart = true;
  }
  if (r.esp32_changed)
  {
    const std::size_t n =
        plugins::esp32_config_write(r.esp32, board::kSpec.id, scratch, text.get(), cfg::kCluPlugFileMaxBytes);
    const char *err = n == 0 ? "zapis pliku wtyczki nieudany" : write(plugins::kEsp32Path, text.get(), n, wdt);
    if (err != nullptr)
    {
      return err;
    }
    if (!plugins::note_esp32_config_saved(r.esp32))
    {
      restart = true; // the file is written; a restart applies it
    }
  }
  const char *err = write_slow_plugins(r, scratch, text.get(), wdt, restart);
  if (err != nullptr)
  {
    return err;
  }
  LOGI(kTag, "restore: plugin files written (board %d, esp32 %d, mqtt %d, onewire %d, buses %d, modbus %d, cal %d)",
       static_cast<int>(r.board_changed), static_cast<int>(r.esp32_changed), static_cast<int>(r.mqtt_changed),
       static_cast<int>(r.onewire_changed), static_cast<int>(r.buses_changed), static_cast<int>(r.modbus_changed),
       static_cast<int>(r.cal_changed));
  return nullptr;
}

} // namespace web

// Web API of the connection plugins (docs/clu-plugins.md 3.4, 6, 15; docs/api.md):
//   GET  /api/plugins         list of plugins (the built-in ESP32, MQTT, 1-Wire and Modbus plugins), plugin
//                             files that are not a working plugin, and the type registry,
//   GET  /api/plugins/config  configuration of a plugin (?id=esp32 with the field description;
//                             ?id=mqtt: web/api_mqtt.cpp; ?id=onewire: web/api_onewire.cpp; ?id=modbus:
//                             web/api_modbus.cpp),
//   PUT  /api/plugins/config  new configuration: validated here, written to /plugins/esp32.json by
//                             the cluplug task, applied by it without a restart (?id=mqtt:
//                             web/api_mqtt.cpp; ?id=onewire: web/api_onewire.cpp; ?id=modbus:
//                             web/api_modbus.cpp); a channel on the
//                             1-Wire bus pin is refused (409),
//   GET  /api/plugins/state   channels of the ESP32, MQTT and Modbus plugins, the 1-Wire sensors and the expanders
//                             with their values and binding issues, the RS485 buses with their counters.
//                             ?id=<expander> of the config routes: web/api_expanders.cpp.
// The /api/board/* routes live in web/api_board.cpp; register_plugins() registers them first.
// Handlers run in the httpd task; they never touch files or GPIO themselves.

#include "web/http_util.h"
#include "web/json_reply.h"
#include "web/routes.h"
#include "web/api_mqtt.h"
#include "web/api_onewire.h"
#include "web/api_rs485.h"
#include "web/api_board.h"
#include "web/api_expanders.h"
#include "web/api_modbus.h"
#include "web/plugin_json.h"

#include <Arduino.h>
#include <ArduinoJson.h>

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "adc_value.h"
#include "app/app_config.h"
#include "board_config.h"
#include "board_types.h"
#include "bus_config.h"
#include "bsp/board.h"
#include "bsp/bsp.h"
#include "plugins/plugins.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "grenton/grenton.h"
#include "esp32_config.h"
#include "field_spec.h"
#include "i2c_owner.h"
#include "resource_alloc.h"

namespace web
{
namespace
{

constexpr const char *kTag = "api_board";

// "binding_issue_count" and "binding_issues" of GET /api/plugins/state: the ESP32 binding issues (range_mismatch with
// its ranges and the inputs that fit).
void fill_state_issues(JsonDocument &doc)
{
  const std::size_t issues = plugins::binding_issue_count();
  doc["binding_issue_count"] = static_cast<int>(issues);
  JsonArray list = doc["binding_issues"].to<JsonArray>();
  write_issue_list(list, issues, plugins::binding_issue_at, write_range_mismatch);
}

// The "expanders" array of GET /api/plugins/state on a board with the i2c_expander feature (G3 guard).
void fill_expanders(JsonDocument &doc)
{
  if constexpr (board::kFeatures.i2c_expander)
  {
    fill_expander_state(doc["expanders"].to<JsonArray>());
  }
}

// Channel kind as JSON text.
const char *channel_kind_str(plugins::ChannelKind kind)
{
  switch (kind)
  {
  case plugins::ChannelKind::DigitalIn:  return "din";
  case plugins::ChannelKind::DigitalOut: return "dout";
  case plugins::ChannelKind::ValueIn:    return "ain";
  case plugins::ChannelKind::ValueOut:   return "aout";
  case plugins::ChannelKind::AnalogValue: return "value";
  }
  return "?";
}

// API text of a channel mode (kEsp32ChannelFields "mode" values).
const char *mode_text(uint8_t mode)
{
  const plugins::FieldSpec &f = plugins::kEsp32ChannelFields[plugins::kEspFieldMode];
  return plugins::validate_field(f, mode) == plugins::FieldValidError::Ok ? f.enum_values[mode] : "?";
}

// Which plugin a request names.
enum class PluginId : uint8_t
{
  None = 0, // answered already (400 / 404)
  Esp32,
  Mqtt,
  OneWire,
  Expander, // a PCF857x instance (board device or pcf<n>); its id is in s_expander_id
  Modbus,   // the Modbus channel plugin (boards with the rs485 and modbus features)
};

// The Modbus channel plugin is built only with both features (scripts/build/features.py "rs485_modbus").
constexpr bool kModbus = board::kFeatures.rs485 && board::kFeatures.modbus;

// Id of the expander a request names (httpd task only: one request at a time).
char s_expander_id[plugins::kTargetPartMax + 1] = {};

// Plugin id from the query (?id=...): "esp32", "mqtt", "onewire", "modbus" or an expander instance.  Anything else
// answers 400 / 404 and returns None.
PluginId plugin_id(httpd_req_t *req)
{
  char query[48] = {};
  char id[plugins::kTargetPartMax + 1] = {};
  if (httpd_req_get_url_query_str(req, query, sizeof query) != ESP_OK ||
      httpd_query_key_value(query, "id", id, sizeof id) != ESP_OK)
  {
    send_error(req, 400, "brak identyfikatora wtyczki", "id");
    return PluginId::None;
  }
  if (std::strcmp(id, plugins::kEsp32PluginId) == 0)
  {
    return PluginId::Esp32;
  }
  // The MQTT channel plugin and 1-Wire only with their features (a gatealarm image has neither: its MQTT is the alarm
  // gateway, not a plugin: "nie ma takiej wtyczki").
  if constexpr (plugins::kMqttChannels)
  {
    if (std::strcmp(id, mqtt_model::kPluginId) == 0)
    {
      return PluginId::Mqtt;
    }
  }
  if (board::kFeatures.onewire && std::strcmp(id, onewire_model::kPluginId) == 0)
  {
    return PluginId::OneWire;
  }
  if (kModbus && std::strcmp(id, modbus_model::kPluginId) == 0)
  {
    return PluginId::Modbus;
  }
  if constexpr (board::kFeatures.i2c_expander)
  {
    if (is_expander_id(id))
    {
      std::snprintf(s_expander_id, sizeof s_expander_id, "%s", id);
      return PluginId::Expander;
    }
  }
  send_error(req, 404, "nie ma takiej wtyczki", "id");
  return PluginId::None;
}

// GET /api/plugins: the built-in ESP32, MQTT, 1-Wire and Modbus plugins, the files of /plugins/ that are not a working
// plugin, and the registry of types.
esp_err_t handle_plugins_get(httpd_req_t *req)
{
  const plugins::Esp32Config saved = plugins::esp32_config_saved();
  JsonDocument doc(psram::json());
  JsonArray plugins = doc["plugins"].to<JsonArray>();
  JsonObject esp32 = plugins.add<JsonObject>();
  esp32["id"] = plugins::kEsp32PluginId;
  esp32["type"] = plugins::kEsp32PluginId;
  esp32["name"] = static_cast<const char *>(saved.name);
  esp32["title"] = "ESP32 – piny sterownika";
  esp32["builtin"] = true;
  esp32["enabled"] = true;
  esp32["config"] = plugins::board_config_state_name(plugins::esp32_config_state());
  esp32["channels"] = static_cast<int>(plugins::channel_count());
  esp32["channels_enabled"] = static_cast<int>(plugins::channel_enabled_count());
  esp32["channels_unavailable"] = static_cast<int>(plugins::unavailable_channel_count());
  esp32["binding_issues"] = static_cast<int>(plugins::binding_issue_count());
  esp32["adc_errors"] = static_cast<int>(plugins::adc_error_channel_count());
  esp32["level"] = plugins::plugin_health_level(plugins::health());
  if constexpr (plugins::kMqttChannels)
  {
    mqtt_plugin_entry(plugins.add<JsonObject>());
  }
  if constexpr (board::kFeatures.onewire)
  {
    onewire_plugin_entry(plugins.add<JsonObject>());
  }
  if constexpr (kModbus)
  {
    modbus_plugin_entry(plugins.add<JsonObject>());
  }
  if constexpr (board::kFeatures.i2c_expander)
  {
    expander_plugin_entries(plugins);
  }

  JsonArray files = doc["files"].to<JsonArray>();
  for (std::size_t i = 0; i < plugins::plugin_file_issue_count(); ++i)
  {
    plugins::PluginFileIssue f;
    if (plugins::plugin_file_issue_at(i, f))
    {
      JsonObject o = files.add<JsonObject>();
      o["id"] = static_cast<const char *>(f.id);
      o["issue"] = plugins::instance_issue_name(f.issue);
    }
  }

  JsonArray types = doc["types"].to<JsonArray>();
  JsonObject t = types.add<JsonObject>();
  t["type"] = plugins::kEsp32PluginId;
  t["title"] = "ESP32 – piny sterownika";
  t["builtin"] = true;
  t["max_instances"] = 1;
  t["instances"] = 1;
  t["can_add"] = false;
  t["reason"] = "wtyczka wbudowana";
  if constexpr (plugins::kMqttChannels)
  {
    mqtt_type_entry(types.add<JsonObject>());
  }
  if constexpr (board::kFeatures.onewire)
  {
    onewire_type_entry(types.add<JsonObject>());
  }
  if constexpr (kModbus)
  {
    modbus_type_entry(types.add<JsonObject>());
  }
  if constexpr (board::kFeatures.i2c_expander)
  {
    expander_type_entry(types.add<JsonObject>());
  }
  return send_json(req, 200, doc);
}

// Mask of the Esp32Mode values pin `gpio` allows with the saved board function modes of `board`.  Without the
// adc_value feature no channel offers the analog input mode.
uint8_t channel_modes(uint8_t gpio, const board_model::BoardConfig &board)
{
  constexpr uint8_t kNoAin = static_cast<uint8_t>(~(1u << static_cast<uint8_t>(plugins::Esp32Mode::Ain)));
  return static_cast<uint8_t>(plugins::esp32_allowed_modes(gpio, board::kSpec.pins, board::kSpec.pin_count,
                                                           board::kSpec.functions, board::kSpec.function_count,
                                                           board.mode) &
                              (board::kFeatures.adc_value ? 0xFFu : kNoAin));
}

// GET of a plugin other than esp32: the MQTT, 1-Wire, Modbus and expander handlers, each only where the board links
// it.  `answered` is false for the ESP32 plugin (and an id whose plugin the board lacks), which the caller answers.
esp_err_t other_plugin_get(httpd_req_t *req, PluginId id, bool &answered)
{
  answered = true;
  switch (id)
  {
  case PluginId::Mqtt:
    if constexpr (plugins::kMqttChannels)
    {
      return mqtt_config_get(req);
    }
    break;
  case PluginId::OneWire:
    if constexpr (board::kFeatures.onewire)
    {
      return onewire_config_get(req);
    }
    break;
  case PluginId::Modbus:
    if constexpr (kModbus)
    {
      return modbus_config_get(req);
    }
    break;
  case PluginId::Expander:
    if constexpr (board::kFeatures.i2c_expander)
    {
      return expander_config_get(req, s_expander_id);
    }
    break;
  case PluginId::None:
  case PluginId::Esp32: break;
  }
  answered = false;
  return ESP_OK;
}

// GET /api/plugins/config?id=esp32: saved configuration, load state of the file, the option
// description (FieldSpec) and, per channel, the pin, the connector and the modes the pin allows with
// the saved board function modes (a microSD pin offers only "off" while the function is in mode "sd").
esp_err_t handle_plugin_config_get(httpd_req_t *req)
{
  const PluginId id = plugin_id(req);
  if (id == PluginId::None)
  {
    return ESP_OK;
  }
  bool answered = false;
  const esp_err_t other = other_plugin_get(req, id, answered);
  if (answered)
  {
    return other;
  }
  const plugins::Esp32Config saved = plugins::esp32_config_saved();
  const board_model::BoardConfig board = plugins::board_config_saved();
  JsonDocument doc(psram::json());
  doc["id"] = plugins::kEsp32PluginId;
  doc["type"] = plugins::kEsp32PluginId;
  doc["name"] = static_cast<const char *>(saved.name);
  doc["board"] = static_cast<const char *>(board::kSpec.id);
  doc["config"] = plugins::board_config_state_name(plugins::esp32_config_state());
  plugins::field_specs_to_json(doc["fields"].to<JsonArray>(), plugins::kEsp32ChannelFields,
                                   plugins::kEspFieldCount);
  JsonArray channels = doc["channels"].to<JsonArray>();
  for (uint8_t i = 0; i < saved.count; ++i)
  {
    const plugins::Esp32Channel &ch = saved.ch[i];
    JsonObject o = channels.add<JsonObject>();
    o["id"] = static_cast<const char *>(ch.id);
    o["gpio"] = ch.gpio;
    const board_model::BoardPin *pin =
        board_model::find_pin(ch.gpio, board::kSpec.pins, board::kSpec.pin_count);
    if (pin != nullptr && pin->connector != nullptr && pin->connector[0] != '\0')
    {
      o["connector"] = static_cast<const char *>(pin->connector);
    }
    o["strapping"] = pin != nullptr && pin->strapping;
    o["no_pull"] = pin != nullptr && (pin->caps & board_model::kCapNoPull) != 0;
    const uint8_t allowed = channel_modes(ch.gpio, board);
    JsonArray modes = o["modes"].to<JsonArray>();
    for (uint8_t m = 0; m <= static_cast<uint8_t>(plugins::Esp32Mode::Ain); ++m)
    {
      if ((allowed & (1u << m)) != 0)
      {
        modes.add(mode_text(m));
      }
    }
    plugins::write_fields(o["options"].to<JsonObject>(), plugins::kEsp32ChannelFields,
                              plugins::kEspFieldCount, ch.v);
    // Default of "scale_mv" of this pin (a divider on the board; 0 = direct pin), for the form.
    if (pin != nullptr && (pin->caps & board_model::kCapAin) != 0)
    {
      o["scale_mv_default"] = pin->ain_full_scale_mv;
    }
  }
  return send_json(req, 200, doc);
}

// PUT of a plugin other than esp32: the MQTT, 1-Wire, Modbus and expander handlers; None was answered by plugin_id().
esp_err_t other_plugin_put(httpd_req_t *req, PluginId id)
{
  switch (id)
  {
  case PluginId::Mqtt:
    if constexpr (plugins::kMqttChannels)
    {
      return mqtt_config_put(req);
    }
    break;
  case PluginId::OneWire:
    if constexpr (board::kFeatures.onewire)
    {
      return onewire_config_put(req);
    }
    break;
  case PluginId::Modbus:
    if constexpr (kModbus)
    {
      return modbus_config_put(req);
    }
    break;
  case PluginId::Expander:
    if constexpr (board::kFeatures.i2c_expander)
    {
      return expander_config_put(req, s_expander_id);
    }
    break;
  case PluginId::None:
  case PluginId::Esp32: break;
  }
  return ESP_OK;
}

// A 1-Wire bus owns its pin (docs/clu-plugins.md 4.3), so the current owner keeps it: a channel on a bus pin in
// a mode other than "off" answers 409 with the channel as `field`.  True = answered.
bool refuse_bus_pin(httpd_req_t *req, const plugins::Esp32Config &next)
{
  const int i = onewire_model::last_bus_pin_conflict(next, plugins::onewire_pin_in_use);
  if (i < 0)
  {
    return false;
  }
  char field[48] = {};
  std::snprintf(field, sizeof field, "channels.%s", static_cast<const char *>(next.ch[i].id));
  send_error(req, 409, "ten pin jest magistralą 1-Wire – wybierz inny pin 1-Wire albo wyłącz wtyczkę 1-Wire",
             field);
  return true;
}

// A board without the adc_value feature has no analog inputs: a channel in mode "ain" answers 400 with the channel as
// `field`.  True = answered.
bool refuse_analog(httpd_req_t *req, const plugins::Esp32Config &next)
{
  const int i = plugins::first_analog_channel(next, board::kFeatures.adc_value);
  if (i < 0)
  {
    return false;
  }
  char field[48] = {};
  std::snprintf(field, sizeof field, "channels.%s", static_cast<const char *>(next.ch[i].id));
  send_error(req, 400, "wejścia analogowe są niedostępne na tej płytce", field);
  return true;
}

// PUT /api/plugins/config?id=esp32 (auth): body {"name"?: "...", "channels": {...}}.  The channels
// replace the configuration (a channel left out is "off").  Validated through lib with the saved
// board function modes; unchanged configuration answers at once without a write.  Otherwise the
// cluplug task writes /plugins/esp32.json (the handler waits under the request watchdog) and applies
// it in its next loop (outputs to their safe value first, docs/clu-plugins.md 4.6).
esp_err_t handle_plugin_config_put(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  const PluginId id = plugin_id(req);
  if (id != PluginId::Esp32)
  {
    return other_plugin_put(req, id);
  }
  JsonDocument doc(psram::json());
  if (!read_json(req, doc))
  {
    return ESP_OK;
  }
  if (!doc.is<JsonObject>())
  {
    return send_error(req, 400, "konfiguracja musi być obiektem JSON");
  }
  // Two configurations are about 700 B: kept in PSRAM, not on the httpd stack.
  const psram::Array<plugins::Esp32Config> work = psram::make_array<plugins::Esp32Config>(2);
  if (!work)
  {
    return send_error(req, 500, "brak pamięci");
  }
  const plugins::Esp32Config &saved = *new (&work[0]) plugins::Esp32Config(plugins::esp32_config_saved());
  plugins::Esp32Config &next = *new (&work[1]) plugins::Esp32Config();
  // The body carries only what the operator edits; the common file fields come from here.
  doc["type"] = plugins::kEsp32PluginId;
  doc["schema"] = plugins::kEsp32Schema;
  doc["board"] = static_cast<const char *>(board::kSpec.id);
  if (!doc["name"].is<const char *>())
  {
    doc["name"] = static_cast<const char *>(saved.name);
  }
  const board_model::BoardConfig board = plugins::board_config_saved();
  // Parse and the rule of the locked board bindings (a wired channel keeps its mode and invert, Z-794).
  const plugins::Esp32ConfigResult r = plugins::esp32_parse_client(doc.as<JsonVariantConst>(), board.mode, next);
  if (r.error != plugins::Esp32ConfigError::Ok)
  {
    char field[48] = {};
    const char *text = plugins::esp32_config_error_text(r, next, field, sizeof field);
    return send_error(req, 400, text, field[0] != '\0' ? field : nullptr);
  }
  if (refuse_bus_pin(req, next) || refuse_analog(req, next))
  {
    return ESP_OK;
  }
  if (plugins::esp32_config_equal(saved, next))
  {
    JsonDocument resp(psram::json());
    resp["ok"] = true;
    resp["changed"] = false;
    return send_json(req, 200, resp);
  }
  const psram::Array<char> text = psram::make_array<char>(cfg::kCluPlugFileMaxBytes);
  if (!text)
  {
    return send_error(req, 500, "brak pamięci");
  }
  const std::size_t n =
      plugins::esp32_config_write(next, board::kSpec.id, doc, text.get(), cfg::kCluPlugFileMaxBytes);
  if (n == 0)
  {
    LOGE(kTag, "esp32 config text does not fit");
    return send_error(req, 500, "zapis pliku nieudany");
  }
  supervisor::WdtRequestGuard wdt("http_plugin");
  const plugins::FileWriteResult written = plugins::write_file(plugins::kEsp32Path, text.get(), n, wdt);
  if (written != plugins::FileWriteResult::Ok)
  {
    LOGW(kTag, "esp32 config not saved (%u)", static_cast<unsigned>(written));
    return send_write_error(req, written);
  }
  if (!plugins::note_esp32_config_saved(next))
  {
    return send_error(req, 500, "konfiguracja zapisana, zadziała po ponownym uruchomieniu");
  }
  LOGI(kTag, "esp32 config saved");
  JsonDocument resp(psram::json());
  resp["ok"] = true;
  resp["changed"] = true;
  return send_json(req, 200, resp);
}

// Voltage fields of a channel on an ADC pin in the state: "volts" (value channel, two decimals, while the
// calibration works), "range_mv" (the terminal full scale of the saved scale_mv) and "ports": every bindable AnalogIN
// (ANALOG_DIN ain0..ain5) with its nominal range and whether the channel fits it (adc_value.h range rule).
void fill_value_channel(JsonObject ch, const plugins::ChannelView &view)
{
  if (view.has_volts)
  {
    ch["volts"] = static_cast<double>(view.hundredths) / 100.0;
  }
  if (view.adc_error)
  {
    ch["adc_error"] = true;
  }
  const uint32_t range = plugins::adc_channel_range_mv(view.scale_mv);
  ch["range_mv"] = range;
  JsonArray ports = ch["ports"].to<JsonArray>();
  char id[8];
  for (uint8_t a = 0; a < plugins::kAinBindableCount; ++a)
  {
    const plugins::AinGroup g = plugins::ain_group(a);
    JsonObject p = ports.add<JsonObject>();
    std::snprintf(id, sizeof id, "ain%u", static_cast<unsigned>(a));
    p["id"] = static_cast<const char *>(id);
    p["range_v"] = plugins::ain_nominal_v(g);
    p["fit"] = !plugins::ain_range_mismatch(range, g);
  }
}

// One channel of GET /api/plugins/state into `ch`: id, label, kind, mode, switches, value, pin facts and, on an ADC
// pin, the voltage fields.
void fill_channel(JsonObject ch, const plugins::ChannelView &view)
{
  ch["id"] = static_cast<const char *>(view.id != nullptr ? view.id : "");
  ch["label"] = static_cast<const char *>(view.label != nullptr ? view.label : "");
  ch["kind"] = channel_kind_str(view.kind);
  ch["mode"] = mode_text(view.mode);
  ch["enabled"] = view.enabled;
  ch["available"] = view.available;
  ch["value"] = view.value;
  if (view.gpio != 0xFF)
  {
    ch["gpio"] = view.gpio;
  }
  if (view.has_lua)
  {
    ch["lua_value"] = view.lua_value;
  }
  if (view.connector != nullptr && view.connector[0] != '\0')
  {
    ch["connector"] = static_cast<const char *>(view.connector);
  }
  if (view.strapping)
  {
    ch["strapping"] = true;
  }
  if (view.taken_by_onewire)
  {
    ch["taken_by"] = onewire_model::kPluginId;
  }
  const board_model::BoardPin *pin =
      view.gpio != 0xFF ? board_model::find_pin(view.gpio, board::kSpec.pins, board::kSpec.pin_count) : nullptr;
  if (pin != nullptr && (pin->caps & board_model::kCapAin) != 0)
  {
    fill_value_channel(ch, view);
  }
}

// GET /api/plugins/state: every channel of the ESP32 plugin (a channel whose view is busy is left out
// of this answer), the Lua state, the binding irregularities of the last output snapshot, and the
// MQTT channels ("mqtt"), the 1-Wire sensors ("onewire") and the RS485 buses ("rs485").  Streamed in sections, the
// channels and the 1-Wire sensors one element at a time (Z-743).
esp_err_t handle_plugins_state_get(httpd_req_t *req)
{
  JsonReply r(req, 200);
  JsonDocument &doc = r.doc();
  doc["now_ms"] = static_cast<uint32_t>(millis());
  r.put();
  r.open_array("channels");
  const std::size_t n = plugins::channel_count();
  for (std::size_t i = 0; i < n; ++i)
  {
    plugins::ChannelView view;
    if (!plugins::channel_at(i, view))
    {
      continue;
    }
    fill_channel(doc.to<JsonObject>(), view);
    r.put_element();
  }
  r.close();
  doc["lua_ready"] = plugins::lua_ready();
  fill_state_issues(doc);
  if constexpr (plugins::kMqttChannels)
  {
    fill_mqtt_state(doc["mqtt"].to<JsonObject>());
    r.put();
  }
  if constexpr (kModbus)
  {
    fill_modbus_state(doc["modbus"].to<JsonObject>());
    r.put();
  }
  if constexpr (board::kFeatures.onewire)
  {
    fill_onewire_state(r);
  }
  fill_expanders(doc);
  r.put();
  fill_rs485(doc["rs485"].to<JsonArray>());
  r.put();
  return r.finish();
}

} // namespace

// Registers the board routes (register_board()) and then the plugin routes of this file (before register_assets).
void register_plugins(httpd_handle_t server)
{
  static const httpd_uri_t plugins_get = { "/api/plugins", HTTP_GET, handle_plugins_get, nullptr };
  static const httpd_uri_t plugins_state = { "/api/plugins/state", HTTP_GET, handle_plugins_state_get, nullptr };
  static const httpd_uri_t config_get = { "/api/plugins/config", HTTP_GET, handle_plugin_config_get, nullptr };
  static const httpd_uri_t config_put = { "/api/plugins/config", HTTP_PUT, handle_plugin_config_put, nullptr };
  register_board(server);
  register_route(server, plugins_get);
  register_route(server, plugins_state);
  register_route(server, config_get);
  register_route(server, config_put);
}

} // namespace web

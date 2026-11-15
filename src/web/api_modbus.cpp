// Web API of the Modbus channel plugin (see api_modbus.h, docs/api.md, docs/clu-plugins.md 16):
//   GET /api/plugins/config?id=modbus   channels, limits, the RS485 buses, load state (via api_plugins.cpp),
//   PUT /api/plugins/config?id=modbus   new channels: validated here (file and the saved bus list), written to
//                                       /plugins/modbus.json by the cluplug task, applied by the cluio task by
//                                       channel id,
// plus the "modbus" parts of GET /api/plugins, /api/plugins/state and /api/status.  Handlers run in the httpd task;
// they never touch files themselves.

#include "web/api_modbus.h"

#include <cstdio>
#include <new>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "plugins/plugins.h"
#include "web/api_mqtt.h"
#include "web/http_util.h"

namespace web
{
namespace
{

constexpr const char *kTag = "api_modbus";
constexpr char kTitle[] = "Modbus – rejestry urządzeń RS485";

// Sends the answer of a failed file write (503 while busy or late, 500 otherwise).
esp_err_t send_write_error(httpd_req_t *req, plugins::FileWriteResult written)
{
  const int code = written == plugins::FileWriteResult::Busy || written == plugins::FileWriteResult::Timeout
                       ? 503
                       : 500;
  return send_error(req, code, file_write_error_text(written));
}

// Answers 400 for the result `r` with the channel as `field`.
esp_err_t send_config_error(httpd_req_t *req, const modbus_model::ConfigResult &r)
{
  char field[24] = {};
  if (r.channel != 0xFF)
  {
    std::snprintf(field, sizeof field, "channels[%u]", static_cast<unsigned>(r.channel));
  }
  char text[64] = {};
  return send_error(req, 400,
                    modbus_model::config_result_text(r, plugins::modbus_limits().max_channels, text, sizeof text),
                    field[0] != '\0' ? field : nullptr);
}

// Validates `doc` (the common fields added) into `next` against the board limit and the saved RS485 list `buses`.
modbus_model::ConfigResult validate(JsonDocument &doc, const modbus_model::Config &saved,
                                    const board_model::BusesConfig &buses, modbus_model::Config &next)
{
  doc["type"] = modbus_model::kPluginId;
  doc["schema"] = modbus_model::kSchema;
  doc["board"] = static_cast<const char *>(board::kSpec.id);
  if (!doc["name"].is<const char *>())
  {
    doc["name"] = static_cast<const char *>(saved.name);
  }
  const modbus_model::ConfigResult r =
      modbus_model::parse_config(doc.as<JsonVariantConst>(), board::kSpec.id, plugins::modbus_limits(), next);
  return r.error != modbus_model::ConfigError::Ok ? r : modbus_model::check_buses(next, buses.rs485, buses.rs485_count);
}

} // namespace

// Saved channels (PSRAM copy), the limits for the form, the RS485 bus ids and the file state.
esp_err_t modbus_config_get(httpd_req_t *req)
{
  const psram::Array<modbus_model::Config> cfg = psram::make_array<modbus_model::Config>(1);
  const psram::Array<board_model::BusesConfig> buses = psram::make_array<board_model::BusesConfig>(1);
  if (!cfg || !buses)
  {
    return send_error(req, 500, "brak pamięci");
  }
  modbus_model::Config &saved = *new (&cfg[0]) modbus_model::Config();
  plugins::modbus_config_saved(saved);
  board_model::BusesConfig &b = *new (&buses[0]) board_model::BusesConfig();
  plugins::buses_saved(b);
  JsonDocument doc(psram::json());
  doc["id"] = modbus_model::kPluginId;
  doc["type"] = modbus_model::kPluginId;
  doc["name"] = static_cast<const char *>(saved.name);
  doc["board"] = static_cast<const char *>(board::kSpec.id);
  doc["config"] = plugins::board_config_state_name(plugins::modbus_config_state());
  JsonObject limits = doc["limits"].to<JsonObject>();
  limits["channels"] = cfg::kModbusMaxChannels;
  limits["name"] = modbus_model::kNameMax;
  limits["period_min_ms"] = modbus_model::kPeriodMinMs;
  limits["period_max_ms"] = modbus_model::kPeriodMaxMs;
  JsonArray list = doc["buses"].to<JsonArray>();
  for (uint8_t i = 0; i < b.rs485_count; ++i)
  {
    JsonObject o = list.add<JsonObject>();
    o["id"] = static_cast<const char *>(b.rs485[i].id);
    o["name"] = static_cast<const char *>(b.rs485[i].name);
    o["enabled"] = b.rs485[i].enabled;
  }
  modbus_model::write_channels(saved, doc["channels"].to<JsonArray>());
  return send_json(req, 200, doc);
}

// Body {"name"?, "channels": [...]} of at most cfg::kModbusFileMaxBytes: validated by lib/plugins/modbus_model (a
// channel without an id gets one from its name, every bus must be in the saved list and switched on); an unchanged
// configuration answers without a write.
esp_err_t modbus_config_put(httpd_req_t *req)
{
  JsonDocument doc(psram::json());
  if (!read_json(req, doc, cfg::kModbusFileMaxBytes))
  {
    return ESP_OK;
  }
  if (!doc.is<JsonObject>())
  {
    return send_error(req, 400, "konfiguracja musi być obiektem JSON");
  }
  // Two configurations are about 8 KB: PSRAM, not the httpd stack.
  const psram::Array<modbus_model::Config> work = psram::make_array<modbus_model::Config>(2);
  const psram::Array<board_model::BusesConfig> buses = psram::make_array<board_model::BusesConfig>(1);
  if (!work || !buses)
  {
    return send_error(req, 500, "brak pamięci");
  }
  modbus_model::Config &saved = *new (&work[0]) modbus_model::Config();
  modbus_model::Config &next = *new (&work[1]) modbus_model::Config();
  board_model::BusesConfig &b = *new (&buses[0]) board_model::BusesConfig();
  plugins::modbus_config_saved(saved);
  if (!plugins::buses_saved(b))
  {
    return send_error(req, 503, "lista magistral jest zajęta – spróbuj ponownie");
  }
  const modbus_model::ConfigResult r = validate(doc, saved, b, next);
  if (r.error != modbus_model::ConfigError::Ok)
  {
    return send_config_error(req, r);
  }
  if (modbus_model::config_equal(saved, next))
  {
    JsonDocument resp(psram::json());
    resp["ok"] = true;
    resp["changed"] = false;
    return send_json(req, 200, resp);
  }
  const psram::Array<char> text = psram::make_array<char>(cfg::kModbusFileMaxBytes);
  if (!text)
  {
    return send_error(req, 500, "brak pamięci");
  }
  const std::size_t n = modbus_model::write_config(next, board::kSpec.id, doc, text.get(), cfg::kModbusFileMaxBytes);
  if (n == 0)
  {
    return send_error(req, 400, "konfiguracja za duża – usuń kanały albo skróć nazwy");
  }
  supervisor::WdtRequestGuard wdt("http_modbus");
  const plugins::FileWriteResult written = plugins::write_file(plugins::kModbusConfigPath, text.get(), n, wdt);
  if (written != plugins::FileWriteResult::Ok)
  {
    LOGW(kTag, "modbus config not saved (%u)", static_cast<unsigned>(written));
    return send_write_error(req, written);
  }
  if (!plugins::note_modbus_config_saved(next))
  {
    return send_error(req, 500, "konfiguracja zapisana, zadziała po ponownym uruchomieniu");
  }
  LOGI(kTag, "modbus config saved, %u channels", static_cast<unsigned>(next.count));
  JsonDocument resp(psram::json());
  resp["ok"] = true;
  resp["changed"] = true;
  return send_json(req, 200, resp);
}

// One instance, enabled while it has channels; counters from the status copy.
void modbus_plugin_entry(JsonObject plugin)
{
  const plugins::ModbusStatus st = plugins::modbus_status();
  plugin["id"] = modbus_model::kPluginId;
  plugin["type"] = modbus_model::kPluginId;
  plugin["name"] = modbus_model::kDefaultName;
  plugin["title"] = kTitle;
  plugin["builtin"] = true;
  plugin["enabled"] = st.channels > 0;
  plugin["config"] = plugins::board_config_state_name(st.config);
  plugin["channels"] = st.channels;
  plugin["binding_issues"] = st.binding_issues;
}

// One built-in instance.
void modbus_type_entry(JsonObject type)
{
  type["type"] = modbus_model::kPluginId;
  type["title"] = kTitle;
  type["builtin"] = true;
  type["max_instances"] = 1;
  type["instances"] = 1;
  type["can_add"] = false;
  type["reason"] = "wtyczka wbudowana";
}

// Channels of the view (with the port that names each one) and the binding issues.
void fill_modbus_state(JsonObject out)
{
  const std::size_t n = plugins::modbus_channel_count();
  JsonArray channels = out["channels"].to<JsonArray>();
  for (std::size_t i = 0; i < n; ++i)
  {
    plugins::ModbusChannelView v;
    if (!plugins::modbus_channel_at(i, v))
    {
      continue;
    }
    JsonObject o = channels.add<JsonObject>();
    o["id"] = static_cast<const char *>(v.id);
    o["bound"] = v.bound;
    o["linked"] = v.linked;
    o["sn"] = v.sn;
    o["port"] = static_cast<const char *>(v.port);
    o["issue"] = plugins::binding_issue_name(v.issue);
    o["output"] = v.output;
    o["paused"] = v.paused;
    o["has_value"] = v.has_value;
    o["value"] = v.value;
    o["age_s"] = v.age_s;
    o["errors"] = v.errors;
    o["last_error"] = modbus_model::channel_error_name(v.last_error);
    o["last_exception"] = v.last_exception;
  }
  out["no_data"] = plugins::modbus_status().no_data;
  const std::size_t issues = plugins::modbus_binding_issue_count();
  out["binding_issue_count"] = static_cast<int>(issues);
  JsonArray list = out["binding_issues"].to<JsonArray>();
  for (std::size_t i = 0; i < issues; ++i)
  {
    plugins::BindingIssueView v;
    if (!plugins::modbus_binding_issue_at(i, v))
    {
      break;
    }
    JsonObject o = list.add<JsonObject>();
    o["sn"] = v.sn;
    o["port"] = static_cast<const char *>(v.port != nullptr ? v.port : "");
    o["target"] = static_cast<const char *>(v.target);
    o["issue"] = plugins::binding_issue_name(v.issue);
  }
}

// Every field of ModbusStatus under its API name (docs/api.md).
void fill_modbus_status(JsonObject out)
{
  const plugins::ModbusStatus st = plugins::modbus_status();
  out["channels"] = st.channels;
  out["bound"] = st.bound;
  out["no_data"] = st.no_data;
  out["failing"] = st.failing;
  out["binding_issues"] = st.binding_issues;
  out["errors"] = st.errors;
  out["no_memory"] = st.no_memory;
  out["config"] = plugins::board_config_state_name(st.config);
}

} // namespace web

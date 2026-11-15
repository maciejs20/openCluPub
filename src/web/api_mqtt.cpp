// Web API of the MQTT plugin (docs/api.md, docs/clu-plugins.md 12.8):
//   GET /api/plugins/config?id=mqtt   channels, limits, load state, CA presence (via api_plugins.cpp),
//   PUT /api/plugins/config?id=mqtt   new channels: validated here, written to /plugins/mqtt.json by the
//                                     cluplug task, applied by the cluio task by their diff (the client
//                                     keeps running),
//   PUT /api/plugins/mqtt/ca          CA certificate (PEM text) for "mqtts://" in mode "ca"; an empty
//                                     body removes it; not registered on a board without TLS
//                                     (board::kFeatures.mqtt_tls false),
//   POST /api/plugins/mqtt/listen     starts ({"topic", "duration_s"}) or stops ({"stop": true}) the listen
//                                     session of the field picker (docs/clu-plugins.md 12.9); the cluio task
//                                     subscribes the filter and keeps the topics,
// plus the "mqtt" parts of GET /api/plugins, /api/plugins/state (channels with their last message and field
// paths, the listen session) and /api/status.
// The broker itself (URL, user, password, prefix, client id, keepalive, TLS mode) is in the settings
// (/api/config, group "MQTT").  Handlers run in the httpd task; they never touch files themselves.

#include "web/api_mqtt.h"

#include <cstdio>
#include <cstring>
#include <new>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "mqtt_inspect.h"
#include "mqtt_text.h"
#include "web/http_util.h"
#include "web/routes.h"

namespace web
{
namespace
{

constexpr const char *kTag = "api_mqtt";

// Writes one binding issue (same shape as the ESP32 ones in /api/status and /api/plugins/state).
void write_issue(JsonArray list, const plugins::BindingIssueView &v)
{
  JsonObject o = list.add<JsonObject>();
  o["sn"] = v.sn;
  o["port"] = static_cast<const char *>(v.port != nullptr ? v.port : "");
  o["target"] = static_cast<const char *>(v.target);
  o["issue"] = plugins::binding_issue_name(v.issue);
}

// Work buffers of the channel writers (PSRAM, one per answer): the last message of a channel, its field paths
// and the text of a missing field.
struct MessageWork
{
  char msg[cfg::kMqttLastPayloadBytes + 1] = {};
  mqtt_model::KeyPaths keys;
  char hint[192] = {};
};

// Polish text of a refused listen filter (lib/plugins/mqtt_model listen_filter_check).
const char *filter_error_text(mqtt_model::FilterError e)
{
  switch (e)
  {
  case mqtt_model::FilterError::Empty: return "wpisz temat";
  case mqtt_model::FilterError::TooLong: return "temat za długi";
  case mqtt_model::FilterError::BadWildcard: return "+ i # muszą być całym poziomem tematu, # tylko na końcu";
  case mqtt_model::FilterError::NoRoot: return "pierwszy poziom tematu musi być nazwą (np. zigbee2mqtt/#)";
  case mqtt_model::FilterError::Ok: break;
  }
  return "błędny temat";
}

// Writes the field paths of the last message of a channel (kept in `w.msg`) and, when its last message was refused
// for a missing field, the Polish text naming the alternatives (lib/plugins/mqtt_model field_missing_text).
void write_fields(JsonObject o, const plugins::MqttChannelView &v, MessageWork &w)
{
  const bool object =
      mqtt_model::json_key_paths(w.msg, std::strlen(w.msg), cfg::kMqttFieldMax, psram::json(), w.keys);
  JsonArray fields = o["fields"].to<JsonArray>();
  for (uint8_t k = 0; object && k < w.keys.count; ++k)
  {
    fields.add(static_cast<const char *>(w.keys.path[k]));
  }
  o["fields_more"] = object && w.keys.more;
  if (v.rejected && v.last_error == mqtt_model::DecodeError::FieldMissing &&
      mqtt_model::field_missing_text(v.field, w.keys, w.hint, sizeof w.hint) > 0)
  {
    o["field_hint"] = static_cast<const char *>(w.hint);
  }
}

// Writes the last message of input channel `index` (view `v`) under "message", with its field paths.
void write_message(JsonObject o, std::size_t index, const plugins::MqttChannelView &v, MessageWork &w)
{
  if (v.dir != mqtt_model::Dir::In || !v.has_msg || !plugins::mqtt_channel_message(index, w.msg, sizeof w.msg))
  {
    return;
  }
  JsonObject m = o["message"].to<JsonObject>();
  m["text"] = static_cast<const char *>(w.msg);
  m["truncated"] = v.msg_truncated;
  m["age_s"] = v.msg_age_s;
  write_fields(o, v, w);
}

// Writes the listen session under "listen" of /api/plugins/state (topics only while it runs).
void write_listen(JsonObject out)
{
  JsonObject l = out["listen"].to<JsonObject>();
  l["max_topics"] = cfg::kMqttListenTopics;
  l["payload_bytes"] = cfg::kMqttLastPayloadBytes;
  l["min_s"] = cfg::kMqttListenMinS;
  l["max_s"] = cfg::kMqttListenMaxS;
  const psram::Array<plugins::MqttListenTopicView> topics =
      psram::make_array<plugins::MqttListenTopicView>(cfg::kMqttListenTopics > 0 ? cfg::kMqttListenTopics : 1);
  plugins::MqttListenHead head;
  if (!topics || !plugins::mqtt_listen_copy(head, topics.get(), cfg::kMqttListenTopics))
  {
    l["active"] = false;
    return;
  }
  l["active"] = head.active;
  l["no_memory"] = head.no_memory;
  if (!head.active)
  {
    return;
  }
  l["topic"] = static_cast<const char *>(head.filter);
  l["subscribed"] = head.subscribed;
  l["shared"] = head.shared;
  l["remaining_s"] = head.remaining_s;
  l["dropped"] = head.dropped;
  JsonArray list = l["topics"].to<JsonArray>();
  for (uint8_t i = 0; i < head.count; ++i)
  {
    const plugins::MqttListenTopicView &t = topics[i];
    JsonObject o = list.add<JsonObject>();
    o["topic"] = static_cast<const char *>(t.topic);
    o["payload"] = static_cast<const char *>(t.payload);
    o["truncated"] = t.truncated;
    o["age_s"] = t.age_s;
    o["count"] = t.count;
  }
}

// POST /api/plugins/mqtt/listen (auth): {"stop": true} ends the session; {"topic", "duration_s"} starts one (a
// running one is replaced: one session at a time).  The filter and the time are checked here; the cluio task
// applies the request in its next loop.
esp_err_t handle_listen_post(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  JsonDocument doc(psram::json());
  // The body holds at most the filter and two small fields.
  if (!read_json(req, doc, cfg::kMqttTopicMax + 64))
  {
    return ESP_OK;
  }
  plugins::MqttListenRequest r;
  r.start = !(doc["stop"] | false);
  if (r.start)
  {
    const char *topic = doc["topic"] | "";
    const mqtt_model::FilterError fe = mqtt_model::listen_filter_check(topic, cfg::kMqttTopicMax);
    if (fe != mqtt_model::FilterError::Ok)
    {
      return send_error(req, 400, filter_error_text(fe), "topic");
    }
    const uint32_t duration = doc["duration_s"] | 0u;
    if (!mqtt_model::listen_duration_ok(duration, cfg::kMqttListenMinS, cfg::kMqttListenMaxS))
    {
      return send_error(req, 400, "czas podsłuchu: od 1 do 5 minut", "duration_s");
    }
    std::snprintf(r.filter, sizeof r.filter, "%s", topic);
    r.duration_s = static_cast<uint16_t>(duration);
  }
  switch (plugins::mqtt_listen_request(r))
  {
  case plugins::MqttListenResult::Off:
    return send_error(req, 409, "MQTT jest wyłączone");
  case plugins::MqttListenResult::Busy:
    return send_error(req, 503, "openClu zajęty – spróbuj za chwilę");
  case plugins::MqttListenResult::Ok:
    break;
  }
  JsonDocument resp(psram::json());
  resp["ok"] = true;
  return send_json(req, 200, resp);
}

// Sends the answer of a failed file write (503 while busy or late, 500 otherwise).
esp_err_t send_write_error(httpd_req_t *req, plugins::FileWriteResult written)
{
  const int code = written == plugins::FileWriteResult::Busy || written == plugins::FileWriteResult::Timeout
                       ? 503
                       : 500;
  return send_error(req, code, file_write_error_text(written));
}

// PUT /api/plugins/mqtt/ca (auth): body = PEM text, empty = remove.  Checked with lib/plugins/mqtt_text, written
// by the cluplug task (the handler waits under the request watchdog), then the cluio task reloads it.
esp_err_t handle_ca_put(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  const psram::Array<char> body = psram::make_array<char>(cfg::kCluPlugFileMaxBytes + 1);
  if (!body)
  {
    return send_error(req, 500, "brak pamięci");
  }
  std::size_t len = 0;
  if (!read_body(req, body.get(), cfg::kCluPlugFileMaxBytes + 1, len))
  {
    return ESP_OK;
  }
  if (len > 0 && !mqtt_model::ca_pem_valid(body.get(), len))
  {
    return send_error(req, 400, "to nie jest certyfikat PEM (-----BEGIN CERTIFICATE-----)");
  }
  supervisor::WdtRequestGuard wdt("http_mqtt_ca");
  const plugins::FileWriteResult written = plugins::write_file(plugins::kMqttCaPath, body.get(), len, wdt);
  if (written != plugins::FileWriteResult::Ok)
  {
    LOGW(kTag, "CA not saved (%u)", static_cast<unsigned>(written));
    return send_write_error(req, written);
  }
  plugins::note_mqtt_ca_saved(len > 0);
  JsonDocument resp(psram::json());
  resp["ok"] = true;
  resp["ca_present"] = len > 0;
  return send_json(req, 200, resp);
}

} // namespace

// Saved channels (PSRAM copy), the limits for the form and the file state.
esp_err_t mqtt_config_get(httpd_req_t *req)
{
  const psram::Array<mqtt_model::Config> cfg = psram::make_array<mqtt_model::Config>(1);
  if (!cfg)
  {
    return send_error(req, 500, "brak pamięci");
  }
  mqtt_model::Config &saved = *new (&cfg[0]) mqtt_model::Config();
  plugins::mqtt_config_saved(saved);
  const plugins::MqttStatus st = plugins::mqtt_status();
  JsonDocument doc(psram::json());
  doc["id"] = mqtt_model::kPluginId;
  doc["type"] = mqtt_model::kPluginId;
  doc["name"] = static_cast<const char *>(saved.name);
  doc["board"] = static_cast<const char *>(board::kSpec.id);
  doc["config"] = plugins::board_config_state_name(plugins::mqtt_config_state());
  doc["ca_present"] = st.ca_present;
  doc["prefix"] = static_cast<const char *>(st.prefix);
  JsonObject limits = doc["limits"].to<JsonObject>();
  limits["channels"] = cfg::kMqttMaxChannels;
  limits["topic"] = cfg::kMqttTopicMax;
  limits["field"] = cfg::kMqttFieldMax;
  limits["payload"] = cfg::kMqttPayloadMax;
  limits["name"] = cfg::kMqttNameMax;
  limits["ca_bytes"] = cfg::kCluPlugFileMaxBytes;
  mqtt_model::write_channels(saved, doc["channels"].to<JsonArray>());
  return send_json(req, 200, doc);
}

// Body {"name"?, "channels": [...]} of at most cfg::kMqttFileMaxBytes: the common file fields are added
// here, the whole file is validated by lib/plugins/mqtt_model (a channel without an id gets one from its name),
// an unchanged configuration answers without a write.
esp_err_t mqtt_config_put(httpd_req_t *req)
{
  JsonDocument doc(psram::json());
  if (!read_json(req, doc, cfg::kMqttFileMaxBytes))
  {
    return ESP_OK;
  }
  if (!doc.is<JsonObject>())
  {
    return send_error(req, 400, "konfiguracja musi być obiektem JSON");
  }
  // Two configurations are about 18 KB: PSRAM, not the httpd stack.
  const psram::Array<mqtt_model::Config> work = psram::make_array<mqtt_model::Config>(2);
  if (!work)
  {
    return send_error(req, 500, "brak pamięci");
  }
  mqtt_model::Config &saved = *new (&work[0]) mqtt_model::Config();
  mqtt_model::Config &next = *new (&work[1]) mqtt_model::Config();
  plugins::mqtt_config_saved(saved);
  doc["type"] = mqtt_model::kPluginId;
  doc["schema"] = mqtt_model::kSchema;
  doc["board"] = static_cast<const char *>(board::kSpec.id);
  if (!doc["name"].is<const char *>())
  {
    doc["name"] = static_cast<const char *>(saved.name);
  }
  const mqtt_model::ConfigResult r =
      mqtt_model::parse_config(doc.as<JsonVariantConst>(), board::kSpec.id, plugins::mqtt_limits(), next);
  if (r.error != mqtt_model::ConfigError::Ok)
  {
    char field[24] = {};
    if (r.channel != 0xFF)
    {
      std::snprintf(field, sizeof field, "channels[%u]", static_cast<unsigned>(r.channel));
    }
    char text[64] = {};
    return send_error(req, 400, mqtt_model::config_result_text(r, cfg::kMqttTopicMax, text, sizeof text),
                      field[0] != '\0' ? field : nullptr);
  }
  if (mqtt_model::config_equal(saved, next))
  {
    JsonDocument resp(psram::json());
    resp["ok"] = true;
    resp["changed"] = false;
    return send_json(req, 200, resp);
  }
  const psram::Array<char> text = psram::make_array<char>(cfg::kMqttFileMaxBytes);
  if (!text)
  {
    return send_error(req, 500, "brak pamięci");
  }
  const std::size_t n = mqtt_model::write_config(next, board::kSpec.id, doc, text.get(), cfg::kMqttFileMaxBytes);
  if (n == 0)
  {
    return send_error(req, 400, "konfiguracja za duża – skróć tematy albo usuń kanały");
  }
  supervisor::WdtRequestGuard wdt("http_mqtt");
  const plugins::FileWriteResult written =
      plugins::write_file(plugins::kMqttConfigPath, text.get(), n, wdt);
  if (written != plugins::FileWriteResult::Ok)
  {
    LOGW(kTag, "mqtt config not saved (%u)", static_cast<unsigned>(written));
    return send_write_error(req, written);
  }
  if (!plugins::note_mqtt_config_saved(next))
  {
    return send_error(req, 500, "konfiguracja zapisana, zadziała po ponownym uruchomieniu");
  }
  LOGI(kTag, "mqtt config saved, %u channels", static_cast<unsigned>(next.count));
  JsonDocument resp(psram::json());
  resp["ok"] = true;
  resp["changed"] = true;
  return send_json(req, 200, resp);
}

// Built-in, enabled by the settings; counters from the status copy.
void mqtt_plugin_entry(JsonObject plugin)
{
  const plugins::MqttStatus st = plugins::mqtt_status();
  plugin["id"] = mqtt_model::kPluginId;
  plugin["type"] = mqtt_model::kPluginId;
  plugin["name"] = mqtt_model::kDefaultName;
  plugin["title"] = "MQTT – broker wiadomości";
  plugin["builtin"] = true;
  plugin["enabled"] = st.enabled;
  plugin["config"] = plugins::board_config_state_name(plugins::mqtt_config_state());
  plugin["channels"] = st.channels;
  plugin["binding_issues"] = st.binding_issues;
  plugin["level"] = mqtt_model::level_name(st.level);
}

// One instance, built in (switched on in the settings).
void mqtt_type_entry(JsonObject type)
{
  type["type"] = mqtt_model::kPluginId;
  type["title"] = "MQTT – broker wiadomości";
  type["builtin"] = true;
  type["max_instances"] = 1;
  type["instances"] = 1;
  type["can_add"] = false;
  type["reason"] = "wtyczka wbudowana, włączana w Ustawieniach";
}

// Channels of the view (with the port that names each one, fitting or not) and the binding issues.
void fill_mqtt_state(JsonObject out)
{
  const std::size_t n = plugins::mqtt_channel_count();
  // Without this buffer the channels go without their last message (the rest of the state stays).
  const psram::Array<MessageWork> work = psram::make_array<MessageWork>(1);
  JsonArray channels = out["channels"].to<JsonArray>();
  for (std::size_t i = 0; i < n; ++i)
  {
    plugins::MqttChannelView v;
    if (!plugins::mqtt_channel_at(i, v))
    {
      continue;
    }
    JsonObject o = channels.add<JsonObject>();
    o["id"] = static_cast<const char *>(v.id);
    o["name"] = static_cast<const char *>(v.name);
    o["field"] = static_cast<const char *>(v.field);
    o["dir"] = mqtt_model::dir_name(v.dir);
    o["bound"] = v.bound;
    o["linked"] = v.linked;
    o["paused"] = v.paused;
    o["topic"] = static_cast<const char *>(v.topic);
    if (v.linked)
    {
      o["sn"] = v.sn;
      o["port"] = static_cast<const char *>(v.port);
      o["issue"] = plugins::binding_issue_name(v.issue);
      o["unit"] = static_cast<const char *>(v.unit);
    }
    if (v.sensor)
    {
      // Bound to a 1-Wire sensor: its connection as the channel reports it (docs/clu-plugins.md 13.7).
      o["sensor"] = true;
      o["sensor_connected"] = v.sensor_connected;
      o["sensor_lost"] = v.sensor_lost;
    }
    o["has_value"] = v.has_value;
    o["value"] = static_cast<const char *>(v.value);
    o["age_s"] = v.age_s;
    o["errors"] = v.errors;
    o["last_error"] = mqtt_model::decode_error_name(v.last_error);
    o["rejected"] = v.rejected;
    if (work)
    {
      write_message(o, i, v, work[0]);
    }
  }
  const std::size_t issues = plugins::mqtt_binding_issue_count();
  out["binding_issue_count"] = static_cast<int>(issues);
  JsonArray list = out["binding_issues"].to<JsonArray>();
  for (std::size_t i = 0; i < issues; ++i)
  {
    plugins::BindingIssueView v;
    if (!plugins::mqtt_binding_issue_at(i, v))
    {
      break;
    }
    write_issue(list, v);
  }
  write_listen(out);
}

namespace
{

// Input channels whose last message was refused for a missing field, with the alternatives of that message (the
// dashboard offers them).  Nothing without the work buffer.
void write_field_missing(JsonArray list)
{
  const psram::Array<MessageWork> work = psram::make_array<MessageWork>(1);
  const std::size_t n = plugins::mqtt_channel_count();
  for (std::size_t i = 0; work && i < n; ++i)
  {
    plugins::MqttChannelView v;
    if (!plugins::mqtt_channel_at(i, v) || v.dir != mqtt_model::Dir::In || !v.rejected ||
        v.last_error != mqtt_model::DecodeError::FieldMissing || !v.has_msg ||
        !plugins::mqtt_channel_message(i, work[0].msg, sizeof work[0].msg))
    {
      continue;
    }
    JsonObject o = list.add<JsonObject>();
    o["id"] = static_cast<const char *>(v.id);
    o["name"] = static_cast<const char *>(v.name);
    o["field"] = static_cast<const char *>(v.field);
    write_fields(o, v, work[0]);
  }
}

} // namespace

// Every field of MqttStatus under its API name (docs/api.md).
void fill_mqtt_status(JsonObject out)
{
  const plugins::MqttStatus st = plugins::mqtt_status();
  out["enabled"] = st.enabled;
  out["level"] = mqtt_model::level_name(st.level);
  out["settings_valid"] = st.settings_valid;
  out["running"] = st.running;
  out["connected"] = st.connected;
  out["tls"] = st.tls;
  out["tls_insecure"] = st.tls_insecure;
  out["ca_present"] = st.ca_present;
  out["last_error"] = mqtt_model::last_error_name(st.last_error);
  if (st.last_error != mqtt_model::LastError::None)
  {
    out["last_error_age_s"] = st.last_error_age_s;
  }
  out["rx_per_s"] = st.rx_per_s;
  out["tx_per_s"] = st.tx_per_s;
  out["rx_per_min"] = st.rx_per_min;
  out["tx_per_min"] = st.tx_per_min;
  out["rx_total"] = st.rx_total;
  out["tx_total"] = st.tx_total;
  out["connects"] = st.connects;
  out["flapping"] = st.flapping;
  out["decode_errors"] = st.decode_errors;
  out["last_decode_error"] = mqtt_model::decode_error_name(st.last_decode_error);
  if (st.decode_errors > 0)
  {
    out["last_decode_error_age_s"] = st.last_decode_error_age_s;
  }
  out["decode_errors_recent"] = st.decode_errors_recent;
  out["publish_failed"] = st.publish_failed;
  out["publish_failed_recent"] = st.publish_failed_recent;
  out["events_dropped"] = st.events_dropped;
  out["channels"] = st.channels;
  out["no_data"] = st.no_data;
  out["binding_issues"] = st.binding_issues;
  out["mirror_ports"] = st.mirror_ports;
  out["mirror_no_memory"] = st.mirror_no_memory;
  out["temps_sensors"] = st.temps_sensors;
  out["temps_period_s"] = st.temps_period_s;
  out["config"] = plugins::board_config_state_name(st.config);
  out["prefix"] = static_cast<const char *>(st.prefix);
  write_field_missing(out["field_missing"].to<JsonArray>());
}

// Routes of this file: the listen session, and the CA only on a board with TLS (without it "mqtts://" is refused, so
// a CA has no use); the others go through the generic plugin routes.
void register_mqtt(httpd_handle_t server)
{
  static const httpd_uri_t listen_post = {"/api/plugins/mqtt/listen", HTTP_POST, handle_listen_post, nullptr};
  register_route(server, listen_post);
  if constexpr (!board::kFeatures.mqtt_tls)
  {
    return;
  }
  static const httpd_uri_t ca_put = {"/api/plugins/mqtt/ca", HTTP_PUT, handle_ca_put, nullptr};
  register_route(server, ca_put);
}

} // namespace web

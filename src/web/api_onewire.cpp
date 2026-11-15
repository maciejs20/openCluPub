// Web API of the 1-Wire plugin (docs/api.md, docs/clu-plugins.md 13):
//   GET  /api/plugins/config?id=onewire  the buses (and the first bus' switch and pin, deprecated), the pins that
//                                        may carry a bus, load state (via api_plugins.cpp),
//   PUT  /api/plugins/config?id=onewire  new switch and pin of the first bus (the other buses are kept; the bus
//                                        list itself is edited with PUT /api/board/buses): validated here (pin
//                                        capability, conflict with an ESP32 channel), written to
//                                        /plugins/onewire.json by the cluplug task, applied by the cluio task,
//   POST /api/plugins/onewire/scan       asks for a scan of every enabled bus (result in /api/plugins/state),
//   GET  /api/plugins/onewire/sensors    candidates of the "Czujniki 1-Wire" table of a hub module: the bus
//                                        thermometers and the MQTT input channels of type "temperature", one
//                                        row per thermometer ROM (lib/plugins/onewire_model build_candidates),
//   GET  /api/plugins/onewire/check      check of a thermometer id typed by hand (ROM with CRC, or SN),
//   GET/PUT /api/plugins/onewire/calibration  the thermometer correction (registered here, api_onewire_cal.cpp),
// plus the "onewire" parts of GET /api/plugins, /api/plugins/state and /api/status (with the lost sensors
// of both sources).  Handlers run in the httpd task; they never touch files or the bus themselves.

#include "web/api_onewire.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <type_traits>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "grenton/grenton.h"
#include "hub_sensors.h"
#include "web/api_mqtt.h"
#include "web/http_util.h"
#include "web/json_reply.h"
#include "web/routes.h"

namespace web
{
namespace
{

constexpr const char *kTag = "api_onewire";

// Title of the plugin on the page.
constexpr char kTitle[] = "1-Wire – czujniki temperatury";

// Board view of the pin check with the saved board function modes (what the next start uses).
onewire_model::BoardView board_view(const board_model::BoardConfig &saved)
{
  return onewire_model::BoardView{board::kSpec.id,    board::kSpec.pins,
                                  board::kSpec.pin_count, board::kSpec.functions,
                                  board::kSpec.function_count, saved.mode, board::kSpec.bus_max.onewire};
}

// One entry per bus of `st` (docs/api.md onewire.buses[]): id, pin, state and the per-bus counts.
void write_buses(JsonArray list, const plugins::OneWireStatus &st)
{
  for (uint8_t i = 0; i < st.bus_count && i < onewire_model::kBusMax; ++i)
  {
    const plugins::OneWireBusStatus &b = st.buses[i];
    JsonObject o = list.add<JsonObject>();
    o["id"] = static_cast<const char *>(b.id);
    if (b.gpio != onewire_model::kNoPin)
    {
      o["gpio"] = b.gpio;
    }
    o["state"] = onewire_model::bus_state_name(b.state);
    o["sensors"] = b.sensors;
    o["present"] = b.present;
    o["lost"] = b.lost;
    o["crc_errors"] = b.crc_errors;
    o["scanning"] = b.scanning;
    o["too_many"] = b.too_many;
    o["duplicate_roms"] = b.duplicate_roms;
  }
}

// POST /api/plugins/onewire/scan (auth): hands the request to the cluio task; 409 while the plugin is off.
esp_err_t handle_scan_post(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  if (!plugins::onewire_request_scan())
  {
    return send_error(req, 409, "wtyczka 1-Wire jest wyłączona");
  }
  LOGI(kTag, "scan requested");
  JsonDocument resp(psram::json());
  resp["ok"] = true;
  resp["queued"] = true;
  return send_json(req, 200, resp);
}

} // namespace

// Saved buses (the first one's switch and pin also flat, deprecated), every pin of the table with the 1-Wire
// capability (and whether an ESP32 channel uses it now), the load state.
esp_err_t onewire_config_get(httpd_req_t *req)
{
  onewire_model::Config saved;
  plugins::onewire_config_saved(saved);
  const board_model::BoardConfig board = plugins::board_config_saved();
  const plugins::Esp32Config esp = plugins::esp32_config_saved();
  JsonDocument doc(psram::json());
  doc["id"] = onewire_model::kPluginId;
  doc["type"] = onewire_model::kPluginId;
  doc["name"] = static_cast<const char *>(saved.name);
  doc["board"] = static_cast<const char *>(board::kSpec.id);
  doc["config"] = plugins::board_config_state_name(plugins::onewire_config_state());
  doc["enabled"] = saved.bus_count > 0 && saved.buses[0].enabled;
  if (saved.bus_count > 0 && saved.buses[0].gpio != onewire_model::kNoPin)
  {
    doc["gpio"] = saved.buses[0].gpio;
  }
  JsonArray buses = doc["buses"].to<JsonArray>();
  for (uint8_t i = 0; i < saved.bus_count && i < onewire_model::kBusMax; ++i)
  {
    JsonObject o = buses.add<JsonObject>();
    o["id"] = static_cast<const char *>(saved.buses[i].id);
    o["enabled"] = saved.buses[i].enabled;
    if (saved.buses[i].gpio != onewire_model::kNoPin)
    {
      o["gpio"] = saved.buses[i].gpio;
    }
  }
  JsonArray pins = doc["pins"].to<JsonArray>();
  for (uint8_t i = 0; i < board::kSpec.pin_count; ++i)
  {
    const board_model::BoardPin &p = board::kSpec.pins[i];
    if (board_model::check_pin_alloc(p.gpio, board_model::ChannelMode::OneWire, board::kSpec.pins,
                                     board::kSpec.pin_count, board::kSpec.functions,
                                     board::kSpec.function_count, board.mode) != board_model::PinAllocError::Ok)
    {
      continue;
    }
    JsonObject o = pins.add<JsonObject>();
    o["gpio"] = p.gpio;
    if (p.connector != nullptr && p.connector[0] != '\0')
    {
      o["connector"] = static_cast<const char *>(p.connector);
    }
    o["esp32_in_use"] = onewire_model::pin_conflict(esp, p.gpio);
  }
  JsonObject limits = doc["limits"].to<JsonObject>();
  limits["sensors"] = onewire_model::kSensorCap;
  limits["period_s"] = cfg::kOneWirePeriodMs / 1000u;
  limits["lost_after_reads"] = cfg::kOneWireLostAfterReads;
  return send_json(req, 200, doc);
}

// Body {"name"?, "enabled": bool, "gpio"?: int} for the first bus: the common file fields are added here, the
// body is validated by lib/plugins/onewire_model with the saved board modes as a schema 1 file (one bus), then
// it replaces the first saved bus (keeping its id; off without a pin removes it) and the other buses stay.  A pin
// an ESP32 channel uses or another bus has is refused (the owner keeps it, docs/clu-plugins.md 4.3), an unchanged
// configuration answers without a write.
esp_err_t onewire_config_put(httpd_req_t *req)
{
  JsonDocument doc(psram::json());
  if (!read_json(req, doc))
  {
    return ESP_OK;
  }
  if (!doc.is<JsonObject>())
  {
    return send_error(req, 400, "konfiguracja musi być obiektem JSON");
  }
  onewire_model::Config saved;
  plugins::onewire_config_saved(saved);
  doc["type"] = onewire_model::kPluginId;
  doc["schema"] = onewire_model::kSchemaV1;
  doc["board"] = static_cast<const char *>(board::kSpec.id);
  if (!doc["name"].is<const char *>())
  {
    doc["name"] = static_cast<const char *>(saved.name);
  }
  onewire_model::Config next;
  const onewire_model::ConfigResult r =
      onewire_model::parse_config(doc.as<JsonVariantConst>(), board_view(plugins::board_config_saved()), next);
  if (r.error != onewire_model::ConfigError::Ok)
  {
    const bool pin_field = r.error == onewire_model::ConfigError::GpioInvalid ||
                           r.error == onewire_model::ConfigError::PinNotAllowed;
    return send_error(req, 400, onewire_model::config_error_text(r.error), pin_field ? "gpio" : nullptr);
  }
  onewire_model::merge_first_bus(saved, next);
  if (onewire_model::repeated_pin(next) >= 0)
  {
    return send_error(req, 400, onewire_model::config_error_text(onewire_model::ConfigError::PinRepeated), "gpio");
  }
  if (onewire_model::conflict_bus(plugins::esp32_config_saved(), next) >= 0)
  {
    return send_error(req, 409,
                      "ten pin jest kanałem wtyczki ESP32 – najpierw ustaw ten kanał na „wyłączony”", "gpio");
  }
  if (onewire_model::config_equal(saved, next))
  {
    JsonDocument resp(psram::json());
    resp["ok"] = true;
    resp["changed"] = false;
    return send_json(req, 200, resp);
  }
  // Every bus is rewritten (up to kBusMax with long ids), so the text gets the plugin file size, from PSRAM.
  const psram::Array<char> text = psram::make_array<char>(cfg::kCluPlugFileMaxBytes);
  if (!text)
  {
    return send_error(req, 500, "brak pamięci");
  }
  const std::size_t n =
      onewire_model::write_config(next, board::kSpec.id, doc, text.get(), cfg::kCluPlugFileMaxBytes);
  if (n == 0)
  {
    LOGE(kTag, "onewire config text does not fit");
    return send_error(req, 500, "zapis pliku nieudany");
  }
  supervisor::WdtRequestGuard wdt("http_onewire");
  const plugins::FileWriteResult written = plugins::write_file(plugins::kOneWireConfigPath, text.get(), n, wdt);
  if (written != plugins::FileWriteResult::Ok)
  {
    LOGW(kTag, "onewire config not saved (%u)", static_cast<unsigned>(written));
    const int code = written == plugins::FileWriteResult::Busy || written == plugins::FileWriteResult::Timeout
                         ? 503
                         : 500;
    return send_error(req, code, file_write_error_text(written));
  }
  if (!plugins::note_onewire_config_saved(next))
  {
    return send_error(req, 500, "konfiguracja zapisana, zadziała po ponownym uruchomieniu");
  }
  LOGI(kTag, "onewire config saved (%u bus(es))", static_cast<unsigned>(next.bus_count));
  JsonDocument resp(psram::json());
  resp["ok"] = true;
  resp["changed"] = true;
  return send_json(req, 200, resp);
}

// Longest text of GET /api/plugins/onewire/check?id=: a ROM with a few spaces around it.
constexpr std::size_t kIdTextMax = 24;

// Most bus sensors: every table of every bus.
constexpr std::size_t kBusSensorCap = onewire_model::kSensorCap * onewire_model::kBusMax;

// Most rows of the hub table: every sensor of the bus tables and every MQTT channel.
constexpr std::size_t kCandidateCap = kBusSensorCap + cfg::kMqttMaxChannels;

// Work memory of one GET /api/plugins/onewire/sensors (about 12 KB: PSRAM, never the httpd stack).
struct CandidateWork
{
  plugins::OneWireSensorView bus[kBusSensorCap];
  onewire_model::Rom roms[kBusSensorCap];
  plugins::MqttChannelView mqtt[cfg::kMqttMaxChannels];
  onewire_model::MqttSource sources[cfg::kMqttMaxChannels];
  onewire_model::Candidate out[kCandidateCap];
};

static_assert(std::is_trivially_destructible_v<CandidateWork>, "freed without a destructor call");

// Copies the bus sensors of the view (every bus) and their ROMs; returns their number.
std::size_t take_bus(CandidateWork &w)
{
  const std::size_t n = plugins::onewire_sensor_count();
  std::size_t k = 0;
  for (std::size_t i = 0; i < n && k < kBusSensorCap; ++i)
  {
    if (plugins::onewire_sensor_at(i, w.bus[k]) && onewire_model::rom_from_text(w.bus[k].rom, w.roms[k]))
    {
      ++k;
    }
  }
  return k;
}

// Copies the MQTT input channels of type "temperature" and the ROM each names; returns their number.
std::size_t take_mqtt(CandidateWork &w)
{
  const std::size_t n = plugins::mqtt_channel_count();
  std::size_t k = 0;
  for (std::size_t i = 0; i < n && k < cfg::kMqttMaxChannels; ++i)
  {
    plugins::MqttChannelView &v = w.mqtt[k];
    if (!plugins::mqtt_channel_at(i, v) || v.dir != mqtt_model::Dir::In ||
        v.type != mqtt_model::ChanType::Temperature)
    {
      continue;
    }
    w.sources[k] = onewire_model::MqttSource{};
    w.sources[k].has_rom = v.has_rom && onewire_model::rom_from_text(v.rom, w.sources[k].rom);
    ++k;
  }
  return k;
}

// Bus source of a candidate: binding target, its bus and pin, scan and answer state, last temperature.
void write_bus_source(JsonArray sources, const plugins::OneWireSensorView &v)
{
  JsonObject o = sources.add<JsonObject>();
  char target[sizeof "onewire/" + onewire_model::kRomTextLen];
  std::snprintf(target, sizeof target, "%s/%s", onewire_model::kPluginId, v.rom);
  o["kind"] = "bus";
  o["target"] = static_cast<const char *>(target);
  o["bus"] = static_cast<const char *>(v.bus);
  if (v.gpio != onewire_model::kNoPin)
  {
    o["gpio"] = v.gpio;
  }
  o["found"] = v.found;
  o["present"] = v.present;
  o["lost"] = v.lost;
  o["has_value"] = v.has_value;
  if (v.has_value)
  {
    o["temp"] = static_cast<double>(v.tenths) / 10.0;
    o["age_s"] = v.age_s;
  }
}

// MQTT source of a candidate: binding target, channel id, topic, pause, timeout and the sensor state.
void write_mqtt_source(JsonArray sources, const plugins::MqttChannelView &v)
{
  JsonObject o = sources.add<JsonObject>();
  char target[sizeof "mqtt/" + mqtt_model::kIdMax];
  std::snprintf(target, sizeof target, "%s/%s", mqtt_model::kPluginId, v.id);
  o["kind"] = "mqtt";
  o["target"] = static_cast<const char *>(target);
  o["id"] = static_cast<const char *>(v.id);
  o["topic"] = static_cast<const char *>(v.source_topic);
  o["paused"] = v.paused;
  o["timeout_s"] = v.timeout_s;
  o["lost"] = v.sensor_lost;
  o["has_value"] = v.has_value;
  if (v.has_value)
  {
    o["value"] = static_cast<const char *>(v.value);
    o["age_s"] = v.age_s;
  }
}

// One row into `o`: ROM, the SN the CLU gives it, family and generated device name (with a ROM), duplicate flag,
// then its sources.
void write_candidate(JsonObject o, const CandidateWork &w, const onewire_model::Candidate &c)
{
  if (c.has_rom)
  {
    char rom[onewire_model::kRomTextLen + 1];
    onewire_model::rom_to_text(c.rom, rom);
    char name[onewire_model::kSensorNameLen + 1];
    onewire_model::sensor_name(&c.rom, c.sn, name, sizeof name);
    o["rom"] = static_cast<const char *>(rom);
    o["sn"] = c.sn;
    o["family"] = onewire_model::family_name(onewire_model::family_of(c.rom));
    o["name"] = static_cast<const char *>(name);
  }
  o["duplicate"] = c.duplicate;
  JsonArray sources = o["sources"].to<JsonArray>();
  if (c.bus != onewire_model::kNoSource)
  {
    write_bus_source(sources, w.bus[c.bus]);
  }
  if (c.mqtt != onewire_model::kNoSource)
  {
    write_mqtt_source(sources, w.mqtt[c.mqtt]);
  }
}

// GET /api/plugins/onewire/sensors: the limits, the state of every bus (and the deprecated single "bus" object:
// the totals with the worst state) and the candidates one element at a time (docs/api.md, Z-743).  Read only.
esp_err_t handle_sensors_get(httpd_req_t *req)
{
  const std::unique_ptr<void, psram::Free> mem(psram::allocate(sizeof(CandidateWork)));
  if (mem == nullptr)
  {
    return send_error(req, 500, "brak pamięci");
  }
  // CandidateWork has only trivially destructible members: freeing the block ends it.
  CandidateWork *const w = new (mem.get()) CandidateWork{};
  const std::size_t bus_n = take_bus(*w);
  const std::size_t mqtt_n = take_mqtt(*w);
  const std::size_t n = onewire_model::build_candidates(w->roms, bus_n, w->sources, mqtt_n, w->out, kCandidateCap);
  const plugins::OneWireStatus st = plugins::onewire_status();
  JsonReply r(req, 200);
  JsonDocument &doc = r.doc();
  JsonObject limits = doc["limits"].to<JsonObject>();
  limits["per_hub"] = grenton::devices::limits().sensors_per_hub;
  limits["total"] = grenton::devices::limits().sensors;
  JsonObject bus = doc["bus"].to<JsonObject>();
  bus["enabled"] = st.enabled;
  bus["state"] = onewire_model::bus_state_name(st.bus);
  bus["scanning"] = st.scanning;
  bus["scanned"] = st.scanned;
  if (st.scanned)
  {
    bus["last_scan_age_s"] = st.last_scan_age_s;
  }
  write_buses(doc["buses"].to<JsonArray>(), st);
  doc["mqtt_enabled"] = plugins::mqtt_status().enabled;
  r.put();
  r.open_array("candidates");
  for (std::size_t i = 0; i < n; ++i)
  {
    write_candidate(r.doc().to<JsonObject>(), *w, w->out[i]);
    r.put_element();
  }
  return r.finish();
}

// GET /api/plugins/onewire/check?id=<text>: a typed ROM (CRC, thermometer family) or SN (1..4294967295,
// not the panel SN) -> the SN, the ROM and the generated device name; 400 with the Polish reason
// (field "id").  Whether the SN is taken is checked by the page against the list it edits and again by
// PUT /api/clu/devices.
esp_err_t handle_check_get(httpd_req_t *req)
{
  char query[64];
  char text[kIdTextMax + 1] = {};
  if (httpd_req_get_url_query_str(req, query, sizeof query) != ESP_OK ||
      httpd_query_key_value(query, "id", text, sizeof text) != ESP_OK)
  {
    text[0] = '\0';
  }
  onewire_model::SensorId id;
  const onewire_model::IdResult r = onewire_model::parse_sensor_id(text, grenton::status().sn, id);
  if (!onewire_model::id_ok(r))
  {
    return send_error(req, 400, onewire_model::id_result_text(r), "id");
  }
  char name[onewire_model::kSensorNameLen + 1];
  onewire_model::sensor_name(id.has_rom ? &id.rom : nullptr, id.sn, name, sizeof name);
  JsonDocument doc(psram::json());
  doc["ok"] = true;
  doc["kind"] = onewire_model::id_result_name(r);
  doc["sn"] = id.sn;
  if (id.has_rom)
  {
    char rom[onewire_model::kRomTextLen + 1];
    onewire_model::rom_to_text(id.rom, rom);
    doc["rom"] = static_cast<const char *>(rom);
  }
  doc["name"] = static_cast<const char *>(name);
  return send_json(req, 200, doc);
}

// Built-in, switched on in its own configuration; counters from the status copy.
void onewire_plugin_entry(JsonObject plugin)
{
  const plugins::OneWireStatus st = plugins::onewire_status();
  onewire_model::Config saved;
  plugins::onewire_config_saved(saved);
  plugin["id"] = onewire_model::kPluginId;
  plugin["type"] = onewire_model::kPluginId;
  plugin["name"] = static_cast<const char *>(saved.name);
  plugin["title"] = kTitle;
  plugin["builtin"] = true;
  plugin["enabled"] = st.enabled;
  plugin["config"] = plugins::board_config_state_name(plugins::onewire_config_state());
  plugin["channels"] = st.sensors;
  plugin["binding_issues"] = st.binding_issues;
  plugin["level"] = onewire_model::level_name(st.level);
}

// One instance, built in.
void onewire_type_entry(JsonObject type)
{
  type["type"] = onewire_model::kPluginId;
  type["title"] = kTitle;
  type["builtin"] = true;
  type["max_instances"] = 1;
  type["instances"] = 1;
  type["can_add"] = false;
  type["reason"] = "wtyczka wbudowana, włączana w zakładce Wtyczki";
}

// "onewire": the buses, the sensors of the view (with their bus) one element at a time, and the binding issues.
void fill_onewire_state(JsonReply &r)
{
  r.open_object("onewire");
  write_buses(r.doc()["buses"].to<JsonArray>(), plugins::onewire_status());
  r.put();
  const std::size_t n = plugins::onewire_sensor_count();
  r.open_array("sensors");
  for (std::size_t i = 0; i < n; ++i)
  {
    plugins::OneWireSensorView v;
    if (!plugins::onewire_sensor_at(i, v))
    {
      continue;
    }
    JsonObject o = r.doc().to<JsonObject>();
    o["rom"] = static_cast<const char *>(v.rom);
    o["family"] = onewire_model::family_name(v.family);
    o["bus"] = static_cast<const char *>(v.bus);
    if (v.gpio != onewire_model::kNoPin)
    {
      o["gpio"] = v.gpio;
    }
    o["clu_sn"] = v.clu_sn;
    o["found"] = v.found;
    o["bound"] = v.bound;
    if (v.bound)
    {
      o["sn"] = v.sn;
    }
    o["present"] = v.present;
    o["lost"] = v.lost;
    o["has_value"] = v.has_value;
    if (v.has_value)
    {
      o["temp"] = static_cast<double>(v.tenths) / 10.0;
      o["corrected"] = v.corrected;
      if (v.corrected)
      {
        o["raw_temp"] = static_cast<double>(v.raw_tenths) / 10.0;
      }
      o["bits"] = v.bits;
      o["age_s"] = v.age_s;
    }
    o["errors"] = v.errors;
    o["last_error"] = onewire_model::read_error_name(v.last_error);
    r.put_element();
  }
  r.close();
  JsonObject out = r.doc().to<JsonObject>();
  const std::size_t issues = plugins::onewire_binding_issue_count();
  out["binding_issue_count"] = static_cast<int>(issues);
  JsonArray list = out["binding_issues"].to<JsonArray>();
  for (std::size_t i = 0; i < issues; ++i)
  {
    plugins::BindingIssueView v;
    if (!plugins::onewire_binding_issue_at(i, v))
    {
      break;
    }
    JsonObject o = list.add<JsonObject>();
    o["sn"] = v.sn;
    o["port"] = static_cast<const char *>(v.port != nullptr ? v.port : "");
    o["target"] = static_cast<const char *>(v.target);
    o["issue"] = plugins::binding_issue_name(v.issue);
  }
  r.put();
  r.close();
}

// Lost sensors of both sources for the dashboard: a bound bus thermometer that stopped answering
// ({"sn", "source": "bus", "rom", "bus"}) and an MQTT input feeding a sensor whose messages stopped
// ({"sn", "source": "mqtt", "topic"}).  Views copied one at a time (the httpd stack takes one view).
void write_lost_sensors(JsonArray list)
{
  const std::size_t bus_n = plugins::onewire_sensor_count();
  for (std::size_t i = 0; i < bus_n; ++i)
  {
    plugins::OneWireSensorView v;
    if (!plugins::onewire_sensor_at(i, v) || !v.bound || !v.lost)
    {
      continue;
    }
    JsonObject o = list.add<JsonObject>();
    o["sn"] = v.sn;
    o["source"] = "bus";
    o["rom"] = static_cast<const char *>(v.rom);
    o["bus"] = static_cast<const char *>(v.bus);
  }
  const std::size_t mqtt_n = plugins::mqtt_channel_count();
  for (std::size_t i = 0; i < mqtt_n; ++i)
  {
    plugins::MqttChannelView v;
    if (!plugins::mqtt_channel_at(i, v) || !v.sensor || !v.sensor_lost)
    {
      continue;
    }
    JsonObject o = list.add<JsonObject>();
    o["sn"] = v.sn;
    o["source"] = "mqtt";
    o["topic"] = static_cast<const char *>(v.source_topic);
  }
}

// Every field of OneWireStatus under its API name (docs/api.md); "bus" and "gpio" are the deprecated single-bus
// fields (worst state, first pin), "buses" the per-bus entries.
void fill_onewire_status(JsonObject out)
{
  const plugins::OneWireStatus st = plugins::onewire_status();
  out["enabled"] = st.enabled;
  out["level"] = onewire_model::level_name(st.level);
  out["bus"] = onewire_model::bus_state_name(st.bus);
  if (st.gpio != onewire_model::kNoPin)
  {
    out["gpio"] = st.gpio;
  }
  out["sensors"] = st.sensors;
  out["present"] = st.present;
  out["lost"] = st.lost;
  out["bound"] = st.bound;
  out["unsupported"] = st.unsupported;
  out["crc_errors"] = st.crc_errors;
  out["read_errors"] = st.read_errors;
  out["scanning"] = st.scanning;
  out["scanned"] = st.scanned;
  if (st.scanned)
  {
    out["last_scan_age_s"] = st.last_scan_age_s;
    out["last_scan_found"] = st.last_scan_found;
    out["last_scan_result"] = onewire_model::search_result_name(st.last_scan_result);
  }
  out["too_many"] = st.too_many;
  out["binding_issues"] = st.binding_issues;
  out["duplicate_roms"] = st.duplicate_roms;
  out["config"] = plugins::board_config_state_name(st.config);
  write_buses(out["buses"].to<JsonArray>(), st);
  write_lost_sensors(out["lost_sensors"].to<JsonArray>());
  fill_onewire_cal_status(out["calibration"].to<JsonObject>());
}

// The three routes of this file and the two of the correction; the others go through the generic plugin routes.
void register_onewire(httpd_handle_t server)
{
  static const httpd_uri_t scan_post = {"/api/plugins/onewire/scan", HTTP_POST, handle_scan_post, nullptr};
  static const httpd_uri_t sensors_get = {"/api/plugins/onewire/sensors", HTTP_GET, handle_sensors_get, nullptr};
  static const httpd_uri_t check_get = {"/api/plugins/onewire/check", HTTP_GET, handle_check_get, nullptr};
  register_route(server, scan_post);
  register_route(server, sensors_get);
  register_route(server, check_get);
  register_onewire_cal(server);
}

} // namespace web

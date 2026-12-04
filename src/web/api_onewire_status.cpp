// The "onewire" part of /api/status (docs/api.md): the plugin status, the buses, the lost sensors of both sources and
// the view of the automatic binding (A-131, op. 2026-12-02).  Split from api_onewire.cpp.  httpd task; it reads only
// copies (plugin status, sensor and channel views, the grenton bind view).

#include "web/api_onewire.h"

#include <cstdint>
#include <memory>
#include <new>

#include "core/psram.h"
#include "grenton/grenton.h"
#include "web/api_mqtt.h"

namespace web
{
namespace
{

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

// The automatic binding (A-131): "new_sensors" [{"rom", "hub_sn"}] (bound thermometers the loaded project has no
// object for; the first cfg::kOneWireBindMax, "new_sensors_total" counts them all) and "unbound_new" [{"rom",
// "reason"}] (thermometers of the last pass left unbound), "new_hubs" [sn] (hub modules the binding created that
// still carry a new sensor).  Empty arrays when the view is not available.  The view
// (about 1 KB) is copied into a block of this request, not onto the httpd stack.
void write_bind_view(JsonObject out)
{
  JsonArray news = out["new_sensors"].to<JsonArray>();
  JsonArray unbound = out["unbound_new"].to<JsonArray>();
  std::unique_ptr<grenton::OneWireBindView, psram::Free> view(
      static_cast<grenton::OneWireBindView *>(psram::allocate(sizeof(grenton::OneWireBindView))));
  if (view == nullptr || !grenton::copy_onewire_bind(*new (view.get()) grenton::OneWireBindView{}))
  {
    out["new_sensors_total"] = 0;
    return;
  }
  out["new_sensors_total"] = view->new_total;
  for (std::uint8_t i = 0; i < view->new_count; ++i)
  {
    JsonObject o = news.add<JsonObject>();
    o["rom"] = static_cast<const char *>(view->news[i].rom);
    o["hub_sn"] = view->news[i].hub_sn;
  }
  JsonArray hubs = out["new_hubs"].to<JsonArray>();
  for (std::uint8_t i = 0; i < view->hub_count; ++i)
  {
    hubs.add(view->new_hubs[i]);
  }
  for (std::uint8_t i = 0; i < view->unbound_count; ++i)
  {
    JsonObject o = unbound.add<JsonObject>();
    o["rom"] = static_cast<const char *>(view->unbound[i].rom);
    o["reason"] = grenton::devices::autobind_reason(view->unbound[i].reason);
  }
}

} // namespace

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
  out["awaiting_sensors"] = st.awaiting_sensors;
  write_onewire_buses(out["buses"].to<JsonArray>(), st);
  write_lost_sensors(out["lost_sensors"].to<JsonArray>());
  write_bind_view(out);
  fill_onewire_cal_status(out["calibration"].to<JsonObject>());
}

} // namespace web

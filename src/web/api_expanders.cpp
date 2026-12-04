// PCF857x expander and own I2C bus part of the web API (see api_expanders.h): configuration of an expander's channels,
// its entries in the plugin list and state, and the scan of an own I2C bus.  Handlers run in the httpd task; they
// never touch a bus or a file themselves (the cluplug task does).

#include "web/api_expanders.h"

#include <Arduino.h>

#include <cstdio>
#include <cstring>
#include <new>

#include "app/app_config.h"
#include "board_config.h"
#include "bsp/board.h"
#include "bus_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "pcf_model.h"
#include "plugins/plugins.h"
#include "web/api_mqtt.h"
#include "web/plugin_json.h"
#include "web/http_util.h"

namespace web
{
namespace
{

constexpr const char *kTag = "api_board";
constexpr char kType[] = "pcf857x";
// Title of the expander plugin type and of every instance (plugin list and type registry).
constexpr char kTitle[] = "Ekspander PCF857x";

// Index of board device `id` in the spec, or -1.
int device_index(const char *id)
{
  for (uint8_t d = 0; d < board::kSpec.device_count && id != nullptr; ++d)
  {
    if (std::strcmp(board::kSpec.devices[d].id, id) == 0)
    {
      return d;
    }
  }
  return -1;
}

// Index of saved expander `id` in `cfg`, or -1.
int expander_index(const board_model::BusesConfig &cfg, const char *id)
{
  for (uint8_t i = 0; i < cfg.expander_count && id != nullptr; ++i)
  {
    if (std::strcmp(cfg.expanders[i].id, id) == 0)
    {
      return i;
    }
  }
  return -1;
}

// API name of a chip ("pcf8574", "pcf8574a", "pcf8575").
const char *chip_name(board_model::I2cChip chip)
{
  switch (chip)
  {
  case board_model::I2cChip::Pcf8574: return "pcf8574";
  case board_model::I2cChip::Pcf8574A: return "pcf8574a";
  case board_model::I2cChip::Pcf8575: return "pcf8575";
  case board_model::I2cChip::Any: break;
  }
  return "?";
}

// Channels of `pi` as {"<id>": {"mode", "invert"}} (the format of the PUT body and of the file).
void channels_json(JsonObject out, const plugins::PcfInstance &pi)
{
  char id[plugins::kPcfChannelIdMax + 1] = {};
  for (uint8_t b = 0; b < pi.count; ++b)
  {
    plugins::pcf_channel_id(pi, b, id, sizeof id);
    JsonObject o = out[static_cast<const char *>(id)].to<JsonObject>();
    const uint16_t bit = static_cast<uint16_t>(1u << b);
    const plugins::PcfMode mode = (pi.out_mask & bit) != 0  ? plugins::PcfMode::Dout
                                  : (pi.in_mask & bit) != 0 ? plugins::PcfMode::Din
                                                            : plugins::PcfMode::Off;
    o["mode"] = plugins::pcf_mode_name(mode);
    o["invert"] = (pi.invert_mask & bit) != 0;
  }
}

// GET answer of board device `d`: fixed channels, no bus fields to change.
esp_err_t device_config_get(httpd_req_t *req, int d)
{
  const board_model::BoardDevice &dev = board::kSpec.devices[d];
  plugins::PcfInstance pi;
  plugins::pcf_builtin_instance(dev, pi);
  JsonDocument doc(psram::json());
  doc["id"] = dev.id;
  doc["type"] = kType;
  doc["builtin"] = true;
  doc["name"] = dev.title;
  doc["chip"] = board_model::device_kind_name(dev.kind);
  doc["bus"] = "board";
  doc["addr"] = dev.i2c_addr;
  if (dev.int_gpio != plugins::kPcfNoGpio)
  {
    doc["int"] = dev.int_gpio;
  }
  else
  {
    doc["int"] = nullptr;
  }
  doc["active_low"] = dev.active_low;
  channels_json(doc["channels"].to<JsonObject>(), pi);
  return send_json(req, 200, doc);
}

// Owner of address `addr` on own bus `bus_id`: the saved expander there, if any.
const char *own_bus_owner(const board_model::BusesConfig &cfg, const char *bus_id, unsigned addr)
{
  for (uint8_t i = 0; i < cfg.expander_count; ++i)
  {
    if (cfg.expanders[i].addr == addr && std::strcmp(cfg.expanders[i].bus, bus_id) == 0)
    {
      return cfg.expanders[i].id;
    }
  }
  return nullptr;
}

// Calls `fn` with `out` for every instance of the published expander view (one view copy in PSRAM; none when the
// block is not available).
void for_each_expander(JsonArray out, void (*fn)(JsonArray, const plugins::ExpanderView &))
{
  const psram::Array<plugins::ExpanderView> view = psram::make_array<plugins::ExpanderView>(1);
  for (std::size_t i = 0; view && i < plugins::expander_count(); ++i)
  {
    if (plugins::expander_at(i, view[0]))
    {
      fn(out, view[0]);
    }
  }
}

// Context of write_own_bus_owner: the saved buses and the scanned bus id.
struct OwnBusCtx
{
  const board_model::BusesConfig &cfg;
  const char *bus_id;
};

// I2C scan owner on an own bus: the saved expander at `addr` ("plugin") or none ("unknown"); `ctx` is an OwnBusCtx.
void write_own_bus_owner(unsigned addr, const void *ctx, JsonObject entry)
{
  const OwnBusCtx &c = *static_cast<const OwnBusCtx *>(ctx);
  const char *owner = own_bus_owner(c.cfg, c.bus_id, addr);
  if (owner != nullptr)
  {
    entry["owner"] = owner;
    entry["owner_type"] = "plugin";
  }
  else
  {
    entry["owner"] = nullptr;
    entry["owner_type"] = "unknown";
  }
}

} // namespace

// Board device ids, then the saved operator expanders.
bool is_expander_id(const char *id)
{
  if (device_index(id) >= 0)
  {
    return true;
  }
  const psram::Array<board_model::BusesConfig> cfg = psram::make_array<board_model::BusesConfig>(1);
  if (!cfg)
  {
    return false;
  }
  board_model::BusesConfig &c = *new (&cfg[0]) board_model::BusesConfig();
  plugins::buses_saved(c);
  return expander_index(c, id) >= 0;
}

// Board device or saved expander; the bus fields come from the saved list, the channels from its file.
esp_err_t expander_config_get(httpd_req_t *req, const char *id)
{
  const int d = device_index(id);
  if (d >= 0)
  {
    return device_config_get(req, d);
  }
  const psram::Array<board_model::BusesConfig> cfg = psram::make_array<board_model::BusesConfig>(1);
  if (!cfg)
  {
    return send_error(req, 500, "brak pamięci");
  }
  board_model::BusesConfig &c = *new (&cfg[0]) board_model::BusesConfig();
  plugins::buses_saved(c);
  const int i = expander_index(c, id);
  if (i < 0)
  {
    return send_error(req, 404, "nie ma takiej wtyczki", "id");
  }
  const board_model::Expander &e = c.expanders[i];
  plugins::PcfInstance pi;
  plugins::pcf_operator_instance(e, pi);
  JsonDocument doc(psram::json());
  doc["id"] = static_cast<const char *>(e.id);
  doc["type"] = kType;
  doc["builtin"] = false;
  doc["name"] = static_cast<const char *>(e.name);
  doc["chip"] = chip_name(e.chip);
  doc["bus"] = static_cast<const char *>(e.bus);
  doc["addr"] = e.addr;
  if (e.int_gpio != plugins::kPcfNoGpio)
  {
    doc["int"] = e.int_gpio;
  }
  else
  {
    doc["int"] = nullptr;
  }
  doc["config"] = plugins::board_config_state_name(plugins::buses_config_state());
  doc["rev"] = plugins::board_rev();
  channels_json(doc["channels"].to<JsonObject>(), pi);
  return send_json(req, 200, doc);
}

// Order: built-in (409), body, revision (409), channels (400), unchanged (200 without a write), file written by the
// cluplug task with the saved bus fields, recorded, applied live by the plugin on the new revision.
esp_err_t expander_config_put(httpd_req_t *req, const char *id)
{
  if (device_index(id) >= 0)
  {
    return send_error(req, 409, "wbudowany ekspander płytki – kanały ustala płytka", "id");
  }
  JsonDocument doc(psram::json());
  if (!read_json(req, doc))
  {
    return ESP_OK;
  }
  if (!doc.is<JsonObject>() || !doc["channels"].is<JsonObject>())
  {
    return send_error(req, 400, "brak obiektu kanałów", "channels");
  }
  if (!board_model::board_rev_matches(doc.as<JsonVariantConst>(), plugins::board_rev()))
  {
    return send_error(req, 409, "Konfiguracja płytki zmieniła się – odśwież", "rev");
  }
  // Saved and next configuration (about 2 KB) and the file text: PSRAM, never the httpd stack.
  const psram::Array<board_model::BusesConfig> work = psram::make_array<board_model::BusesConfig>(2);
  const psram::Array<char> text = psram::make_array<char>(cfg::kCluPlugFileMaxBytes);
  if (!work || !text)
  {
    return send_error(req, 500, "brak pamięci");
  }
  board_model::BusesConfig &saved = *new (&work[0]) board_model::BusesConfig();
  board_model::BusesConfig &next = *new (&work[1]) board_model::BusesConfig();
  if (!plugins::buses_saved(saved))
  {
    return send_error(req, 503, "konfiguracja wtyczek jest zajęta – spróbuj ponownie");
  }
  const int i = expander_index(saved, id);
  if (i < 0)
  {
    return send_error(req, 404, "nie ma takiej wtyczki", "id");
  }
  next = saved;
  board_model::Expander &e = next.expanders[i];
  const plugins::PcfChannelsResult r =
      plugins::pcf_parse_channels(doc["channels"], plugins::pcf_chip_channels(e.chip), e.channels);
  if (!r.ok)
  {
    return send_error(req, 400, r.text, r.field);
  }
  JsonDocument resp(psram::json());
  resp["ok"] = true;
  if (board_model::expander_entry_equal(saved, next, static_cast<uint8_t>(i)))
  {
    resp["changed"] = false;
    return send_json(req, 200, resp);
  }
  JsonDocument scratch(psram::json());
  const std::size_t n =
      board_model::write_expander_file(e, board::kSpec.id, scratch, text.get(), cfg::kCluPlugFileMaxBytes);
  if (n == 0)
  {
    return send_error(req, 500, "plik za duży");
  }
  char path[cfg::kCluPlugFilePathMax] = {};
  plugins::expander_path(static_cast<uint8_t>(i), path, sizeof path);
  supervisor::WdtRequestGuard wdt("http_pcf");
  const plugins::FileWriteResult written = plugins::write_file(path, text.get(), n, wdt);
  if (written != plugins::FileWriteResult::Ok)
  {
    return send_write_error(req, written, path);
  }
  if (!plugins::note_buses_saved(next))
  {
    return send_error(req, 500, "konfiguracja zapisana, zadziała po ponownym uruchomieniu");
  }
  LOGI(kTag, "%s channels saved", id);
  resp["changed"] = true;
  resp["rev"] = plugins::board_rev();
  return send_json(req, 200, resp);
}

// One entry per instance of the published view.
void expander_plugin_entries(JsonArray plugins)
{
  for_each_expander(plugins, [](JsonArray list, const plugins::ExpanderView &v) {
    // Plugin list entry of one instance.
    JsonObject o = list.add<JsonObject>();
    o["id"] = static_cast<const char *>(v.id);
    o["type"] = kType;
    o["name"] = static_cast<const char *>(v.name);
    o["title"] = kTitle;
    o["builtin"] = v.builtin;
    o["enabled"] = v.state != plugins::PcfState::Off;
    o["state"] = plugins::pcf_state_name(v.state);
    o["channels"] = v.count;
  });
}

// Instances are added through the bus lists (PUT /api/board/buses), not here.
void expander_type_entry(JsonObject type)
{
  type["type"] = kType;
  type["title"] = kTitle;
  type["builtin"] = false;
  type["max_instances"] = plugins::build_limits().expanders;
  type["instances"] = static_cast<int>(plugins::expander_count());
  type["can_add"] = false;
  type["reason"] = "ekspandery dodaje się na liście magistral płytki";
}

// Every instance with its channels.
void fill_expander_state(JsonArray out)
{
  for_each_expander(out, [](JsonArray list, const plugins::ExpanderView &v) {
    // State entry of one instance with its channels.
    JsonObject o = list.add<JsonObject>();
    o["id"] = static_cast<const char *>(v.id);
    o["name"] = static_cast<const char *>(v.name);
    o["builtin"] = v.builtin;
    o["state"] = plugins::pcf_state_name(v.state);
    o["bus"] = static_cast<const char *>(v.bus);
    o["addr"] = v.addr;
    // The chip of a board device from its spec (a TCA9554 is not told apart from a PCF8574 by its address).
    const int d = v.builtin ? device_index(v.id) : -1;
    if (d >= 0)
    {
      o["chip"] = board_model::device_kind_name(board::kSpec.devices[d].kind);
    }
    JsonArray chans = o["channels"].to<JsonArray>();
    for (uint8_t b = 0; b < v.count; ++b)
    {
      const plugins::ExpanderChannelView &c = v.ch[b];
      JsonObject co = chans.add<JsonObject>();
      co["id"] = static_cast<const char *>(c.id);
      co["kind"] = plugins::pcf_mode_name(c.mode);
      co["invert"] = c.invert;
      co["value"] = c.value ? 1 : 0;
      co["bound"] = c.bound;
      if (c.bound)
      {
        co["sn"] = c.sn;
        co["port"] = static_cast<const char *>(c.port);
      }
    }
  });
}

// Same shape as the board scan; the owner of an address is the saved expander at it.
esp_err_t own_i2c_get(httpd_req_t *req, int index)
{
  plugins::OwnI2cScanView snap;
  plugins::OwnI2cView bus;
  if (!plugins::own_i2c_at(static_cast<size_t>(index), bus))
  {
    return send_error(req, 503, "stan magistrali niedostępny – spróbuj ponownie");
  }
  plugins::own_i2c_scan_view(static_cast<uint8_t>(index), snap);
  const psram::Array<board_model::BusesConfig> cfg = psram::make_array<board_model::BusesConfig>(1);
  if (!cfg)
  {
    return send_error(req, 500, "brak pamięci");
  }
  board_model::BusesConfig &c = *new (&cfg[0]) board_model::BusesConfig();
  plugins::buses_saved(c);
  JsonDocument doc(psram::json());
  doc["bus"] = static_cast<const char *>(bus.id);
  doc["running"] = bus.running;
  const OwnBusCtx ctx{ c, bus.id };
  write_i2c_scan(doc, I2cScanData{ snap.seq, snap.started_ms, snap.duration_ms, snap.complete, snap.found },
                 write_own_bus_owner, &ctx);
  return send_json(req, 200, doc);
}

// Flag only; the cluplug task scans.  `seq` = the last finished scan before the request.
esp_err_t own_i2c_scan_post(httpd_req_t *req, int index)
{
  plugins::OwnI2cScanView snap;
  plugins::own_i2c_scan_view(static_cast<uint8_t>(index), snap);
  plugins::own_i2c_scan_request(static_cast<uint8_t>(index));
  JsonDocument doc(psram::json());
  doc["queued"] = true;
  doc["seq"] = snap.seq;
  return send_json(req, 200, doc);
}

// Through the published bus list.
int own_bus_index(const char *bus_id)
{
  return plugins::own_i2c_index(bus_id);
}

} // namespace web

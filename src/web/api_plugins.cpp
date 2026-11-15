// Web API of the board and the connection plugins (docs/clu-plugins.md 3.3, 3.4, 6, 15; docs/api.md):
//   GET  /api/board/i2c       result of the board I2C scan with the owner of each address (?bus=<own bus id>: the
//                             scan of an own I2C bus, web/api_expanders.cpp),
//   POST /api/board/i2c/scan  asks for a new scan (the application loop runs it, an own bus scan the cluplug task;
//                             result via GET),
//   GET  /api/board/pins      pin table with the owner, conflicts and warning of each pin, board functions with
//                             saved and active mode, file state, revision and the bus lists,
//   PUT  /api/board/pins      new board function modes: validated here, written to
//                             /plugins/board.json by the cluplug task, restart after the save,
//   PUT  /api/board/buses     new plugin bus lists (1-Wire, RS485, own I2C, expanders): every claim of every plugin
//                             checked with check_resources(), files written by the cluplug task, applied live,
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

// Returns the board function modes as the plain mode index array check_pin_alloc() takes.
const uint8_t *modes_of(const board_model::BoardConfig &cfg)
{
  return cfg.mode;
}

// Mode name of function `index` in `cfg`, or "?" for an index out of range.
const char *mode_name(const board_model::BoardConfig &cfg, uint8_t index)
{
  const board_model::BoardFunction &fn = board::kSpec.functions[index];
  return cfg.mode[index] < fn.mode_count ? fn.modes[cfg.mode[index]] : "?";
}

// Address owner kind as JSON text.
const char *owner_type_str(board_model::I2cOwnerKind kind)
{
  if (kind == board_model::I2cOwnerKind::Board)
  {
    return "board";
  }
  if (kind == board_model::I2cOwnerKind::Plugin)
  {
    return "plugin";
  }
  return "unknown";
}

// JSON text of every GPIO role, indexed by the board_model::Role value (enumerator order).
constexpr const char *kRoleNames[] = {
  "none",     "lcd_data", "lcd_hsync", "lcd_vsync", "lcd_pclk", "lcd_de",   "touch_int", "i2c_sda",
  "i2c_scl",  "uart0_tx", "uart0_rx",  "sd_spi",    "rs485_tx", "rs485_rx", "usb_can",   "button",
  "strap",    "usb_jtag", "psram",     "eth",       "expander_int", "rf433",
  "rs485_de", "rtc_int",
};
static_assert(sizeof kRoleNames / sizeof kRoleNames[0] == static_cast<std::size_t>(board_model::Role::RtcInt) + 1,
              "kRoleNames must name every board_model::Role");

// GPIO role as JSON text ("?" for a value outside the enum).
const char *role_str(board_model::Role role)
{
  const auto index = static_cast<std::size_t>(role);
  return index < sizeof kRoleNames / sizeof kRoleNames[0] ? kRoleNames[index] : "?";
}

// "?bus=" of the I2C routes: kBusBoard without it or for "board" (on a board that has one), the own bus index for an
// own bus id, kBusAnswered after a 404 for anything else.
constexpr int kBusBoard = -1;
constexpr int kBusAnswered = -2;

// Bus named by the query of `req` (see above).
int i2c_bus_query(httpd_req_t *req)
{
  char query[48] = {};
  char bus[board_model::kBusIdMax + 1] = {};
  if (httpd_req_get_url_query_str(req, query, sizeof query) != ESP_OK ||
      httpd_query_key_value(query, "bus", bus, sizeof bus) != ESP_OK)
  {
    return kBusBoard;
  }
  if (std::strcmp(bus, "board") == 0 && board::kHasBoardI2c)
  {
    return kBusBoard;
  }
  int index = -1;
  if constexpr (board::kFeatures.i2c_expander)
  {
    index = own_bus_index(bus);
  }
  if (index < 0)
  {
    send_error(req, 404, "nie ma takiej magistrali I2C", "bus");
    return kBusAnswered;
  }
  return index;
}

// GET /api/board/i2c: copy of the last scan with the owner of every answering address.  `now_ms` is
// the panel time of the response, so the page can show the scan age without its own clock.
esp_err_t handle_board_i2c_get(httpd_req_t *req)
{
  const int bus = i2c_bus_query(req);
  if (bus == kBusAnswered)
  {
    return ESP_OK;
  }
  if (bus >= 0)
  {
    if constexpr (board::kFeatures.i2c_expander)
    {
      return own_i2c_get(req, bus);
    }
  }
  const bsp::I2cScanSnapshot snap = bsp::i2c_scan_snapshot();
  JsonDocument doc(psram::json());

  doc["bus"] = "board";
  doc["seq"] = snap.seq;
  doc["started_ms"] = snap.started_ms;
  doc["now_ms"] = static_cast<uint32_t>(millis());
  doc["duration_ms"] = snap.duration_ms;
  doc["complete"] = snap.complete;

  JsonArray addrs = doc["addresses"].to<JsonArray>();
  for (unsigned addr = 0x08; addr <= 0x77; ++addr)
  {
    if ((snap.found[addr / 8] & (1u << (addr % 8))) == 0)
    {
      continue;
    }
    const board_model::I2cOwner own = board_model::i2c_address_owner(
        static_cast<uint8_t>(addr),
        board::kSpec.i2c_reserved,
        board::kSpec.i2c_reserved_count);

    JsonObject entry = addrs.add<JsonObject>();
    entry["addr"] = addr;
    if (own.name != nullptr)
    {
      entry["owner"] = static_cast<const char *>(own.name);
    }
    else
    {
      entry["owner"] = nullptr;
    }
    entry["owner_type"] = owner_type_str(own.kind);
  }
  return send_json(req, 200, doc);
}

// POST /api/board/i2c/scan (auth): only sets the request flag; the scan never runs in httpd.  Returns
// the number of the last finished scan read before the request, so the page waits for a greater one
// even when the new scan finishes before its first GET.
esp_err_t handle_board_i2c_scan_post(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  const int bus = i2c_bus_query(req);
  if (bus == kBusAnswered)
  {
    return ESP_OK;
  }
  if (bus >= 0)
  {
    if constexpr (board::kFeatures.i2c_expander)
    {
      return own_i2c_scan_post(req, bus);
    }
  }
  const uint32_t seq = bsp::i2c_scan_snapshot().seq;
  bsp::request_i2c_scan();
  JsonDocument doc(psram::json());
  doc["queued"] = true;
  doc["seq"] = seq;
  return send_json(req, 200, doc);
}

// "binding_issue_count" and "binding_issues" of GET /api/plugins/state: the ESP32 binding issues (range_mismatch with
// its ranges and the inputs that fit).
void fill_state_issues(JsonDocument &doc)
{
  const std::size_t issues = plugins::binding_issue_count();
  doc["binding_issue_count"] = static_cast<int>(issues);
  JsonArray list = doc["binding_issues"].to<JsonArray>();
  for (std::size_t i = 0; i < issues; ++i)
  {
    plugins::BindingIssueView v;
    if (!plugins::binding_issue_at(i, v))
    {
      break;
    }
    JsonObject o = list.add<JsonObject>();
    o["sn"] = v.sn;
    o["port"] = static_cast<const char *>(v.port != nullptr ? v.port : "");
    o["target"] = static_cast<const char *>(v.target);
    o["issue"] = plugins::binding_issue_name(v.issue);
    if (v.issue == plugins::BindingIssue::RangeMismatch)
    {
      o["port_range"] = v.port_v;
      o["channel_range"] = static_cast<double>(v.channel_mv) / 1000.0;
      // The inputs this channel would fit, for the advice on the page ("ain4", "ain5").
      JsonArray fit = o["fit"].to<JsonArray>();
      const uint8_t mask = plugins::ain_fit_mask(v.channel_mv);
      for (uint8_t a = 0; a < plugins::kAinBindableCount; ++a)
      {
        if ((mask & (1u << a)) != 0)
        {
          char id[8];
          std::snprintf(id, sizeof id, "ain%u", static_cast<unsigned>(a));
          fit.add(static_cast<const char *>(id));
        }
      }
    }
  }
}

// The "expanders" array of GET /api/plugins/state on a board with the i2c_expander feature (G3 guard).
void fill_expanders(JsonDocument &doc)
{
  if constexpr (board::kFeatures.i2c_expander)
  {
    fill_expander_state(doc["expanders"].to<JsonArray>());
  }
}

// Most conflicting pins one answer lists.
constexpr size_t kConflictMax = 8;

// Writes the owner texts of every claimant of `c` into `out`.
void conflict_owners(JsonArray out, const board_model::ClaimSet &set, const board_model::PinConflict &c)
{
  for (uint8_t k = 0; k < c.count; ++k)
  {
    char owner[40] = {};
    board_model::claim_owner_text(set.groups, set.group_count, c.owners[k].plugin, c.owners[k].claim, owner,
                                  sizeof owner);
    out.add(static_cast<const char *>(owner));
  }
}

// The resource fields of one pin of GET /api/board/pins: no_pull, ain_full_scale_mv, owner, conflict, warning.
void pin_resources(JsonObject entry, const board_model::BoardPin &p, const board_model::ClaimSet &set,
                   const board_model::PinConflict *conflicts, size_t conflict_count,
                   const board_model::AllocResult &warn)
{
  entry["no_pull"] = (p.caps & board_model::kCapNoPull) != 0;
  entry["ain_full_scale_mv"] = p.ain_full_scale_mv;
  board_model::ClaimRef ref;
  if (board_model::find_pin_owner(set.groups, set.group_count, p.gpio, ref))
  {
    const board_model::Claim &cl = set.groups[ref.plugin].claims[ref.claim];
    JsonObject owner = entry["owner"].to<JsonObject>();
    owner["plugin"] = static_cast<const char *>(set.groups[ref.plugin].plugin);
    owner["use"] = board_model::pin_use_name(cl.use);
    if (cl.label != nullptr)
    {
      owner["label"] = static_cast<const char *>(cl.label);
    }
    else
    {
      owner["label"] = nullptr;
    }
  }
  else
  {
    entry["owner"] = nullptr;
  }
  JsonArray conflict = entry["conflict"].to<JsonArray>();
  for (size_t k = 0; k < conflict_count; ++k)
  {
    if (conflicts[k].gpio == p.gpio)
    {
      conflict_owners(conflict, set, conflicts[k]);
    }
  }
  entry["warning"] = nullptr;
  for (uint8_t k = 0; k < warn.warning_count; ++k)
  {
    if (warn.warnings[k].gpio == p.gpio)
    {
      entry["warning"] = board_model::alloc_warning_code(warn.warnings[k].code);
      break;
    }
  }
}

// The "buses" object of GET /api/board/pins: the saved lists, the board I2C bus with its reserved addresses (null
// without one), the free UART units and the most buses of each kind this build accepts.
void fill_buses(JsonObject out, const plugins::ResourceView &view)
{
  board_model::buses_to_json(out, view.buses);
  if (board::kHasBoardI2c)
  {
    JsonObject bb = out["board_bus"].to<JsonObject>();
    bb["sda"] = board::kI2cSda;
    bb["scl"] = board::kI2cScl;
    bb["hz"] = cfg::kI2cFrequencyHz;
    JsonArray reserved = bb["reserved"].to<JsonArray>();
    for (uint8_t i = 0; i < board::kSpec.i2c_reserved_count; ++i)
    {
      const board_model::I2cRange &r = board::kSpec.i2c_reserved[i];
      JsonObject o = reserved.add<JsonObject>();
      o["first"] = r.first;
      o["last"] = r.last;
      o["owner"] = static_cast<const char *>(r.owner);
    }
  }
  else
  {
    out["board_bus"] = nullptr;
  }
  uint8_t units[4] = {};
  const size_t free_units = board_model::free_uart_units(board::kSpec, view.claims.groups, view.claims.group_count,
                                                         units, sizeof units);
  JsonArray uart_units = out["uart_units"].to<JsonArray>();
  for (size_t i = 0; i < free_units; ++i)
  {
    uart_units.add(units[i]);
  }
  const board_model::ResourceLimits limits = plugins::build_limits();
  JsonObject max = out["max"].to<JsonObject>();
  max["uart"] = limits.uart;
  max["onewire"] = limits.onewire;
  max["i2c"] = limits.i2c;
}

// GET /api/board/pins: the pin table with "available" (free for a plugin digital input with the
// active modes) and the resource fields of each pin, the board functions with saved "mode" and "active_mode",
// the file state, the board revision and the bus lists; the pins and the functions one element at a time (Z-743).
esp_err_t handle_board_pins_get(httpd_req_t *req)
{
  const board_model::BoardConfig active = plugins::board_config_active();
  const board_model::BoardConfig saved = plugins::board_config_saved();
  const psram::Array<plugins::ResourceView> work = psram::make_array<plugins::ResourceView>(1);
  if (!work)
  {
    return send_error(req, 500, "brak pamięci");
  }
  plugins::ResourceView &view = *new (&work[0]) plugins::ResourceView();
  const bool view_ok = plugins::resource_view(view);
  const board_model::ResourceClaims *groups = view.claims.groups;
  const size_t n = view.claims.group_count;
  board_model::PinConflict conflicts[kConflictMax];
  const size_t conflict_count = board_model::find_pin_conflicts(groups, n, conflicts, kConflictMax);
  board_model::AllocResult warn;
  board_model::collect_warnings(board::kSpec, groups, n, warn);

  JsonReply r(req, 200);
  JsonDocument &doc = r.doc();
  doc["board"] = static_cast<const char *>(board::kSpec.id);
  doc["config"] = plugins::board_config_state_name(plugins::board_config_state());
  doc["rev"] = plugins::board_rev();
  if (!view_ok)
  {
    doc["busy"] = true;
  }
  r.put();
  r.open_array("pins");
  for (uint8_t i = 0; i < board::kSpec.pin_count; ++i)
  {
    const board_model::BoardPin &p = board::kSpec.pins[i];
    JsonObject entry = doc.to<JsonObject>();
    pin_resources(entry, p, view.claims, conflicts, conflict_count, warn);
    entry["gpio"] = p.gpio;
    entry["role"] = role_str(p.role);
    entry["caps"] = board_model::effective_pin_caps(board::kSpec, active, p.gpio);
    entry["strapping"] = p.strapping;
    entry["available"] =
        board_model::check_pin_alloc(p.gpio, board_model::ChannelMode::DigitalIn, board::kSpec.pins,
                                     board::kSpec.pin_count, board::kSpec.functions,
                                     board::kSpec.function_count, modes_of(active)) ==
        board_model::PinAllocError::Ok;
    if (p.connector != nullptr && p.connector[0] != '\0')
    {
      entry["connector"] = static_cast<const char *>(p.connector);
    }
    if (p.reason != nullptr && p.reason[0] != '\0')
    {
      entry["reason"] = static_cast<const char *>(p.reason);
    }
    r.put_element();
  }
  r.close();
  r.open_array("functions");
  for (uint8_t i = 0; i < board::kSpec.function_count; ++i)
  {
    const board_model::BoardFunction &fn = board::kSpec.functions[i];
    JsonObject entry = doc.to<JsonObject>();
    entry["id"] = static_cast<const char *>(fn.id);
    entry["title"] = static_cast<const char *>(fn.title);
    JsonArray modes = entry["modes"].to<JsonArray>();
    for (uint8_t m = 0; m < fn.mode_count; ++m)
    {
      modes.add(static_cast<const char *>(fn.modes[m]));
    }
    entry["mode"] = mode_name(saved, i);
    entry["active_mode"] = mode_name(active, i);
    if (fn.note != nullptr && fn.note[0] != '\0')
    {
      entry["note"] = static_cast<const char *>(fn.note);
    }
    r.put_element();
  }
  r.close();
  fill_buses(doc["buses"].to<JsonObject>(), view);
  r.put();
  return r.finish();
}

// Sends the 400 answer for a rejected body; Polish text for the web UI, `field` names the place.
esp_err_t send_board_config_error(httpd_req_t *req, const board_model::BoardConfigResult &r)
{
  char field[32] = "functions";
  if (r.function != board_model::kNoFunction && r.function < board::kSpec.function_count)
  {
    std::snprintf(field, sizeof field, "functions.%s", board::kSpec.functions[r.function].id);
  }
  switch (r.error)
  {
  case board_model::BoardConfigError::UnknownFunction:
    return send_error(req, 400, "nieznana funkcja płytki", field);
  case board_model::BoardConfigError::ModeNotText:
    return send_error(req, 400, "tryb musi być tekstem", field);
  case board_model::BoardConfigError::UnknownMode:
    return send_error(req, 400, "nieznany tryb funkcji płytki", field);
  default:
    return send_error(req, 400, "brak obiektu functions", "functions");
  }
}

// Refuses the board function modes `next` when they break a claim of an enabled plugin (Z-874 A4-03,
// board_model::function_change_conflict over the saved claims): 409 with the claim's text and field, or 503 while
// the plugin configuration is busy, 500 without memory; ESP_FAIL when nothing was sent (the change may go on).
esp_err_t refuse_claimed_function(httpd_req_t *req, const board_model::BoardConfig &next)
{
  const psram::Array<plugins::ResourceView> work = psram::make_array<plugins::ResourceView>(1);
  if (!work)
  {
    return send_error(req, 500, "brak pamięci");
  }
  plugins::ResourceView &v = *new (&work[0]) plugins::ResourceView();
  if (!plugins::resource_view(v))
  {
    return send_error(req, 503, "konfiguracja wtyczek jest zajęta – spróbuj ponownie");
  }
  const board_model::AllocResult r =
      board_model::function_change_conflict(board::kSpec, next, v.claims, plugins::build_limits());
  if (r.error == board_model::AllocError::Ok)
  {
    return ESP_FAIL;
  }
  char text[160] = {};
  char field[32] = {};
  board_model::function_change_text(r, v.claims, text, sizeof text);
  board_model::claim_field(v.claims, r, field, sizeof field);
  return send_error(req, 409, text, field[0] != '\0' ? field : nullptr);
}

// PUT /api/board/pins (auth): body {"functions":{"<id>":"<mode>"}}.  Validates through lib onto
// the saved modes; unchanged modes answer at once without a write.  Otherwise the cluplug task
// writes /plugins/board.json (the handler waits under the request watchdog) and only after a
// successful save the panel restarts (RestartReason::BoardFunction), because the modes decide
// which driver owns the pins.
esp_err_t handle_board_pins_put(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  JsonDocument doc(psram::json());
  if (!read_json(req, doc))
  {
    return ESP_OK;
  }
  const board_model::BoardConfig saved = plugins::board_config_saved();
  board_model::BoardConfig next = saved;
  const board_model::BoardConfigResult r = board_model::board_config_apply(
      doc.as<JsonVariantConst>(), board::kSpec.functions, board::kSpec.function_count, next);
  if (r.error != board_model::BoardConfigError::Ok)
  {
    return send_board_config_error(req, r);
  }
  if (board_model::board_config_equal(saved, next, board::kSpec.function_count))
  {
    JsonDocument resp(psram::json());
    resp["ok"] = true;
    resp["restart_required"] = false;
    return send_json(req, 200, resp);
  }
  // A mode that takes a pin an enabled plugin claims is refused (Z-874 A4-03): 409 naming the claim.
  if (const esp_err_t sent = refuse_claimed_function(req, next); sent != ESP_FAIL)
  {
    return sent;
  }

  char text[cfg::kBoardConfigTextMax] = {};
  const std::size_t n = board_model::board_config_write(next, board::kSpec.id, board::kSpec.functions,
                                                        board::kSpec.function_count, doc, text, sizeof text);
  if (n == 0)
  {
    LOGE(kTag, "board config text does not fit");
    return send_error(req, 500, "zapis pliku nieudany");
  }
  supervisor::WdtRequestGuard wdt("http_board");
  const plugins::FileWriteResult written = plugins::write_file(plugins::kBoardConfigPath, text, n, wdt);
  if (written != plugins::FileWriteResult::Ok)
  {
    LOGW(kTag, "board config not saved (%u)", static_cast<unsigned>(written));
    const int code = written == plugins::FileWriteResult::Busy || written == plugins::FileWriteResult::Timeout
                         ? 503
                         : 500;
    return send_error(req, code, file_write_error_text(written));
  }
  plugins::note_board_config_saved(next);
  LOGI(kTag, "board config saved -> restart");
  JsonDocument resp(psram::json());
  resp["ok"] = true;
  resp["restart_required"] = true;
  const esp_err_t sent = send_json(req, 200, resp);
  supervisor::restart_later(supervisor::RestartReason::BoardFunction, cfg::kRestartDelayAfterResponseMs);
  return sent;
}

// Work memory of one PUT /api/board/buses (about 5 KB: PSRAM, never the httpd stack).
struct BusesWork
{
  plugins::ResourceView view;
  board_model::BusesConfig next;
  board_model::ClaimSet claims;
};

// Answer of a failed write (as PUT /api/board/pins): 503 while busy or late, 500 otherwise.  Returns the sent
// result.
esp_err_t send_write_error(httpd_req_t *req, const char *path, plugins::FileWriteResult written)
{
  LOGW(kTag, "%s not saved (%u)", path, static_cast<unsigned>(written));
  const int code =
      written == plugins::FileWriteResult::Busy || written == plugins::FileWriteResult::Timeout ? 503 : 500;
  return send_error(req, code, file_write_error_text(written));
}

// Serialises `n` bytes of one bus file into `text` with `fn`; writes it.  Ok, or the failed result (TooLarge when
// the text does not fit).
template <typename Write> plugins::FileWriteResult write_one(const char *path, char *text, Write fn,
                                                              supervisor::WdtRequestGuard &wdt)
{
  const std::size_t n = fn(text, cfg::kCluPlugFileMaxBytes);
  if (n == 0)
  {
    LOGE(kTag, "%s: text does not fit", path);
    return plugins::FileWriteResult::TooLarge;
  }
  return plugins::write_file(path, text, n, wdt);
}

// Writes /plugins/onewire.json when the 1-Wire list changed and hands it to the cluio task (applied live).  Ok or
// the failed result.
plugins::FileWriteResult write_onewire(const plugins::ResourceView &view, const board_model::BusesConfig &next,
                                       char *text, supervisor::WdtRequestGuard &wdt)
{
  onewire_model::Config ow = view.onewire;
  onewire_model::config_from_buses(next, ow);
  if (onewire_model::config_equal(ow, view.onewire))
  {
    return plugins::FileWriteResult::Ok;
  }
  JsonDocument scratch(psram::json());
  const std::size_t n = onewire_model::write_config(ow, board::kSpec.id, scratch, text, cfg::kCluPlugFileMaxBytes);
  if (n == 0)
  {
    LOGE(kTag, "onewire config text does not fit");
    return plugins::FileWriteResult::TooLarge;
  }
  const plugins::FileWriteResult r = plugins::write_file(plugins::kOneWireConfigPath, text, n, wdt);
  if (r == plugins::FileWriteResult::Ok && !plugins::note_onewire_config_saved(ow))
  {
    LOGW(kTag, "onewire config saved, applies after a restart");
  }
  return r;
}

// Answers a broken resource rule: 409 when an ESP32 channel owns the pin (the existing owner keeps it), 400
// otherwise; `field` names the place ("onewire[0].gpio").
esp_err_t send_alloc_error(httpd_req_t *req, const BusesWork &w, const board_model::AllocResult &r)
{
  char text[160] = {};
  char field[32] = {};
  board_model::alloc_error_text(r, board::kSpec, w.claims.groups, w.claims.group_count, text, sizeof text);
  board_model::claim_field(w.claims, r, field, sizeof field);
  const int code = r.error == board_model::AllocError::Esp32Channel ? 409 : 400;
  return send_error(req, code, text, field[0] != '\0' ? field : nullptr);
}

// PUT /api/board/buses (auth): body {"rev"?, "onewire"?, "rs485"?, "i2c"?, "expanders"?}; every list present
// replaces the saved one.  Order: revision (409), lists (400), one check_resources() over the ESP32 channels and
// all buses (400 / 409), unchanged (200 without a write), files written by the cluplug task and applied live.
esp_err_t handle_board_buses_put(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  JsonDocument doc(psram::json());
  if (!read_json(req, doc))
  {
    return ESP_OK;
  }
  if (!board_model::board_rev_matches(doc.as<JsonVariantConst>(), plugins::board_rev()))
  {
    return send_error(req, 409, "Konfiguracja płytki zmieniła się – odśwież", "rev");
  }
  const psram::Array<BusesWork> work = psram::make_array<BusesWork>(1);
  const psram::Array<char> text = psram::make_array<char>(cfg::kCluPlugFileMaxBytes);
  if (!work || !text)
  {
    return send_error(req, 500, "brak pamięci");
  }
  BusesWork &w = *new (&work[0]) BusesWork();
  if (!plugins::resource_view(w.view))
  {
    return send_error(req, 503, "konfiguracja wtyczek jest zajęta – spróbuj ponownie");
  }
  w.next = w.view.buses;
  const board_model::BusResult parsed = board_model::parse_buses_body(doc.as<JsonVariantConst>(), w.next);
  if (parsed.error != board_model::BusError::Ok)
  {
    return send_error(req, 400, board_model::bus_error_text(parsed.error), parsed.field);
  }
  // GATE identity (Z-551): the first RS485 bus is the port of the GATE objects and stays enabled.
  if (grenton::gate_mode() && !board_model::rs485_first_enabled(w.next))
  {
    return send_error(req, 400, board_model::kGateRs485RequiredText, "rs485[0].enabled");
  }
  if (!board_model::claims_add_esp32(w.view.esp32, w.claims) || !board_model::claims_add_buses(w.next, w.claims))
  {
    return send_error(req, 400, "za dużo wpisów");
  }
  const board_model::AllocResult r = board_model::check_resources(
      board::kSpec, plugins::board_config_saved(), w.claims.groups, w.claims.group_count, plugins::build_limits());
  if (r.error != board_model::AllocError::Ok)
  {
    return send_alloc_error(req, w, r);
  }
  JsonDocument resp(psram::json());
  resp["ok"] = true;
  if (board_model::buses_equal(w.view.buses, w.next))
  {
    resp["changed"] = false;
    return send_json(req, 200, resp);
  }
  supervisor::WdtRequestGuard wdt("http_buses");
  plugins::FileWriteResult written = write_onewire(w.view, w.next, text.get(), wdt);
  if (written != plugins::FileWriteResult::Ok)
  {
    return send_write_error(req, plugins::kOneWireConfigPath, written);
  }
  char path[cfg::kCluPlugFilePathMax] = {};
  written = write_bus_files(w.view.buses, w.next, text.get(), path, sizeof path, wdt);
  if (written != plugins::FileWriteResult::Ok)
  {
    return send_write_error(req, path, written);
  }
  if (!plugins::note_buses_saved(w.next))
  {
    return send_error(req, 500, "konfiguracja zapisana, zadziała po ponownym uruchomieniu");
  }
  LOGI(kTag, "bus config saved");
  resp["changed"] = true;
  resp["rev"] = plugins::board_rev();
  return send_json(req, 200, resp);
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
  if (std::strcmp(id, mqtt_model::kPluginId) == 0)
  {
    return PluginId::Mqtt;
  }
  if (std::strcmp(id, onewire_model::kPluginId) == 0)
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
  mqtt_plugin_entry(plugins.add<JsonObject>());
  onewire_plugin_entry(plugins.add<JsonObject>());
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
  mqtt_type_entry(types.add<JsonObject>());
  onewire_type_entry(types.add<JsonObject>());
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
  if (id == PluginId::Mqtt)
  {
    return mqtt_config_get(req);
  }
  if (id == PluginId::OneWire)
  {
    return onewire_config_get(req);
  }
  if (id == PluginId::Modbus)
  {
    if constexpr (kModbus)
    {
      return modbus_config_get(req);
    }
  }
  if (id == PluginId::Expander)
  {
    if constexpr (board::kFeatures.i2c_expander)
    {
      return expander_config_get(req, s_expander_id);
    }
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
  case PluginId::Mqtt: return mqtt_config_put(req);
  case PluginId::OneWire: return onewire_config_put(req);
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
  char field[48] = {};
  for (uint8_t i = 0; i < next.count; ++i)
  {
    if (plugins::onewire_pin_taken(next.ch[i].gpio) && onewire_model::pin_conflict(next, next.ch[i].gpio))
    {
      std::snprintf(field, sizeof field, "channels.%s", static_cast<const char *>(next.ch[i].id));
    }
  }
  if (field[0] == '\0')
  {
    return false;
  }
  send_error(req, 409, "ten pin jest magistralą 1-Wire – wybierz inny pin 1-Wire albo wyłącz wtyczkę 1-Wire",
             field);
  return true;
}

// A board without the adc_value feature has no analog inputs: a channel in mode "ain" answers 400 with the channel as
// `field`.  True = answered.
bool refuse_analog(httpd_req_t *req, const plugins::Esp32Config &next)
{
  if constexpr (board::kFeatures.adc_value)
  {
    return false;
  }
  for (uint8_t i = 0; i < next.count; ++i)
  {
    if (plugins::esp32_mode(next.ch[i]) == plugins::Esp32Mode::Ain)
    {
      char field[48] = {};
      std::snprintf(field, sizeof field, "channels.%s", static_cast<const char *>(next.ch[i].id));
      send_error(req, 400, "wejścia analogowe są niedostępne na tej płytce", field);
      return true;
    }
  }
  return false;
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
    const int code = written == plugins::FileWriteResult::Busy || written == plugins::FileWriteResult::Timeout
                         ? 503
                         : 500;
    return send_error(req, code, file_write_error_text(written));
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
  fill_mqtt_state(doc["mqtt"].to<JsonObject>());
  r.put();
  if constexpr (kModbus)
  {
    fill_modbus_state(doc["modbus"].to<JsonObject>());
    r.put();
  }
  fill_onewire_state(r);
  fill_expanders(doc);
  r.put();
  fill_rs485(doc["rs485"].to<JsonArray>());
  r.put();
  return r.finish();
}

} // namespace

// Conflicts and warnings of the saved configurations; the bus use from the same claims.
board_model::BusUsageCount fill_board_resources(JsonObject out)
{
  out["rev"] = plugins::board_rev();
  JsonArray conflicts = out["conflicts"].to<JsonArray>();
  JsonArray warnings = out["warnings"].to<JsonArray>();
  const psram::Array<plugins::ResourceView> work = psram::make_array<plugins::ResourceView>(1);
  if (!work)
  {
    out["busy"] = true;
    return board_model::BusUsageCount{};
  }
  plugins::ResourceView &view = *new (&work[0]) plugins::ResourceView();
  if (!plugins::resource_view(view))
  {
    out["busy"] = true;
  }
  const board_model::ResourceClaims *groups = view.claims.groups;
  const size_t n = view.claims.group_count;
  board_model::PinConflict found[kConflictMax];
  const size_t count = board_model::find_pin_conflicts(groups, n, found, kConflictMax);
  for (size_t k = 0; k < count; ++k)
  {
    JsonObject o = conflicts.add<JsonObject>();
    o["gpio"] = found[k].gpio;
    conflict_owners(o["owners"].to<JsonArray>(), view.claims, found[k]);
  }
  board_model::AllocResult warn;
  board_model::collect_warnings(board::kSpec, groups, n, warn);
  for (uint8_t k = 0; k < warn.warning_count; ++k)
  {
    const board_model::WarningEntry &e = warn.warnings[k];
    char owner[40] = {};
    board_model::claim_owner_text(groups, n, e.plugin, e.claim, owner, sizeof owner);
    JsonObject o = warnings.add<JsonObject>();
    o["gpio"] = e.gpio;
    o["code"] = board_model::alloc_warning_code(e.code);
    o["owner"] = static_cast<const char *>(owner);
  }
  return board_model::count_bus_usage(board::kSpec, groups, n);
}

// RS485 files, then the I2C file, then the expander files: the first failure stops the writes (the files written
// before it stay; the saved lists are recorded by the caller only after every write succeeded).
plugins::FileWriteResult write_bus_files(const board_model::BusesConfig &saved, const board_model::BusesConfig &next,
                                         char *text, char *path, std::size_t path_cap,
                                         supervisor::WdtRequestGuard &wdt)
{
  plugins::FileWriteResult r = plugins::FileWriteResult::Ok;
  for (uint8_t i = 0; i < board_model::kMaxRs485Buses && r == plugins::FileWriteResult::Ok; ++i)
  {
    plugins::rs485_path(i, path, path_cap);
    if (board_model::rs485_entry_equal(saved, next, i))
    {
      continue;
    }
    r = i >= next.rs485_count ? plugins::remove_file(path, wdt)
                              : write_one(path, text, [&](char *out, std::size_t cap) {
                                  // Serialiser of entry i (called once by write_one).
                                  JsonDocument scratch(psram::json());
                                  return board_model::write_rs485_file(next.rs485[i], board::kSpec.id, scratch, out,
                                                                       cap);
                                }, wdt);
  }
  if (r == plugins::FileWriteResult::Ok && !board_model::i2c_list_equal(saved, next))
  {
    std::snprintf(path, path_cap, "%s", plugins::kI2cBusesPath);
    r = write_one(path, text, [&](char *out, std::size_t cap) {
      // Serialiser of the I2C list (called once by write_one).
      JsonDocument scratch(psram::json());
      return board_model::write_i2c_file(next, board::kSpec.id, scratch, out, cap);
    }, wdt);
  }
  for (uint8_t i = 0; i < board_model::kMaxExpanders && r == plugins::FileWriteResult::Ok; ++i)
  {
    plugins::expander_path(i, path, path_cap);
    if (board_model::expander_entry_equal(saved, next, i))
    {
      continue;
    }
    r = i >= next.expander_count ? plugins::remove_file(path, wdt)
                                 : write_one(path, text, [&](char *out, std::size_t cap) {
                                     // Serialiser of entry i (called once by write_one).
                                     JsonDocument scratch(psram::json());
                                     return board_model::write_expander_file(next.expanders[i], board::kSpec.id,
                                                                             scratch, out, cap);
                                   }, wdt);
  }
  return r;
}

// Answer text for a failed write_file() (Polish, web UI; declared in web/api_mqtt.h).
const char *file_write_error_text(plugins::FileWriteResult r)
{
  switch (r)
  {
  case plugins::FileWriteResult::Busy: return "poprzedni zapis pliku jeszcze trwa";
  case plugins::FileWriteResult::NotRunning: return "zadanie wtyczek nie działa";
  case plugins::FileWriteResult::NoFiles: return "pamięć plików niedostępna";
  case plugins::FileWriteResult::Timeout: return "zapis pliku nie zdążył";
  case plugins::FileWriteResult::TooLarge: return "plik za duży";
  case plugins::FileWriteResult::BadPath: return "niedozwolona ścieżka pliku";
  case plugins::FileWriteResult::NoMemory: return "brak pamięci na zapis pliku";
  default: return "zapis pliku nieudany";
  }
}

// Registers the routes of this file (before register_assets).
void register_plugins(httpd_handle_t server)
{
  static const httpd_uri_t i2c_get = { "/api/board/i2c", HTTP_GET, handle_board_i2c_get, nullptr };
  static const httpd_uri_t i2c_scan = { "/api/board/i2c/scan", HTTP_POST, handle_board_i2c_scan_post, nullptr };
  static const httpd_uri_t pins_get = { "/api/board/pins", HTTP_GET, handle_board_pins_get, nullptr };
  static const httpd_uri_t pins_put = { "/api/board/pins", HTTP_PUT, handle_board_pins_put, nullptr };
  static const httpd_uri_t buses_put = { "/api/board/buses", HTTP_PUT, handle_board_buses_put, nullptr };
  static const httpd_uri_t plugins_get = { "/api/plugins", HTTP_GET, handle_plugins_get, nullptr };
  static const httpd_uri_t plugins_state = { "/api/plugins/state", HTTP_GET, handle_plugins_state_get, nullptr };
  static const httpd_uri_t config_get = { "/api/plugins/config", HTTP_GET, handle_plugin_config_get, nullptr };
  static const httpd_uri_t config_put = { "/api/plugins/config", HTTP_PUT, handle_plugin_config_put, nullptr };
  register_route(server, i2c_get);
  register_route(server, i2c_scan);
  register_route(server, pins_get);
  register_route(server, pins_put);
  register_route(server, buses_put);
  register_route(server, plugins_get);
  register_route(server, plugins_state);
  register_route(server, config_get);
  register_route(server, config_put);
}

} // namespace web

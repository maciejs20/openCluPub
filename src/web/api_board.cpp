// Web API of the board resources (docs/clu-plugins.md 3.3, 4.3, 15; docs/api.md):
//   GET  /api/board/i2c       result of the board I2C scan with the owner of each address (?bus=<own bus id>: the
//                             scan of an own I2C bus, web/api_expanders.cpp),
//   POST /api/board/i2c/scan  asks for a new scan (the application loop runs it, an own bus scan the cluplug task;
//                             result via GET),
//   GET  /api/board/pins      pin table with the owner, conflicts and warning of each pin, board functions with
//                             saved and active mode, file state, revision and the bus lists,
//   PUT  /api/board/pins      new board function modes: validated here, written to
//                             /plugins/board.json by the cluplug task, restart after the save,
//   PUT  /api/board/buses     new plugin bus lists (1-Wire, RS485, own I2C, expanders): every claim of every plugin
//                             checked with check_resources(), files written by the cluplug task, applied live.
// Also the "board_resources" section of /api/status and the bus file writer shared with the restore
// (web/api_board.h).  register_plugins() (web/api_plugins.cpp) registers these routes through register_board().
// Handlers run in the httpd task; they never touch files or GPIO themselves.

#include "web/api_board.h"

#include "web/http_util.h"
#include "web/json_reply.h"
#include "web/routes.h"
#include "web/api_mqtt.h"
#include "web/api_onewire.h"
#include "web/api_rs485.h"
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

// I2C scan owner of the board bus: reserved board device, plugin or unknown (`ctx` unused).
void write_board_owner(unsigned addr, const void *, JsonObject entry)
{
  const board_model::I2cOwner own = board_model::i2c_address_owner(
      static_cast<uint8_t>(addr),
      board::kSpec.i2c_reserved,
      board::kSpec.i2c_reserved_count);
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
// openClu's time of the response, so the page can show the scan age without its own clock.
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
  write_i2c_scan(doc, I2cScanData{ snap.seq, snap.started_ms, snap.duration_ms, snap.complete, snap.found },
                 write_board_owner, nullptr);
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
// without one), the free UART units and the most buses of each kind (and expanders) this build accepts.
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
  max["expanders"] = board_model::kMaxExpanders;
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
// successful save openClu restarts (RestartReason::BoardFunction), because the modes decide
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
    return send_write_error(req, written);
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
// the failed result; Ok without writing in an image without the 1-Wire plugin (no file, no plugin to tell).
plugins::FileWriteResult write_onewire(const plugins::ResourceView &view, const board_model::BusesConfig &next,
                                       char *text, supervisor::WdtRequestGuard &wdt)
{
  if constexpr (!board::kFeatures.onewire)
  {
    return plugins::FileWriteResult::Ok;
  }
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
  // GATE MODBUS identity (Z-551): the first RS485 bus is the port of the GATE objects and stays enabled (no RS-485 in
  // a gatealarm image).
  if (grenton::kGateAvailable && grenton::gate_mode() && !board_model::rs485_first_enabled(w.next))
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
    return send_write_error(req, written, plugins::kOneWireConfigPath);
  }
  char path[cfg::kCluPlugFilePathMax] = {};
  written = write_bus_files(w.view.buses, w.next, text.get(), path, sizeof path, wdt);
  if (written != plugins::FileWriteResult::Ok)
  {
    return send_write_error(req, written, path);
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

// Registers the board routes in the order register_plugins() always used (before the plugin routes).
void register_board(httpd_handle_t server)
{
  static const httpd_uri_t i2c_get = { "/api/board/i2c", HTTP_GET, handle_board_i2c_get, nullptr };
  static const httpd_uri_t i2c_scan = { "/api/board/i2c/scan", HTTP_POST, handle_board_i2c_scan_post, nullptr };
  static const httpd_uri_t pins_get = { "/api/board/pins", HTTP_GET, handle_board_pins_get, nullptr };
  static const httpd_uri_t pins_put = { "/api/board/pins", HTTP_PUT, handle_board_pins_put, nullptr };
  static const httpd_uri_t buses_put = { "/api/board/buses", HTTP_PUT, handle_board_buses_put, nullptr };
  register_route(server, i2c_get);
  register_route(server, i2c_scan);
  register_route(server, pins_get);
  register_route(server, pins_put);
  register_route(server, buses_put);
}

} // namespace web

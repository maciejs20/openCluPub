// Routes of the Grenton module (docs/api.md): GET /api/clu/devices returns the TF-Bus modules,
// the type catalogue and the OM tree names of the ports (streamed a part at a time, Z-743); GET /api/clu/ports
// the current value of every port of every module; PUT
// /api/clu/devices replaces the list: the body streams into a filtered parse (a stale rev is refused as soon as
// it is read, Z-772), the grenton task checks and saves it and the handler waits for its result.  POST
// /api/clu/restart and /api/clu/forget only record the action for the grenton task.  httpd task only.

#include "web/http_util.h"
#include "web/json_reply.h"
#include "web/routes.h"

#include <Arduino.h>
#include <ArduinoJson.h>

#include <cstring>
#include <memory>
#include <new>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "grenton/grenton.h"
#include "status_hold.h"
#include "grenton_devices.h"
#include "port_reading.h"
#include "json_stream.h"

namespace web
{
namespace
{

constexpr const char *kTag = "api";

// API text of a catalogue port kind: "in", "out", "value" or "value_out".
const char *port_kind(grenton::devices::PortKind kind)
{
  switch (kind)
  {
  case grenton::devices::PortKind::Out: return "out";
  case grenton::devices::PortKind::Value: return "value";
  case grenton::devices::PortKind::ValueOut: return "value_out";
  case grenton::devices::PortKind::In: break;
  }
  return "in";
}

// Writes "types": every catalogue type with its ports (id, kind and, for a numeric port, the value
// channel: value kind, unit, min, max), whether it is a 1-Wire sensor or a 1-Wire hub and its SN limit, one element
// at a time.  Only the types this board offers (grenton::module_types()).
void write_types(JsonReply &r)
{
  r.open_array("types");
  const grenton::devices::TypeMask allowed = grenton::module_types();
  for (std::size_t i = 0; i < grenton::devices::type_count(); ++i)
  {
    grenton::devices::TypeView type{};
    if (!grenton::devices::type_allowed(allowed, i) || !grenton::devices::type_at(i, type) || type.name == nullptr)
    {
      continue;
    }
    JsonObject item = r.doc().to<JsonObject>();
    item["name"] = type.name;
    item["one_wire"] = type.one_wire;
    item["hub"] = type.hub;
    item["sn_max"] = type.one_wire ? grenton::devices::kSnMaxOneWire : grenton::devices::kSnMax;
    JsonArray ports = item["ports"].to<JsonArray>();
    for (std::uint8_t p = 0; p < type.port_count; ++p)
    {
      grenton::devices::PortView port{};
      if (!grenton::devices::port_at(type.name, p, port) || port.id == nullptr)
      {
        continue;
      }
      JsonObject row = ports.add<JsonObject>();
      row["id"] = port.id;
      row["kind"] = port_kind(port.kind);
      grenton::devices::ValueInfo value{};
      if (grenton::devices::value_info(type.name, p, value))
      {
        row["value"] = grenton::devices::value_kind_name(value.kind);
        row["unit"] = value.unit;
        row["min"] = value.min;
        row["max"] = value.max;
      }
    }
    r.put_element();
  }
  r.close();
}

// Adds to module `mod` "names": {"din0": "x100000003_DIN_01", ...} – the OM tree name of each port object the loaded
// om.lua names (F-45), looked up one port at a time (Z-743).  A port without a known name, or whose lookup found the
// lock busy, is left out; a module without any named port gets no "names".
void add_tree_names(JsonObject mod)
{
  const char *type = mod["type"] | "";
  const std::uint32_t sn = mod["sn"] | 0u;
  grenton::devices::TypeView view{};
  if (!grenton::devices::find_type(type, view))
  {
    return;
  }
  JsonObject out;
  char name[sizeof(grenton::ElementName::name)];
  for (std::uint8_t p = 0; p < view.port_count; ++p)
  {
    grenton::devices::PortView port{};
    grenton::devices::ObjectClass object_class{};
    std::uint8_t number = 0;
    if (!grenton::devices::port_at(type, p, port) || port.id == nullptr ||
        !grenton::devices::object_of_port(type, p, object_class, number))
    {
      continue;
    }
    if (grenton::find_element_name(sn, grenton::devices::lua_class_of(object_class), number, name, sizeof name,
                                   cfg::kGrentonLockWaitMs) != grenton::NameLookup::Found)
    {
      continue;
    }
    if (out.isNull())
    {
      out = mod["names"].to<JsonObject>();
    }
    out[port.id] = static_cast<const char *>(name); // copied: `name` is reused for the next port
  }
}

// Error reply of a devices read that failed before or while the list was sent (503 not ready or busy, 500 damaged,
// 503 replaced by a save while it was sent).
void abort_devices(JsonReply &r, grenton::DevicesRead read)
{
  if (read == grenton::DevicesRead::Invalid)
  {
    r.abort(500, "lista modułów jest uszkodzona");
    return;
  }
  r.abort(503, read == grenton::DevicesRead::Busy ? "lista modułów jeszcze niegotowa"
                                                  : "lista modułów zmieniona w trakcie odczytu");
}

// "modules": the stored modules one element at a time, each with its tree names; a read that fails or sees another
// publish than `generation` gives the reply up.
void write_modules(JsonReply &r, std::uint32_t generation)
{
  r.open_array("modules");
  for (std::size_t i = 0;; ++i)
  {
    std::uint32_t gen = 0;
    const grenton::DevicesRead read = grenton::devices_module(i, r.doc(), gen);
    if (read == grenton::DevicesRead::End && gen == generation)
    {
      break;
    }
    if (read != grenton::DevicesRead::Ok || gen != generation)
    {
      abort_devices(r, read == grenton::DevicesRead::Ok || read == grenton::DevicesRead::End
                           ? grenton::DevicesRead::End
                           : read);
      return;
    }
    if (r.doc().is<JsonObject>())
    {
      add_tree_names(r.doc().as<JsonObject>());
    }
    r.put_element();
  }
  r.close();
}

// GET /api/clu/devices: openClu's SN, the type catalogue, the stored module list with its rev and the tree names
// of the ports, streamed a part at a time (Z-743): the stored list is read one module at a time under the grenton
// lock, never copied whole.  The rev read first answers 503 (no list yet) or 500 (damaged) before anything is sent.
esp_err_t handle_devices_get(httpd_req_t *req)
{
  JsonDocument rev(psram::json());
  std::uint32_t generation = 0;
  const grenton::DevicesRead read = grenton::devices_value("rev", rev, generation);
  if (read == grenton::DevicesRead::Busy)
  {
    return send_error(req, 503, "lista modułów jeszcze niegotowa");
  }
  if (read != grenton::DevicesRead::Ok)
  {
    return send_error(req, 500, "lista modułów jest uszkodzona");
  }
  JsonReply r(req, 200);
  JsonObject out = r.doc().to<JsonObject>();
  out["schema"] = 1;
  // A status read that timed out is empty (read_ok false, Z-152): the last good serial number stays.
  // httpd task only, so the copy needs no lock.
  static status_hold::Held<std::uint32_t> s_clu_sn;
  const grenton::Snapshot gst = grenton::status();
  out["panel_sn"] = s_clu_sn.update(gst.read_ok, gst.sn);
  r.put();
  write_types(r);
  // Fixed module set of the board (no add or remove), whether its names and bindings are locked too, and whether
  // further modules may follow the fixed ones (open set: "fixed_count" first TF-Bus modules are the fixed ones).
  out = r.doc().to<JsonObject>();
  const board_model::ModuleSet &set = grenton::devices::module_set();
  out["fixed"] = set.count > 0;
  out["locked"] = set.count > 0 && set.locked;
  out["open"] = set.count > 0 && set.open;
  out["fixed_count"] = set.count;
  // Ports wired on the board (Z-794): their bindings never change, on every board an array (empty without them).
  // The listing code is linked only on a board with locked bindings (op. 2026-10-23).
  [[maybe_unused]] const JsonArray locked_bindings = out["locked_bindings"].to<JsonArray>();
  if constexpr (board_model::has_locked_binding(board::kModuleSet))
  {
    grenton::devices::locked_bindings_to_json(locked_bindings);
  }
  out["rev"] = rev.as<JsonVariantConst>();
  rev.clear();
  r.put();
  write_modules(r, generation);
  return r.finish();
}

// GET /api/clu/ports: the current value of every port of every module (the port-outputs snapshot), one module
// at a time under the grenton lock, streamed (about 1 KB for 11 modules, one plain reply).  A snapshot that is not
// there or a lock wait that ran out before the first module answers 503; later the reply is cut (JsonReply).
esp_err_t handle_ports_get(httpd_req_t *req)
{
  JsonReply r(req, 200);
  r.doc()["schema"] = 1;
  r.put();
  r.open_array("modules");
  // On the httpd stack: one module (about 280 B), filled under the lock and written after it is released.
  grenton::devices::ModuleReadings readings;
  for (std::uint8_t index = 0;; ++index)
  {
    const grenton::ReadingsCopy copied = grenton::copy_module_readings(index, readings);
    if (copied == grenton::ReadingsCopy::End)
    {
      break;
    }
    if (copied == grenton::ReadingsCopy::Unavailable)
    {
      r.abort(503, "stan portów chwilowo niedostępny");
      break;
    }
    grenton::devices::readings_to_json(readings, r.doc().to<JsonObject>());
    r.put_element();
  }
  return r.finish();
}

// PUT step: answers a queue result other than Queued (503 busy or absent).
esp_err_t send_queue_error(httpd_req_t *req, grenton::DevicesQueue queued)
{
  if (queued == grenton::DevicesQueue::Busy)
  {
    return send_error(req, 503, "poprzedni zapis modułów jeszcze trwa");
  }
  return send_error(req, 503, "emulacja CLU nie działa");
}

// Root members the PUT body is watched for while it streams in (Z-772), and their indexes.
const char *const kPutWatchKeys[] = {"schema", "rev", "modules"};
constexpr std::size_t kWatchSchema = 0;
constexpr std::size_t kWatchRev = 1;
constexpr std::size_t kWatchModules = 2;

// Stale-rev watch of one PUT (Z-772): the root scan of the body, the rev of the stored list and whether an early
// refusal is allowed (not in GATE mode, rev of the list known).  On the handler's stack (httpd task).
struct PutWatch
{
  json_stream::RootScan scan{kPutWatchKeys, sizeof kPutWatchKeys / sizeof kPutWatchKeys[0]};
  std::uint32_t list_rev = 0;
  bool armed = false;
};

// Body observer of the PUT: scans each piece and stops the body once `schema` and a stale `rev` are read (the grenton
// task would refuse it with the same 409 whatever follows).  httpd task.
bool watch_put_body(void *ctx, const char *data, std::size_t len)
{
  PutWatch &w = *static_cast<PutWatch *>(ctx);
  w.scan.feed(data, len);
  return w.armed && grenton::devices::stale_rev_early(w.scan.scalar(kWatchSchema), w.scan.scalar(kWatchRev),
                                                      w.list_rev);
}

// PUT step: arms the early refusal with the rev of the stored list, read from the published list (a number at the
// root of the document, no pool memory); not armed in GATE mode (the grenton task answers the GATE refusal first) or
// while the list is not readable – the grenton task then decides as before.
void arm_put_watch(PutWatch &w)
{
  if (grenton::gate_mode())
  {
    return;
  }
  JsonDocument rev(psram::json());
  std::uint32_t generation = 0;
  if (grenton::devices_value("rev", rev, generation) == grenton::DevicesRead::Ok && rev.is<std::uint32_t>())
  {
    w.list_rev = rev.as<std::uint32_t>();
    w.armed = true;
  }
}

// PUT step: the 409 of a stale rev refused while the body streamed in, with the message and field the grenton task
// gives (logged like its refusal).
esp_err_t send_early_rev_refusal(httpd_req_t *req)
{
  const char *message = grenton::devices::error_message(grenton::devices::Error::RevMismatch);
  LOGW(kTag, "devices rejected: %s, field rev (before the rest of the body)", message);
  return send_error(req, 409, message, "rev");
}

// PUT step: streams the body into `doc` through the module-list filter (Z-772: no copy of the body, no type
// catalogue or tree names of a GET reply sent back) while watching for a stale rev; answers every failure itself
// (413, 400, 409) and returns false then.
bool read_put_body(httpd_req_t *req, JsonDocument &doc)
{
  PutWatch watch;
  arm_put_watch(watch);
  StreamRead read = StreamRead::Ok;
  {
    // The filter lives only while the body is parsed; shrunk to its few members (the first pool is larger).
    JsonDocument filter(psram::json());
    grenton::devices::put_filter(filter);
    filter.shrinkToFit();
    read = read_json_stream(req, doc, filter, grenton::kDevicesJsonCap, watch_put_body, &watch);
  }
  if (read == StreamRead::Stopped)
  {
    send_early_rev_refusal(req);
    return false;
  }
  if (read != StreamRead::Ok)
  {
    send_stream_error(req, read);
    return false;
  }
  // A root "modules" of the wrong kind became null in the filter: put back a value apply_json refuses the same way.
  grenton::devices::restore_modules_kind(doc.as<JsonObject>(), watch.scan.first(kWatchModules));
  return true;
}

// PUT step: polls the grenton task for the result of request `id`, feeding the watchdog; false after
// cfg::kGrentonDevicesWaitMs without a result.  Every poll samples the internal free RAM for the route peak (Z-772:
// the grenton task builds and saves the list meanwhile, and that memory counts for this request).
bool wait_devices_reply(std::uint32_t id, supervisor::WdtRequestGuard &wdt, grenton::DevicesReply &reply)
{
  const std::uint32_t started = millis();
  while (!grenton::devices_result(id, reply))
  {
    if (static_cast<std::uint32_t>(millis() - started) > cfg::kGrentonDevicesWaitMs)
    {
      return false;
    }
    wdt.feed();
    note_reply_free();
    vTaskDelay(pdMS_TO_TICKS(cfg::kGrentonDevicesPollMs));
  }
  return true;
}

// PUT step: answers the grenton task's reply – 400/409 invalid, 500 save failed, 200 {"ok": true}.
esp_err_t send_devices_reply(httpd_req_t *req, const grenton::DevicesReply &reply)
{
  if (reply.status == grenton::DevicesStatus::Invalid)
  {
    // The reason is the Polish text the page shows (CLAUDE.md 4: user text in the log stays Polish); the
    // module list holds no secrets.
    LOGW(kTag, "devices rejected: %s%s%s", reply.message[0] != '\0' ? reply.message : "?",
         reply.field[0] != '\0' ? ", field " : "", reply.field);
    // A rev mismatch is 409 Conflict (docs/clu-plugins.md 4.4): the page offers to reload the list.
    const bool is_rev_mismatch = reply.field[0] != '\0' && std::strcmp(reply.field, "rev") == 0;
    const int code = is_rev_mismatch ? 409 : 400;
    return send_error(req, code, reply.message[0] != '\0' ? reply.message : "lista modułów odrzucona",
                      reply.field[0] != '\0' ? reply.field : nullptr);
  }
  if (reply.status != grenton::DevicesStatus::Ok)
  {
    LOGW(kTag, "devices save failed: %s", reply.message[0] != '\0' ? reply.message : "?");
    return send_error(req, 500, reply.message[0] != '\0' ? reply.message : "zapis listy modułów nieudany");
  }
  JsonDocument out(psram::json());
  out["ok"] = true;
  return send_json(req, 200, out);
}

// PUT /api/clu/devices: streams the body into a filtered document (read_put_body, Z-772), hands it to the grenton
// task and waits for the result at most cfg::kGrentonDevicesWaitMs (watchdog fed).  400 invalid, 409 rev mismatch,
// 413 too large, 503 busy or absent.
esp_err_t handle_devices_put(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  std::unique_ptr<JsonDocument> doc(new (std::nothrow) JsonDocument(psram::json()));
  if (!doc)
  {
    return send_error(req, 500, "brak pamięci");
  }
  if (!read_put_body(req, *doc))
  {
    return ESP_OK;
  }
  // The parsed list is the largest block of the request itself: one sample for the route peak.
  note_reply_free();
  supervisor::WdtRequestGuard wdt("http_devices");
  std::uint32_t id = 0;
  const grenton::DevicesQueue queued = grenton::queue_devices_doc(doc.get(), id);
  if (queued != grenton::DevicesQueue::Queued)
  {
    return send_queue_error(req, queued);
  }
  // The grenton task owns the document now and deletes it.
  static_cast<void>(doc.release());
  grenton::DevicesReply reply;
  if (!wait_devices_reply(id, wdt, reply))
  {
    return send_error(req, 503, "zapis modułów nie zdążył");
  }
  return send_devices_reply(req, reply);
}

// Shared body of the two operator actions: records `action` for the grenton task and answers 200
// {"ok": true} at once (the result shows in /api/status), 503 when the module does not run.
esp_err_t request_action(httpd_req_t *req, grenton::Request action)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  if (!grenton::request(action))
  {
    return send_error(req, 503, "emulacja CLU nie działa");
  }
  JsonDocument out(psram::json());
  out["ok"] = true;
  return send_json(req, 200, out);
}

// POST /api/clu/restart: loads user.lua and om.lua again.
esp_err_t handle_restart(httpd_req_t *req)
{
  return request_action(req, grenton::Request::Reload);
}

// POST /api/clu/forget: forgets the project (key, OM files, Storage boxes, OM address).
esp_err_t handle_forget(httpd_req_t *req)
{
  return request_action(req, grenton::Request::Forget);
}

// POST /api/clu/storage/release (Z-874 A3-03): body {} retries keeping the unreadable Storage file aside,
// {"overwrite": true} also lets the saves replace it when that fails; the grenton task applies it (request post).
// 409 while the saves are not blocked.
esp_err_t handle_storage_release(httpd_req_t *req)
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
  const JsonVariantConst ov = doc["overwrite"];
  if (!ov.isNull() && !ov.is<bool>())
  {
    return send_error(req, 400, "overwrite musi być true albo false", "overwrite");
  }
  const grenton::Snapshot st = grenton::status();
  if (!st.read_ok)
  {
    return send_error(req, 503, "emulacja CLU jest zajęta – spróbuj ponownie");
  }
  if (!st.storage_save_blocked)
  {
    return send_error(req, 409, "zapis Storage nie jest zablokowany");
  }
  const bool overwrite = ov | false;
  if (!grenton::request(overwrite ? grenton::Request::StorageOverwrite : grenton::Request::StorageRetry))
  {
    return send_error(req, 503, "emulacja CLU nie działa");
  }
  JsonDocument out(psram::json());
  out["ok"] = true;
  return send_json(req, 200, out);
}

} // namespace

// Registers the module-list routes, the port values, the two operator actions and the Storage release (called once
// from the httpd start).
void register_grenton(httpd_handle_t server)
{
  static const httpd_uri_t routes[] = {
      {"/api/clu/devices", HTTP_GET, handle_devices_get, nullptr},
      {"/api/clu/devices", HTTP_PUT, handle_devices_put, nullptr},
      {"/api/clu/ports", HTTP_GET, handle_ports_get, nullptr},
      {"/api/clu/restart", HTTP_POST, handle_restart, nullptr},
      {"/api/clu/forget", HTTP_POST, handle_forget, nullptr},
      {"/api/clu/storage/release", HTTP_POST, handle_storage_release, nullptr},
  };
  for (const httpd_uri_t &route : routes)
  {
    register_route(server, route);
  }
}

} // namespace web

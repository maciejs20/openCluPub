// TF-Bus module routes of the web API (docs/api.md "Moduł TF-Bus"), built only in the tfbus image
// (scripts/build/features.py "tfbus_slave"); the module itself is src/tfbus/.  Handlers run in the httpd task and read
// only the published status (tfbus::fill_status), never the state of the tfbus task.
//
// GET  /api/tfbus               full status: module, UART, link, counters, latency, guard, last frame, anomalies
// POST /api/tfbus/reset_guard   clears a latched transmit-guard trip (deviation A-119)                (logowanie)

#include "core/log.h"
#include "core/psram.h"
#include "tfbus/tfbus.h"
#include "web/http_util.h"
#include "web/routes.h"

namespace web
{

namespace
{

constexpr const char *kTag = "api";

// GET /api/tfbus (task httpd, no login: reading): the last published snapshot as JSON.
esp_err_t handle_get(httpd_req_t *req)
{
  JsonDocument doc(psram::json());
  tfbus::fill_status(doc.to<JsonObject>());
  return send_json(req, 200, doc);
}

// POST /api/tfbus/reset_guard (task httpd, login): posts the clear of a tripped guard to the tfbus task; 409 when the
// guard is not tripped („zabezpieczenie nadawania nie zadziałało”).
esp_err_t handle_reset_guard(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  if (!tfbus::reset_guard())
  {
    return send_error(req, 409, "zabezpieczenie nadawania nie zadziałało");
  }
  LOGI(kTag, "tfbus transmit guard reset requested");
  JsonDocument out(psram::json());
  out["ok"] = true;
  return send_json(req, 200, out);
}

} // namespace

// Registers the routes of this file (called once from the route registration, tfbus image only).
void register_tfbus(httpd_handle_t server)
{
  static const httpd_uri_t routes[] = {
      {"/api/tfbus", HTTP_GET, handle_get, nullptr},
      {"/api/tfbus/reset_guard", HTTP_POST, handle_reset_guard, nullptr},
  };
  for (const httpd_uri_t &r : routes)
  {
    register_route(server, r);
  }
}

} // namespace web

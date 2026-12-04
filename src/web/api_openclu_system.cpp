// openClu's own system routes of the web API (docs/api.md): power actions and the self-test.  Handlers run in the httpd
// task.
//
// POST   /api/power      {"action":"screen_off"|"wake"|"deep_sleep"}    (login)
// POST   /api/selftest   self-test of the hardware and the system       (login)
// POST   /api/hwtest     start of the full hardware test (Z-1016)       (login)
// GET    /api/hwtest     state and results of the full hardware test    (open)

#include <cstring>
#include <new>

#include "bsp/board.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "diag/hwtest.h"
#include "diag/selftest.h"
#include "power/power_manager.h"
#include "web/http_util.h"
#include "web/routes.h"

namespace web
{

namespace
{

constexpr const char *kTag = "api";

// POST /api/power (task httpd, login): reads {"action"}, passes it to the power manager and answers its
// result ("accepted", "already", "inhibited", "invalid"); an unknown action is 400, deep_sleep on a board
// without that feature 409.
esp_err_t handle_power(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  JsonDocument in(psram::json());
  if (!read_json(req, in))
  {
    return ESP_OK;
  }
  const char *action = in["action"] | "";
  power_manager::Action a;
  if (std::strcmp(action, "screen_off") == 0)
  {
    a = power_manager::Action::ScreenOff;
  }
  else if (std::strcmp(action, "wake") == 0)
  {
    a = power_manager::Action::Wake;
  }
  else if (std::strcmp(action, "deep_sleep") == 0)
  {
    // A board without the deep_sleep feature has no sleep code at all (rule G3): refused as a conflict.
    if constexpr (!board::kFeatures.deep_sleep)
    {
      return send_error(req, 409, "Głęboki sen jest niedostępny na tej płytce", "action");
    }
    a = power_manager::Action::DeepSleep;
  }
  else
  {
    return send_error(req, 400, "nieznana akcja (screen_off, wake, deep_sleep)", "action");
  }
  const power::RequestResult r = power_manager::request(a);
  LOGI(kTag, "power action '%s': %s", action, power::request_result_name(r));
  JsonDocument out(psram::json());
  out["result"] = power::request_result_name(r);
  return send_json(req, 200, out);
}

// POST /api/selftest (task httpd, login, watchdog guard): runs the self-test and answers the report.
esp_err_t handle_selftest(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  supervisor::WdtRequestGuard wdt("http_selftest");
  // The report (about 1.3 KB) goes to PSRAM: the httpd stack has only a few KB to spare.
  psram::Array<diag::Report> block = psram::make_array<diag::Report>(1);
  if (!block)
  {
    return send_error(req, 500, "brak pamięci");
  }
  diag::Report &report = *new (block.get()) diag::Report();
  diag::run(report);
  JsonDocument doc(psram::json());
  diag::to_json(report, doc.to<JsonObject>());
  return send_json(req, 200, doc);
}

// POST /api/hwtest (task httpd, login): starts the full hardware test, which runs in the app loop; 202 with its state,
// 409 while one runs, 500 without memory for its state.
esp_err_t handle_hwtest_start(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  bool no_memory = false;
  if (!hwtest::request(no_memory))
  {
    return no_memory ? send_error(req, 500, "brak pamięci") : send_error(req, 409, "Test sprzętu już trwa");
  }
  JsonDocument doc(psram::json());
  hwtest::to_json(doc.to<JsonObject>());
  return send_json(req, 202, doc);
}

// GET /api/hwtest (task httpd, open): state, progress and results of the full hardware test; 503 when its state is
// locked for longer than the wait.
esp_err_t handle_hwtest_state(httpd_req_t *req)
{
  JsonDocument doc(psram::json());
  if (!hwtest::to_json(doc.to<JsonObject>()))
  {
    return send_error(req, 503, "Stan testu chwilowo niedostępny");
  }
  return send_json(req, 200, doc);
}

} // namespace

// Registers POST /api/power on the server (called once from the route registration).
void register_power(httpd_handle_t server)
{
  static const httpd_uri_t route = {"/api/power", HTTP_POST, handle_power, nullptr};
  register_route(server, route);
}

// Registers POST /api/selftest and POST/GET /api/hwtest on the server (called once from the route registration).
void register_selftest(httpd_handle_t server)
{
  static const httpd_uri_t route = {"/api/selftest", HTTP_POST, handle_selftest, nullptr};
  register_route(server, route);
  static const httpd_uri_t start = {"/api/hwtest", HTTP_POST, handle_hwtest_start, nullptr};
  register_route(server, start);
  static const httpd_uri_t state = {"/api/hwtest", HTTP_GET, handle_hwtest_state, nullptr};
  register_route(server, state);
}

} // namespace web

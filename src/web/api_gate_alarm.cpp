// GATE ALARM routes of the web API (docs/api.md "Bramka alarmowa", docs/gate-alarm/alarm.md 3.6, D10, D11), built
// only in the gatealarm image (scripts/build/features.py "gate_alarm").  Handlers run in the httpd task; they read the
// view the grenton task published (grenton::gate_alarm_view) and post the change requests to it, never touching the
// mapper.
//
// GET  /api/gate-alarm          the table: connection, counters, zones, scenes, inputs, outputs, problems   (open, D10)
// POST /api/gate-alarm/forget   {"kind","nr"}: forgets a missing entry and frees its number                 (login)
// POST /api/gate-alarm/hub      {"mac"}: confirms the hub now seen (D11)                                     (login)

#include <esp_http_server.h>

#include <string>

#include "app/app_config.h"
#include "bewave_request.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "grenton/grenton.h"
#include "web/http_util.h"
#include "web/routes.h"

namespace web
{

namespace
{

constexpr const char *kTag = "api";

// Polish refusal of an answer the grenton task gave (or did not give) to a change request.
esp_err_t send_answer_error(httpd_req_t *req, grenton::GateAlarmAnswer a)
{
  switch (a)
  {
  case grenton::GateAlarmAnswer::NotFound:
    return send_error(req, 404, "nie ma wpisu o tym numerze", "nr");
  case grenton::GateAlarmAnswer::NotMissing:
    return send_error(req, 404, "wpis nie jest brakujący – zapomnieć można tylko brakujący", "nr");
  case grenton::GateAlarmAnswer::NotSeen:
    return send_error(req, 409, "to nie jest centrala widoczna teraz", "mac");
  case grenton::GateAlarmAnswer::Absent:
    return send_error(req, 503, "bramka alarmowa nie działa (brak pamięci przy starcie)");
  case grenton::GateAlarmAnswer::Timeout:
    return send_error(req, 503, "bramka nie odpowiedziała na czas – sprawdź wynik za chwilę");
  case grenton::GateAlarmAnswer::WriteFailed:
    return send_error(req, 500, "zapis tabeli nieudany");
  case grenton::GateAlarmAnswer::Busy:
  case grenton::GateAlarmAnswer::Ok:
    break;
  }
  return send_error(req, 503, "bramka zajęta – spróbuj ponownie");
}

// Sends {"ok":true}.
esp_err_t send_ok(httpd_req_t *req)
{
  JsonDocument out(psram::json());
  out["ok"] = true;
  return send_json(req, 200, out);
}

// GET /api/gate-alarm (httpd task, no login: reading, D10): a copy of the published view (as long as it is, M1) sent
// in chunks of the board chunk size; 503 while none is published yet (start), without memory or when the lock wait
// ran out.
esp_err_t handle_get(httpd_req_t *req)
{
  std::size_t len = 0;
  const psram::Array<char> text(grenton::gate_alarm_view_copy(len));
  if (!text)
  {
    return send_error(req, 503, "tabela bramki jeszcze niegotowa – spróbuj za chwilę");
  }
  supervisor::WdtRequestGuard wdt("http_gate_alarm");
  set_json_headers(req, 200);
  constexpr std::size_t kChunk = cfg::kHttpChunkBytes;
  for (std::size_t off = 0; off < len; off += kChunk)
  {
    const std::size_t n = len - off < kChunk ? len - off : kChunk;
    if (httpd_resp_send_chunk(req, text.get() + off, static_cast<ssize_t>(n)) != ESP_OK)
    {
      httpd_resp_send_chunk(req, nullptr, 0);
      return ESP_FAIL;
    }
    wdt.feed();
  }
  return httpd_resp_send_chunk(req, nullptr, 0);
}

// POST /api/gate-alarm/forget (httpd task, login): checks the body (bewave_map::check_forget), then has the grenton
// task forget the missing entry; 404 when there is none or it is present.
esp_err_t handle_forget(httpd_req_t *req)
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
  bewave_map::ForgetRequest r;
  switch (bewave_map::check_forget(doc.as<JsonVariantConst>(), r))
  {
  case bewave_map::RequestCheck::BadKind:
    return send_error(req, 400, "rodzaj musi być zone, scene albo device", "kind");
  case bewave_map::RequestCheck::BadNr:
    return send_error(req, 400, "numer poza zakresem (strefa 1–32, scena 201–256, urządzenie 1–65535)", "nr");
  default:
    break;
  }
  const grenton::GateAlarmKind kind = r.kind == bewave_map::ForgetKind::Zone    ? grenton::GateAlarmKind::Zone
                                      : r.kind == bewave_map::ForgetKind::Scene ? grenton::GateAlarmKind::Scene
                                                                                : grenton::GateAlarmKind::Device;
  // The grenton task answers within cfg::kGateAlarmRequestWaitMs (2 s): longer than 1 s, so under a guard (I3).
  supervisor::WdtRequestGuard wdt("http_gate_forget");
  const grenton::GateAlarmAnswer a = grenton::gate_alarm_forget(kind, r.nr);
  if (a != grenton::GateAlarmAnswer::Ok)
  {
    return send_answer_error(req, a);
  }
  LOGI(kTag, "gate alarm entry %u forgotten", static_cast<unsigned>(r.nr));
  return send_ok(req);
}

// POST /api/gate-alarm/hub (httpd task, login): checks the body (bewave_map::check_hub), then has the grenton task
// confirm the hub; 409 when the MAC is not the hub now seen.
esp_err_t handle_hub(httpd_req_t *req)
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
  std::string_view mac;
  if (bewave_map::check_hub(doc.as<JsonVariantConst>(), mac) != bewave_map::RequestCheck::Ok)
  {
    return send_error(req, 400, "podaj adres MAC centrali (1–31 znaków)", "mac");
  }
  const std::string copy(mac);
  supervisor::WdtRequestGuard wdt("http_gate_hub"); // up to cfg::kGateAlarmRequestWaitMs (I3)
  const grenton::GateAlarmAnswer a = grenton::gate_alarm_confirm_hub(copy.c_str());
  if (a != grenton::GateAlarmAnswer::Ok)
  {
    return send_answer_error(req, a);
  }
  LOGI(kTag, "gate alarm hub confirmed");
  return send_ok(req);
}

} // namespace

// Registers the routes of this file (called once from the route registration, gatealarm image only).
void register_gate_alarm(httpd_handle_t server)
{
  static const httpd_uri_t routes[] = {
      {"/api/gate-alarm", HTTP_GET, handle_get, nullptr},
      {"/api/gate-alarm/forget", HTTP_POST, handle_forget, nullptr},
      {"/api/gate-alarm/hub", HTTP_POST, handle_hub, nullptr},
  };
  for (const httpd_uri_t &r : routes)
  {
    register_route(server, r);
  }
}

} // namespace web

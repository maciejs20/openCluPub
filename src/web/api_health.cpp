// GET /health/live and GET /health/ready (docs/api.md), split out of api_status.cpp; the routes are registered by
// register_status() (api_status.cpp).  The /health/ready verdict (worst severity, first reason, per-check results)
// comes from the fault snapshot of diag/faults (one evaluation per second in the app loop, lib/diag/diag_faults,
// operator 2026-11-25 D1/D3); this handler copies it and adds the notifier warnings (check `notify`, degraded only).
// httpd task.

#include "web/api_health.h"

#include <cstdio>

#include "bsp/board.h"
#include "core/build_info.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "core/uptime.h"
#include "diag/faults.h"
#include "fault_notify.h"
#include "notify/notify_glue.h"
#include "health_eval.h"
#include "web/api_memory_figures.h"
#include "web/api_script.h"
#include "web/http_util.h"

namespace web
{

namespace
{

// Last verdict copied from the fault snapshot (httpd task only): answers while the snapshot lock is busy.
faults::HealthVerdict s_last;
bool s_have_last = false;

// The verdict to answer: the snapshot's, else the last one copied, else degraded with "stan nieznany" (no snapshot
// memory).  httpd task.
faults::HealthVerdict current_verdict()
{
  faults::HealthVerdict v;
  if (faults::health(v))
  {
    s_last = v;
    s_have_last = true;
    return v;
  }
  if (s_have_last)
  {
    return s_last;
  }
  v.worst = health_eval::Severity::Degraded;
  std::snprintf(v.reason, sizeof v.reason, "%s", "faults: stan usterek nieznany");
  return v;
}

} // namespace

// GET /health/live: always 200 {"status":"ok"} while the HTTP server answers; no login (the startupPortal probe
// cannot log in) and nothing else in the body.
esp_err_t handle_live(httpd_req_t *req)
{
  JsonDocument doc(psram::json());
  doc["status"] = "ok";
  return send_json(req, 200, doc);
}

// GET /health/ready: the verdict of the fault snapshot; 503 on a critical problem, otherwise ready or degraded.
esp_err_t handle_ready(httpd_req_t *req)
{
  JsonDocument doc(psram::json());
  faults::HealthVerdict v = current_verdict();
  // Notifier warnings (platform contract section 31): a health warning, at most degraded, never a fault.
  uint32_t notify_warnings = 0;
  if constexpr (board::kFeatures.notify)
  {
    notify_warnings = notify_glue::warning_count();
    faults::add_notify_warnings(v, notify_warnings);
  }
  // The checks in check order, only those of this image (the same keys as 1.20.1).
  JsonObject checks = doc["checks"].to<JsonObject>();
  for (uint8_t i = 0; i < static_cast<uint8_t>(faults::Check::Count); ++i)
  {
    const auto c = static_cast<faults::Check>(i);
    if (v.has(c))
    {
      checks[faults::check_key(c)] = v.passed(c);
    }
  }
  if constexpr (board::kFeatures.notify)
  {
    checks["notify"] = notify_warnings == 0;
    notify_glue::warnings_json(doc["notify_warnings"].to<JsonArray>());
  }
  doc["status"] = health_eval::status_text(v.worst);
  doc["reason"] = static_cast<const char *>(v.reason);
  doc["version"] = build_info::version();
  doc["build"] = build_info::git_rev();
  doc["uptime_s"] = uptime::seconds();
  // Memory figures and the task stacks (LITE stage 4c), the same keys as /api/status.
  fill_internal_memory(doc["memory"].to<JsonObject>());
  supervisor::fill_tasks(doc["tasks"].to<JsonArray>());
  // The project engine's state with its anomaly list (LITE stage 10), the same object as grenton.script; only with the
  // CLU emulation.
  if constexpr (board::kFeatures.clu)
  {
    fill_script(doc["script"].to<JsonObject>());
  }
  return send_json(req, health_eval::http_status(v.worst), doc);
}

} // namespace web

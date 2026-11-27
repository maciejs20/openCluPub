#pragma once

// Health routes of the web API (docs/api.md), internal to web/: GET /health/live and GET /health/ready, defined in
// api_health.cpp and registered by register_status() (api_status.cpp) with /api/status.  httpd task only.

#include <esp_http_server.h>

#include "grenton/grenton.h"

namespace web
{

// GET /health/live: always 200 {"status":"ok"}, no login, no data.
esp_err_t handle_live(httpd_req_t *req);

// GET /health/ready: the verdict of the fault snapshot (diag/faults); 503 on a critical problem, otherwise ready or
// degraded.
esp_err_t handle_ready(httpd_req_t *req);

// The Grenton snapshot for the status reply: a fresh read, or the last good copy when the read timed out
// on the status lock (Z-152).  Defined in api_status.cpp (owner of the held copy).  httpd task only.
const grenton::Snapshot &held_grenton_status();

} // namespace web

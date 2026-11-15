#pragma once

// Project engine report shared by GET /api/status ("grenton.script") and GET /health/ready ("script") (LITE stage 10,
// docs/api.md): the state of the static engine's project with its counts, the anomaly list of the last load and the
// req: counters; on a board with the Lua engine `engine` "lua" with the true loaded, emergency, ready, load_error and
// objects, the fields only the static engine counts stay empty or zero (the same keys on every board, G6).
// Internal to web/: api_script.cpp defines it.  Called from httpd handlers only.

#include <ArduinoJson.h>

namespace web
{

// Writes the report of grenton::copy_script_report() and the list of grenton::copy_script_anomalies() into `o`.
void fill_script(JsonObject o);

} // namespace web

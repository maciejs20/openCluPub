#pragma once

// Project engine report shared by GET /api/status ("grenton.script") and GET /health/ready ("script") (docs/api.md):
// the Lua engine's engine name, loaded, emergency, ready, load_error and objects.
// Internal to web/: api_script.cpp defines it.  Called from httpd handlers only.

#include <ArduinoJson.h>

namespace web
{

// Writes the report of grenton::copy_script_report() into `o`.
void fill_script(JsonObject o);

} // namespace web

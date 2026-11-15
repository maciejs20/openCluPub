#pragma once

// Screen part of the web API (docs/api.md).  Internal to web/: api_status.cpp fills the "display" section of
// /api/status with it.  Defined in api_screen.cpp, which is built only on a board with the display feature, so
// every call site sits inside `if constexpr (board::kFeatures.display)` (rule G3 of docs/architektura.md).
// Called from httpd handlers only.

#include <ArduinoJson.h>

namespace web
{

// The "display" object of GET /api/status on a board with a display: state, frame number, LCD bounce lines, pixel
// clock (driver running) and the frame statistics (ui task running).
void fill_display_status(JsonObject o);

} // namespace web

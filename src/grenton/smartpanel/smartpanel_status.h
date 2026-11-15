#pragma once

// SmartPanel part of GET /api/status: the skin background loader ("skin_bg", Z-201) and the SmartPanel counters of
// the "grenton" section.  Declaration only, so the always-built web module compiles on every board; the definition
// (smartpanel_status.cpp) is built only on a board with the SmartPanel feature.  The caller wraps the call in
// `if constexpr (board::kFeatures.smartpanel)` (rule G3 of docs/architektura.md); on a board without the feature the
// keys are absent and the page shows no SmartPanel entries.
//
// Threads: httpd task (the status handler).

#include <ArduinoJson.h>

namespace grenton
{
struct Snapshot;
}

namespace grenton::smartpanel_status
{

// Adds "skin_bg" to the root object `root` and the SmartPanel counters of the snapshot `g` to the "grenton" object
// `o`.  httpd task.
void fill(JsonObject root, JsonObject o, const Snapshot &g);

} // namespace grenton::smartpanel_status

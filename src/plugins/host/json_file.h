#pragma once

// JSON file reader shared by the plugin configuration loaders (board.json, esp32.json, mqtt.json, modbus.json,
// onewire.json, onewire calibration): the steps before parsing (mounted, present, open, deserialize, close) and their
// load states and logs.  Each loader keeps only its parse call and defaults.  Runs in the task that owns the file
// (cluplug or cluio); no module state.

#include <ArduinoJson.h>

#include "plugin_health.h"

namespace plugins
{

// Reads `path` into `doc` (give it a PSRAM allocator, psram::json()).  Returns Loaded when `doc` holds the parsed
// file, NoFiles when the file system is not mounted, Missing when the file is absent, ReadError when it cannot be
// opened or there is no memory to parse it, Invalid when it is not JSON.  Logs under `tag`; `consequence` ends the
// "not JSON" line ("no channels", "default modes").
BoardConfigState load_json_file(const char *path, JsonDocument &doc, const char *tag, const char *consequence);

} // namespace plugins

#pragma once

// Board resources part of the web API (docs/api.md, docs/clu-plugins.md 4.3).  Internal to web/: api_plugins.cpp
// defines it (next to GET /api/board/pins and PUT /api/board/buses), api_status.cpp fills its "board_resources"
// section and the bus use of "board.limits" with it.  Called from httpd handlers only.

#include <ArduinoJson.h>

#include "bus_config.h"
#include "core/supervisor.h"
#include "plugins/plugins.h"
#include "resource_alloc.h"

namespace web
{

// Fills "board_resources" of /api/status ({"rev","conflicts":[{"gpio","owners"}],"warnings":[{"gpio","code",
// "owner"}]}) from the saved configurations and returns the buses in use for "board.limits".  A busy configuration
// leaves the lists empty and adds "busy": true.
board_model::BusUsageCount fill_board_resources(JsonObject out);

// Writes the RS485 and expander files that differ between `saved` and `next` (removes the ones past the new list)
// and the I2C file when its list differs, through the cluplug task.  `text` holds cfg::kCluPlugFileMaxBytes.
// Returns Ok or the first failed result with its file in `path`.  Shared by PUT /api/board/buses and the restore.
plugins::FileWriteResult write_bus_files(const board_model::BusesConfig &saved, const board_model::BusesConfig &next,
                                         char *text, char *path, std::size_t path_cap,
                                         supervisor::WdtRequestGuard &wdt);

} // namespace web

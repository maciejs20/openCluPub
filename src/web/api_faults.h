#pragma once

// Fault parts of the web API (docs/api.md), internal to web/: the "faults" and "faults_more" members of
// GET /api/status (from the fault snapshot of diag/faults) and GET /api/faults/catalog (the fault catalogue of this
// image). Defined in api_faults.cpp; the route is registered by register_status() (api_status.cpp). httpd task only.

#include <esp_http_server.h>

#include "web/json_reply.h"

namespace web
{

// Writes "faults" ([{code, source, severity, since}], since = uptime seconds of the first sighting, catalogue
// severity) and "faults_more" ([{code, count}], instances the board limits left out) into the open root object of
// `r`; both are empty arrays before the first evaluation pass or without memory for the copy.
void fill_faults(JsonReply &r);

// GET /api/faults/catalog: {"catalog":[{code, text, severity, source, selectable}]} of this image's catalogue, in
// catalogue order. Open read.
esp_err_t handle_fault_catalog(httpd_req_t *req);

} // namespace web

#pragma once

// 1-Wire plugin part of the web API (docs/api.md, docs/clu-plugins.md 13).  Internal to web/: the generic
// plugin routes of api_plugins.cpp hand the "onewire" id over to these functions, api_status.cpp fills its
// "onewire" section and /health/ready with them; the thermometer correction routes are in api_onewire_cal.cpp.
// Called from httpd handlers only.

#include <ArduinoJson.h>
#include <esp_http_server.h>

#include "plugins/plugins.h"
#include "web/json_reply.h"

namespace web
{

// GET /api/plugins/config?id=onewire: saved switch and pin, the pins that may carry the bus, load state.
esp_err_t onewire_config_get(httpd_req_t *req);

// PUT /api/plugins/config?id=onewire (auth already checked): validates and saves the switch and the pin.
esp_err_t onewire_config_put(httpd_req_t *req);

// The 1-Wire entry of GET /api/plugins ("plugins" list) and of its type registry ("types").
void onewire_plugin_entry(JsonObject plugin);
void onewire_type_entry(JsonObject type);

// The "onewire" member of GET /api/plugins/state, written into the open object of `r`: buses, sensors with their
// values (one element at a time, Z-743) and binding issues.
void fill_onewire_state(JsonReply &r);

// The "onewire" object of GET /api/status: bus state, sensor counts, errors, last scan, the thermometer correction.
void fill_onewire_status(JsonObject out);
// One entry per bus of `st` (docs/api.md onewire.buses[]); shared by the state and status parts.  httpd task.
void write_onewire_buses(JsonArray list, const plugins::OneWireStatus &st);

// The "calibration" object of fill_onewire_status() (web/api_onewire_cal.cpp).
void fill_onewire_cal_status(JsonObject out);

// GET and PUT /api/plugins/onewire/calibration (web/api_onewire_cal.cpp); called by register_onewire().
void register_onewire_cal(httpd_handle_t server);

} // namespace web

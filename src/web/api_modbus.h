#pragma once

// Modbus channel plugin part of the web API (docs/api.md, docs/clu-plugins.md 16).  Internal to web/: the generic
// plugin routes of api_plugins.cpp hand the "modbus" id over to these functions, api_status.cpp fills its "modbus"
// section and the channel use of board.limits with them.  Called from httpd handlers only.  Built only with the rs485
// and modbus features (scripts/build/features.py): callers use these inside if constexpr (docs/architektura.md G3).

#include <ArduinoJson.h>
#include <esp_http_server.h>

namespace web
{

// GET /api/plugins/config?id=modbus: saved channels, limits, the RS485 buses, load state.
esp_err_t modbus_config_get(httpd_req_t *req);

// PUT /api/plugins/config?id=modbus (auth already checked): validates (also the buses) and saves the channels.
esp_err_t modbus_config_put(httpd_req_t *req);

// The Modbus entry of GET /api/plugins ("plugins" list) and of its type registry ("types").
void modbus_plugin_entry(JsonObject plugin);
void modbus_type_entry(JsonObject type);

// The "modbus" object of GET /api/plugins/state: channels with their values and errors, binding issues, no_data.
void fill_modbus_state(JsonObject out);

// The "modbus" object of GET /api/status: counts for the dashboard.
void fill_modbus_status(JsonObject out);

} // namespace web

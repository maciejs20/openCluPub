#pragma once

// MQTT plugin part of the web API (docs/api.md, docs/clu-plugins.md 12.8).  Internal to web/: the
// generic plugin routes of api_plugins.cpp hand the "mqtt" id over to these functions, api_status.cpp
// fills its "mqtt" section and /health/ready with them.  Called from httpd handlers only.

#include <ArduinoJson.h>
#include <esp_http_server.h>

#include "plugins/plugins.h"

namespace web
{

// GET /api/plugins/config?id=mqtt: saved channels, limits, load state, CA presence.
esp_err_t mqtt_config_get(httpd_req_t *req);

// PUT /api/plugins/config?id=mqtt (auth already checked): validates and saves the channels.
esp_err_t mqtt_config_put(httpd_req_t *req);

// The MQTT entry of GET /api/plugins ("plugins" list) and of its type registry ("types").
void mqtt_plugin_entry(JsonObject plugin);
void mqtt_type_entry(JsonObject type);

// The "mqtt" object of GET /api/plugins/state: channels with their values and binding issues.
void fill_mqtt_state(JsonObject out);

// The "mqtt" object of GET /api/status: connection, messages per second, errors, TLS warning.
void fill_mqtt_status(JsonObject out);

// Polish answer text of a failed write_file() (defined in api_plugins.cpp, shared by the plugin routes).
const char *file_write_error_text(plugins::FileWriteResult r);

} // namespace web

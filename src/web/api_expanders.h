#pragma once

// PCF857x expander and own I2C bus part of the web API (docs/api.md, docs/clu-plugins.md 14).  Internal to web/: the
// generic routes of api_plugins.cpp hand an expander id ("pcf1", a board device id) and the "?bus=" of the I2C scan
// routes over to these functions.  Built only with the i2c_expander feature: every call sits inside
// if constexpr (board::kFeatures.i2c_expander) (docs/architektura.md G3).  Called from httpd handlers only.

#include <ArduinoJson.h>
#include <esp_http_server.h>

namespace web
{

// True when `id` names an expander instance (a board device or a saved pcf<n>).
bool is_expander_id(const char *id);

// GET /api/plugins/config?id=<expander>: bus fields, chip, channels with mode and invert, built-in flag.
esp_err_t expander_config_get(httpd_req_t *req, const char *id);

// PUT /api/plugins/config?id=pcf<n> (auth already checked): body {"channels": {...}}; only the channels change (the
// bus fields belong to PUT /api/board/buses).  A board device answers 409.
esp_err_t expander_config_put(httpd_req_t *req, const char *id);

// The expander entries of GET /api/plugins ("plugins" list) and the type registry entry ("types").
void expander_plugin_entries(JsonArray plugins);
void expander_type_entry(JsonObject type);

// The "expanders" array of GET /api/plugins/state: every instance with its state and channels.
void fill_expander_state(JsonArray out);

// GET /api/board/i2c?bus=<own bus id> and POST /api/board/i2c/scan?bus=<own bus id> for own bus `index`.
esp_err_t own_i2c_get(httpd_req_t *req, int index);
esp_err_t own_i2c_scan_post(httpd_req_t *req, int index);

// Index of the own bus named by `bus_id`, or -1.
int own_bus_index(const char *bus_id);

} // namespace web

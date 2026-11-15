#pragma once

// RS485 / Modbus RTU transport part of the web API (docs/api.md, docs/clu-plugins.md 15).  Internal to web/:
// api_plugins.cpp fills the "rs485" array of GET /api/plugins/state, api_status.cpp the same array of /api/status
// (dashboard) and the "rs485" check of /health/ready.  Called from httpd handlers only.  Without the rs485 and
// modbus features the array stays empty and the check passes.

#include <ArduinoJson.h>

namespace web
{

// One entry per configured bus: {id, state, tx_frames, rx_frames, timeouts, crc_errors, frame_errors, exceptions,
// last_error, last_error_age_s, last_device, slave, slave_map_failed}.
void fill_rs485(JsonArray out);

// True when every enabled bus works (no driver_error, no pin_conflict).
bool rs485_ready();

} // namespace web

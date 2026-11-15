#pragma once

// Health of the plugins for the dashboard and /health/ready (docs/clu-plugins.md 5.3, 6): the load
// state of a plugin file and the decision which irregularities make the panel "degraded".
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <cstdint>

namespace plugins
{

// How a plugin or board file (/plugins/board.json, /plugins/esp32.json) was read at start.
enum class BoardConfigState : uint8_t
{
  Missing = 0, // no file: defaults (not an error)
  Loaded,      // file read and valid
  Invalid,     // not JSON, or content the board or the plugin does not accept: defaults
  OtherBoard,  // file made for another board (or without "board"): defaults
  ReadError,   // the file exists but could not be read: defaults
  NoFiles,     // LittleFS not mounted: defaults
};

// API text of a load state ("missing", "ok", "invalid", "other_board", "read_error", "no_files").
const char *board_config_state_name(BoardConfigState state);

// True when the file exists (or should be readable) but was not used: the defaults replace it.
bool config_state_failed(BoardConfigState state);

// What the health decision is made from (counters of the plugin host and the port bridge).
struct PluginHealthInput
{
  BoardConfigState esp32_config = BoardConfigState::Missing; // load state of /plugins/esp32.json
  uint16_t file_issues = 0;       // other files of /plugins/ that are not a working plugin
  uint16_t unavailable = 0;       // configured channels whose pin a board function takes
  uint16_t binding_issues = 0;    // port bindings to a missing, disabled or incompatible channel
  uint32_t input_overflow = 0;    // input events refused by the full port queue
  uint16_t adc_errors = 0;        // voltage channels without a calibrated reading (ADC calibration failed)
  uint16_t expander_faults = 0;   // expanders not answering or in conflict, own I2C buses that did not start
};

struct PluginHealth
{
  bool not_started = false;  // a plugin did not start: rejected ESP32 file or a plugin file not used
  bool degraded = false;     // /health/ready reports "degraded"
  uint16_t issue_count = 0;  // irregularities shown on the dashboard
};

// Dashboard level of the health: "err" when a plugin did not start, "warn" with any other irregularity, else "ok".
const char *plugin_health_level(const PluginHealth &h);

// Decides the health.  `degraded` = a plugin did not start.  Binding issues, unavailable channels, voltage channels
// without calibration, expander faults and a queue overflow are irregularities on the dashboard, not a degraded panel:
// what works keeps working.
PluginHealth plugin_health(const PluginHealthInput &in);

} // namespace plugins

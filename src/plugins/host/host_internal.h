#pragma once

// Internal interface between the parts of the plugin host (not API for the rest of the firmware;
// outside the module only plugins/plugins.h counts).  Everything here runs in the cluplug
// task unless the comment says otherwise.

#include "esp32_config.h"
#include "plugins/plugins.h"

namespace plugins::host
{

// Records start failure `f` (plugins::start_fault()).  Any task (atomic).
void note_start_fault(StartFault f);

// Reads /plugins/board.json and sets the active and saved board function modes and the load
// state.  Called once from the cluplug task, before the plugins take their pins.
void load_board_config();

// Starts accepting write_file() requests (each write takes its own data block for its duration).  Called once from
// the cluplug task at start.
void init_file_writer();

// Performs a write handed over by write_file(), if one waits.  Called from the cluplug loop.
void service_file_write();

// Writes `len` bytes of `data` to `path` at once (temp file and rename, like the handed-over writes).  true when
// written.  Called from the cluplug task only (start: the one-time esp32.json migration).
bool write_file_now(const char *path, const char *data, size_t len);

// Reads /plugins/esp32.json and lists the other files of /plugins/.  Returns the ESP32 configuration
// to start with (defaults when the file is missing or invalid).  Called once from the cluplug task,
// after load_board_config().
Esp32Config load_plugin_files();

// True when a configuration saved from the web page waits to be applied; `out` gets it.  Called
// from the cluplug loop.
bool take_pending_esp32(Esp32Config &out);

// Reads the RS485, I2C and expander files (defaults of the board for a missing kind) and creates the mutex.  Called
// once from the cluplug task at start, after onewire::load_config().
void load_bus_files();

// Changes the board revision (board_rev()).  Any task (atomic).
void bump_board_rev();

// Creates the cluio task (Lane::Slow plugins: MQTT, 1-Wire).  Called once from plugins::start().
void start_cluio();

// True once the cluio task initialised its plugins and ran their first step.  Any task (atomic).
bool cluio_started();

} // namespace plugins::host

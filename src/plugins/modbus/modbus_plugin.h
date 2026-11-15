#pragma once

// Modbus channel plugin (docs/clu-plugins.md 16): internal interface between the cluio task and the plugin parts.
// Not API for the rest of the firmware (outside the module only plugins/plugins.h).
//
//   modbus_plugin.cpp - the plugin step: configuration, bus list, bindings, results, inputs, requests, view
//   modbus_files.cpp  - /plugins/modbus.json: load, saved copy, hand-off from the web page
//
// Threads: init() and step() from the cluio task only; the files functions say who calls them.

#include <cstdint>

#include "plugins/plugins.h"

namespace plugins::modbus
{

// --- Plugin (cluio task) ---

// Reads the channel file (the saved copy for the web page) and creates the view lock.  The working state is
// allocated by step() only while the configuration has channels.  Called once at the start of the cluio task.
void init();

// One step of the plugin (see modbus_plugin.cpp).  Called from every cluio loop, after the RS485 step.
void step(uint32_t now_ms);

// --- Files (modbus_files.cpp) ---

// Reads /plugins/modbus.json into the saved copy (defaults when missing or invalid) and returns the load state.
// Called once from the cluio task at start.
BoardConfigState load_config();

// True when a configuration waits (take_pending_config would take it).  Any task.
bool config_pending();

// True and `out` filled when a configuration saved from the web page waits (also once after load_config(), so the
// first step takes the file).  cluio task.
bool take_pending_config(modbus_model::Config &out);

// Raises the hand-off flag again: a taken configuration could not be applied (no memory), the next loop retries.
// cluio task.
void retry_pending_config();

} // namespace plugins::modbus

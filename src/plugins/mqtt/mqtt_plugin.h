#pragma once

// MQTT plugin (docs/clu-plugins.md 12): internal interface between the cluio task and the plugin
// parts.  Not API for the rest of the firmware (outside the module only plugins/plugins.h).
//
//   mqtt_plugin.cpp  – the channel plugin step: channel file, events, bindings, inputs, outputs, view (full and LITE
//                      images)
//   mqtt_gate.cpp    – the alarm gateway step of the gatealarm image: session and slot store, no channels
//   mqtt_session.cpp – the broker session both build on: settings, client life cycle, status topic, counters
//   mqtt_files.cpp   – /plugins/mqtt.json and /plugins/mqtt-ca.pem: load, saved copy, hand-off
//   mqtt_client.cpp  – the esp-mqtt client
//
// Threads: init() and step() from the cluio task only; the files functions say who calls them.

#include <cstddef>
#include <cstdint>

#include "plugins/plugins.h"

namespace plugins::mqtt
{

// --- Plugin (cluio task) ---

// Registers the settings listener and reads the channel file (the saved copy for the web page).  The
// working state is allocated by step() only while MQTT is on and freed when it is switched off
// (operator 2026-10-13).  Called once at the start of the cluio task.
void init();

// One step of the plugin (see mqtt_plugin.cpp; mqtt_gate.cpp in the gatealarm image).  Called from every cluio loop.
void step(uint32_t now_ms);

// --- Files (mqtt_files.cpp) ---

// Reads /plugins/mqtt.json for its load state (defaults when missing or invalid) and returns it.  Called once from
// the cluio task at start.
BoardConfigState load_config();

// The saved-configuration copy exists only while MQTT is on (Z-187 b): open_saved_copy allocates it and reads the
// file (false without memory or with the mutex busy), close_saved_copy frees it.  cluio task (open_work, close_work).
bool open_saved_copy();
void close_saved_copy();

// True when a configuration saved from the web page waits (take_pending_config would take it).  Any task.
bool config_pending();

// True and `out` filled when a configuration saved from the web page waits.  cluio task.
bool take_pending_config(mqtt_model::Config &out);

// True once after note_mqtt_ca_saved().  cluio task.
bool take_ca_change();

// Reads /plugins/mqtt-ca.pem into `buf` (NUL-terminated).  Returns the length with the NUL, 0 when the
// file is missing, empty, unreadable or longer than `cap` - 1.  cluio task.
std::size_t read_ca(char *buf, std::size_t cap);

} // namespace plugins::mqtt

#pragma once

// Port mirror and kc868-compatible temperatures of the MQTT plugin (docs/clu-plugins.md 12.7): one part of the
// plugin step.  Internal to the plugins module (mqtt_plugin.cpp calls it).
//
// One prefix for everything (operator 2026-10-19): the mirror publishes the ports of the port snapshot copy (outputs
// and input states) on <prefix>/out/<port> and <prefix>/in/<port> without retain; the temperatures publish the 1-Wire
// sensors of the bus plugin on <prefix>/temp/<rom>, retained (a 1-Wire sensor is never a mirrored port).  Decisions
// (selection, port names, topics, payloads, triggers, period) are in lib/plugins/mqtt_model mirror.h.
//
// Memory (operator 2026-10-14): the last published value of every mirrored port (8 B each, PSRAM) exists only while
// a mirror switch is on; the cursor and settings state (PSRAM) only while the MQTT plugin runs.
//
// Threads: every function from the cluio task only (the plugin step), except status(), which returns atomics.

#include <cstddef>
#include <cstdint>

#include "grenton/grenton.h"
#include "mqtt_inspect.h"

namespace settings
{
struct Settings;
}

namespace plugins::mqtt_mirror
{

// True when an output channel publishes the port at `position` of module `sn` on `topic` (the mirror leaves the
// port to it).
using OwnedFn = bool (*)(uint32_t sn, uint8_t position, const char *topic);

// What one step handed to the client.
struct StepResult
{
  uint16_t sent = 0;   // messages accepted by the client
  uint16_t failed = 0; // messages the client refused (not connected, socket error)
};

// Counts for /api/status (std::atomic copies, any task).
struct Status
{
  uint16_t mirror_ports = 0;  // mirrored ports (0 while both switches are off)
  uint16_t temps_sensors = 0; // valid sensors of the last temperature round (0 while off)
  uint16_t temps_period_s = 0; // period of the rounds (0 while off)
  bool mirror_no_memory = false; // a switch is on, but the slots could not be allocated (nothing mirrored)
};

// Takes the mirror and temperature fields of `s` (on a settings change); the first call of a running plugin
// allocates the state (without memory nothing is mirrored and the status says so).
void configure(const settings::Settings &s);

// True when the input mirror is on (the plugin then copies the snapshot also when only an input moved).
bool wants_inputs();

// After a connection: every mirrored port once more and a temperature round at once.
void on_connected();

// After a Lua load: every mirrored port once more.
void on_lua_loaded();

// One step: publishes while the loop's `budget` (shared with the output channels) allows, every topic under the
// prefix in effect `prefix`.  Mirror only while `connected` and `lua_loaded`, from the snapshot copy `snap`
// (nullptr = none yet); temperatures while `connected`.
StepResult step(const grenton::PortOutputsSnapshot *snap, const char *prefix, bool connected, bool lua_loaded,
                uint32_t now_ms, OwnedFn owned, mqtt_model::SendBudget &budget);

// Frees the slots and the state (the plugin is switched off).
void release();

// Counts for /api/status.  Any task.
Status status();

} // namespace plugins::mqtt_mirror

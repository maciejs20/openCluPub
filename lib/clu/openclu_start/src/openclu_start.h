#pragma once

// Start sequence of Grenton, the plugins and MQTT in the application loop: the decisions of src/app/app.cpp.  Pure
// logic, callable from any task.  The namespace stays `net_uplink` (no symbol changes, Z-927).

#include <cstdint>

namespace net_uplink
{

// What the start sequence does with Grenton, plugins and MQTT in one pass of the application loop.
enum class StartStep : uint8_t
{
  Wait,  // the service decision is not taken yet
  Start, // normal start: start them now (once)
  Skip,  // service mode, or already started: nothing to do
};

// Start step from the latest net snapshot: `read` false when the snapshot could not be read (lock timeout), then
// the step waits.  `started`: they were started before.
StartStep start_step(bool read, bool service_decided, bool service_mode, bool started);

// Whether Grenton may start in a normal start that began at `since_ms` (wrap-safe against `now_ms`): at once when the
// plugins are left out of this boot (`plugins_on` false), otherwise when they finished their start (`plugins_ready`)
// or after `limit_ms` (a plugin start that hangs does not keep Grenton off).
bool grenton_may_start(bool plugins_on, bool plugins_ready, uint32_t since_ms, uint32_t now_ms, uint32_t limit_ms);

// Whether the network lets Grenton start in a normal start that began at `since_ms` (wrap-safe against `now_ms`,
// operator 2026-11-17): when the uplink (Wi-Fi or LAN) has an address (`uplink_up`), or after `limit_ms` without
// one (a board with no reachable network still runs its project).
bool grenton_net_ready(bool uplink_up, uint32_t since_ms, uint32_t now_ms, uint32_t limit_ms);

} // namespace net_uplink

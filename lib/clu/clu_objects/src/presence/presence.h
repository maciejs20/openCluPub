#pragma once

// Purpose: PresenceSensor (class 40) plugin of CLU 5.15.24 (lPresenceSensor_* N:124701-125095, Lua tables img
// 0x21f64 / 0x21f7c): methods Start, Stop, DetectPresence, UndetectPresence, SwitchLocked; features Timeout, State,
// PresenceDetected, TimeFromLastPresence, DetectionDelay, Locked, Mode; events OnStart, OnStop, OnSwitchOn,
// OnSwitchOff; the 1000 ms object timer of the construct; the pool of 64 (the 65th OBJECT:new(40) is nil, A-entry of
// 2026-10-14: the CLU factory most likely faults there, H-1).  No persistence.
// Grenton task only.  Invariants: memory per sensor taken at OBJECT:new and freed at the next script load.

#include <cstddef>

namespace clu_objects::presence
{

// PresenceSensorFactory pool of the CLU (PresenceSensorFactory_Create, N:124718).
inline constexpr std::size_t kPoolSize = 64;

// Registers class 40 with its tick and reset.
bool register_plugin();

} // namespace clu_objects::presence

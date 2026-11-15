#pragma once

// Purpose: PIDcontroller (class 14) plugin of CLU 5.15.24 (Lua tables img 0x21eb8 methods / 0x21ecc properties):
// methods 0 Source, 1 Start, 2 Stop, 3 Pause (not in the XML); features 0..11 of the XML and 12 DutyCycle; events
// OnChange, OnStart, OnStop, OnOutOn, OnOutOff and the internal vector 6; the 100 ms timer of Init; the pool of 64
// (the 65th OBJECT:new(14) is nil).  No persistence.  A Source fed from a nil value raises the Lua error of
// luaL_checknumber in the calling handler like the CLU (N-3, 2026-10-14).
// Grenton task only.  Invariants: memory per controller taken at OBJECT:new and freed at the next script load.

#include <cstddef>

namespace clu_objects::pid
{

// PID pool of the CLU (FUN_000a3de8, N:120466).
inline constexpr std::size_t kPoolSize = 64;

// Registers class 14 with its tick and reset.
bool register_plugin();

} // namespace clu_objects::pid

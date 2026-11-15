#pragma once

// Purpose: Statistics (class 47) and StatisticsPulse (class 48) plugins of CLU 5.15.24 (FUN_000a6b20 / FUN_000a6b3a,
// N:122412-122430: one method table img 0x22584 and one property table img 0x2258c for both classes, construct img
// 0xa66ee, one pool of 64 for both, FUN_000a66a0): method 0 TriggerPulse (OnPulseTriggered every call); features 0
// Value, 1 StatisticState, 2 Load, 3..9 the statistic types and the grid subtype, 10 the pulse Value; event
// OnValueChange when an accepted Value changes the stored one.  Without a StatisticState and a type the default
// context refuses every Value (N-7, 2026-10-14).  The cloud sending of the measurements is not emulated (A-6, A-21).
// No persistence (H-9).  Grenton task only.  Invariants: memory per object at OBJECT:new, freed at the next load.

#include <cstddef>

namespace clu_objects::statistics
{

// Statistics pool of the CLU, shared by classes 47 and 48 (FUN_000a66a0: `0x3f < i`).
inline constexpr std::size_t kPoolSize = 64;

// Registers classes 47 and 48 with the reset.
bool register_plugin();

} // namespace clu_objects::statistics

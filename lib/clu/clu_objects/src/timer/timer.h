#pragma once

// Purpose: Timer plugin (class 6), object_timer_v1.xml.  Ticks every 100 ms like the CLU (dump:281874).
// The CLU keeps at most 64 Timers (lTimerClass_Create pool, 5.15.24 N:114156, F-75): the 65th OBJECT:new(6) is nil.
// Call only from the grenton task while Lua is active.

namespace clu_objects::timer
{

// Registers the Timer class plugin, its tick and the pool reset.
bool register_plugin();

} // namespace clu_objects::timer

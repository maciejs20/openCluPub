#pragma once

// Purpose: the step of the CLU object timers, shared by both engines: the virtual objects and module plugins tick
// once per step (LUATIMER_DELAY, dump:281874).  Header only; any thread.

#include <cstdint>

namespace grenton::runtime
{

// One tick of the virtual objects of the CLU (dump:281874, LUATIMER_DELAY): 100 ms.
constexpr std::uint32_t kLuaTimerStepMs = 100;

} // namespace grenton::runtime

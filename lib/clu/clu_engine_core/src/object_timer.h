#pragma once

// Purpose: per-object Lua timer of the CLU virtual objects (lua_timer_every_ms of an object's Init / construct, R-4
// of the virtual-class spec): the first expiry one period after the object was made, then every period, counted in
// the kLuaTimerStepMs steps of the plugin tick.  The tick starts only after the init confirmation and catches up the
// time from the object creation (Z-195), so counting the steps from construct gives the CLU phase.
// StepCountdown: a one-shot CLU timer of a module object (the SwitchOn return of a DOUT, Z-51) counted down in the
// same steps; any time up to UINT32_MAX ms.
// Lua-free (clu_engine_core), so the static engine can use it too.
// Threads: the grenton task only (plugin construct and tick).  Invariants: a started ObjectTimer has
// 1 <= left <= period; a StepCountdown is armed while its time left is not 0.

#include <cstdint>

namespace grenton::runtime
{

// One lua_timer_every_ms of an object, in 100 ms steps.  A period below one step counts as one step.
class ObjectTimer
{
public:
  // Arms the timer with `period_ms`: the first expiry `period_ms` after this call, then every `period_ms`.
  void start(std::uint32_t period_ms);
  // One kLuaTimerStepMs step: true when the period ended in this step (the timer re-arms for the next period).
  // A timer that was never started never expires.
  bool step();
  // True after start().
  bool started() const { return period_ != 0; }

private:
  std::uint16_t period_ = 0;
  std::uint16_t left_ = 0;
};

// One-shot countdown in kLuaTimerStepMs steps; all zero = not armed, so a zeroed block holds disarmed countdowns.
class StepCountdown
{
public:
  // Arms the countdown with `ms` (0 disarms it).
  void arm(std::uint32_t ms) { left_ = ms; }
  // Disarms the countdown.
  void cancel() { left_ = 0; }
  // True while armed.
  bool armed() const { return left_ != 0; }
  // One kLuaTimerStepMs step: true when the time ran out in this step (the countdown is disarmed then); a time left
  // of at most one step runs out in the next step.  A disarmed countdown never runs out.
  bool step();

private:
  std::uint32_t left_ = 0;
};

} // namespace grenton::runtime

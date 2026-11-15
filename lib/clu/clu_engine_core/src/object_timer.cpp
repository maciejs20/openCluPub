// Purpose: the per-object timer of the virtual objects and the one-shot countdown of the module objects in 100 ms
// steps (see object_timer.h); part of clu_engine_core.

#include "object_timer.h"

#include "timer_step.h"

namespace grenton::runtime
{

// Period in steps (at least one, at most 65535 steps = 109 minutes, longer than any CLU object timer).
void ObjectTimer::start(std::uint32_t period_ms)
{
  std::uint32_t steps = period_ms / kLuaTimerStepMs;
  steps = steps == 0 ? 1 : (steps > 0xffffu ? 0xffffu : steps);
  period_ = static_cast<std::uint16_t>(steps);
  left_ = period_;
}

// Counts one step down; at zero the period starts again and the caller runs the timer callback.
bool ObjectTimer::step()
{
  if (period_ == 0)
  {
    return false;
  }
  left_ = static_cast<std::uint16_t>(left_ - 1);
  if (left_ != 0)
  {
    return false;
  }
  left_ = period_;
  return true;
}

// Subtracts one step while more than one step is left; otherwise the time ran out (the CLU timer of a DOUT return
// fires in the step that reaches 0).
bool StepCountdown::step()
{
  if (left_ == 0)
  {
    return false;
  }
  if (left_ > kLuaTimerStepMs)
  {
    left_ -= kLuaTimerStepMs;
    return false;
  }
  left_ = 0;
  return true;
}

} // namespace grenton::runtime

// Purpose: the core operations of the PresenceSensor (see presence_core.h), written from the behaviour of
// PresenseSensor_* of CLU 5.15.24 (N:150427-150855).

#include "presence/presence_core.h"

namespace clu_objects::presence
{

// PresenseSensor_Start: only the enabled flag.
Result start(Core &c)
{
  c.enabled = true;
  return Result::Started;
}

// PresenseSensor_Stop: disabled, presence, lock, delay and input cleared.
Result stop(Core &c)
{
  c.enabled = false;
  c.detected = false;
  c.locked = false;
  c.delay_flag = false;
  c.impulse_high = false;
  return Result::Stopped;
}

// PresenseSensor_Kick (N:150470): the kick time is stored even when the lock or the delay refuses the presence.
Result kick(Core &c, std::uint32_t now)
{
  if (!c.enabled)
  {
    return Result::None;
  }
  c.last_kick = now;
  c.time_from_last = 0;
  if (c.mode == kModeState)
  {
    c.impulse_high = true;
  }
  if (c.locked || c.delay_flag)
  {
    return Result::None;
  }
  const Result result = c.detected ? Result::None : Result::SwitchOn;
  c.detected = true;
  c.was_detected = true;
  return result;
}

// PresenseSensor_Undetect (N:150537): ends the held input of the state mode.
void undetect(Core &c, std::uint32_t now)
{
  if (!c.enabled || c.mode != kModeState)
  {
    return;
  }
  c.last_kick = now;
  c.time_from_last = 0;
  c.impulse_high = false;
}

// PresenseSensor_SetLocked (N:150565).
Result set_locked(Core &c, bool lock, std::uint32_t now)
{
  if (!c.enabled)
  {
    return Result::None;
  }
  if (!lock)
  {
    if (!c.detected || !c.locked)
    {
      return Result::None;
    }
    // Only an unlock arms the detection delay, never a timeout switch-off.
    if (c.delay != 0)
    {
      c.delay_flag = true;
      c.last_unlocked = now;
    }
    c.locked = false;
    c.detected = false;
    return Result::SwitchOff;
  }
  const Result result = c.detected ? Result::None : Result::SwitchOn;
  c.detected = true;
  c.locked = true;
  c.last_kick = now;
  c.time_from_last = 0;
  c.was_detected = true;
  return result;
}

// SwitchLocked: the opposite of the current lock.
Result switch_locked(Core &c, std::uint32_t now)
{
  return set_locked(c, !c.locked, now);
}

// PresenseSensor_Update (N:150617): uint32 differences, strict comparison of the timeout like the CLU.
Result update(Core &c, std::uint32_t now)
{
  if (!c.enabled)
  {
    return Result::None;
  }
  if (c.impulse_high)
  {
    c.last_kick = now;
  }
  c.time_from_last = now - c.last_kick;
  if (c.locked)
  {
    return Result::None;
  }
  Result result = Result::None;
  if (c.detected && !c.impulse_high && c.last_kick + c.timeout < now)
  {
    result = Result::SwitchOff;
    c.detected = false;
  }
  if (!c.detected && now - c.last_unlocked >= c.delay)
  {
    c.delay_flag = false;
  }
  return result;
}

} // namespace clu_objects::presence

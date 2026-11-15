#pragma once

// Purpose: decisions of the PresenceSensor (class 40) of CLU 5.15.24 without Lua (PresenseSensor_* N:150427-150855,
// identical to the 5.13.02 source dump:372050-372889): the per-object state with the CLU defaults and the core
// operations Start, Stop, Kick (DetectPresence), Undetect, SetLocked, SwitchLocked and the 1 s Update, each giving the
// CLU result code.  Time is the CLU RTC in seconds and every difference is uint32 arithmetic like the CLU.
// Pure functions; the plugin (presence.cpp) calls them from the grenton task.

#include <cstdint>

namespace clu_objects::presence
{

// Result codes of the core operations (PRESENCE_SENSOR_RESULT_*).
enum class Result : std::uint8_t
{
  Started = 0,
  Stopped = 1,
  SwitchOn = 2,
  SwitchOff = 3,
  None = 4,
};

// Modes of feature 6 Mode: 0 impulse (a kick holds the presence for Timeout), 1 state (the input holds it).
inline constexpr std::uint8_t kModeImpulse = 0;
inline constexpr std::uint8_t kModeState = 1;

// One sensor with the defaults of PresenseSensor_Construct (N:150427): Timeout 10 s, DetectionDelay 2 s, disabled.
struct Core
{
  std::uint32_t timeout = 10;
  std::uint32_t time_from_last = 0;
  std::uint32_t last_kick = 0;
  std::uint32_t last_unlocked = 0;
  std::uint32_t delay = 2;
  bool detected = false;
  bool locked = false;
  bool was_detected = false;
  bool enabled = false;
  bool delay_flag = false;
  bool impulse_high = false;
  std::uint8_t mode = kModeImpulse;
};

// Start: enabled, nothing else reset.  Always Started.
Result start(Core &c);
// Stop: disabled and the presence, lock, delay and input flags cleared (timestamps, timeout, delay, mode and
// was_detected kept).  Always Stopped.
Result stop(Core &c);
// Kick (DetectPresence) at RTC `now`: None while disabled, locked or in the detection delay; SwitchOn when the
// presence starts, None when it was already detected.  In state mode the input is marked high.
Result kick(Core &c, std::uint32_t now);
// UndetectPresence: only enabled and in state mode – the last kick is now and the input is low.  No result.
void undetect(Core &c, std::uint32_t now);
// SetLocked(lock) at `now`: unlocking a detected, locked sensor gives SwitchOff (and arms the detection delay when
// it is not 0); locking gives SwitchOn when nothing was detected.  None while disabled and in the other cases.
Result set_locked(Core &c, bool lock, std::uint32_t now);
// SwitchLocked: SetLocked of the opposite lock.
Result switch_locked(Core &c, std::uint32_t now);
// Update of the 1 s timer at `now`: SwitchOff when the presence of an impulse ends (last kick + timeout < now);
// clears the detection delay once `delay` seconds passed since the unlock.  None while disabled or locked.
Result update(Core &c, std::uint32_t now);

} // namespace clu_objects::presence

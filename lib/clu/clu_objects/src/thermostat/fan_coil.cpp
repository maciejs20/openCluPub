// Purpose: FanCoil state machine of the Thermostat (modes OFF, AUTO, ON), transcribed from the CLU 5.15.24 code
// (N:148480-149470: FanCoilOn_*, FanCoilAuto_* and the dispatch functions).  Pure logic, see fan_coil.h.

#include "thermostat/fan_coil.h"

namespace clu_objects::thermostat
{
namespace
{

// FanCoil modes (+0x1c).
constexpr std::uint8_t kModeOff = 0;
constexpr std::uint8_t kModeAuto = 1;
constexpr std::uint8_t kModeOnFirst = 2;
constexpr std::uint8_t kModeOnLast = 4;

// True for the ON modes 2..4 (`mode - 2 < 3`).
bool is_on_mode(std::uint8_t mode)
{
  return mode >= kModeOnFirst && mode <= kModeOnLast;
}

// Saturating count-down of timer `t` by `ms`; true when it reached 0 (`ms < t ? t -= ms : t = 0`).
bool count_down(std::uint32_t &t, std::uint32_t ms)
{
  if (ms < t)
  {
    t -= ms;
    return false;
  }
  t = 0;
  return true;
}

// --- Mode ON (FanCoilOn_*) ---

// FanCoilOn_SetState: 0 arms T4 (lead, next 1), 2 arms T8 (protect off, next 3), 4 arms T12 (protect on,
// next 5); then the state is taken.
void on_set_state(FanCoil &c, std::uint8_t s)
{
  if (s == 0)
  {
    c.t4 = c.lead;
    c.next = 1;
  }
  else if (s == 2)
  {
    c.t8 = c.protect_off;
    c.next = 3;
  }
  else if (s == 4)
  {
    c.t12 = c.protect_on;
    c.next = 5;
  }
  c.state = s;
}

// FanCoilOn_SetControlOn.
void on_control_on(FanCoil &c)
{
  switch (c.state)
  {
  case 0:
    c.next = 2;
    break;
  case 2:
    c.next = 3;
    break;
  case 4:
    c.next = 2;
    break;
  case 1:
  case 5:
    on_set_state(c, 2);
    break;
  default:
    break;
  }
}

// FanCoilOn_SetControlOff.
void on_control_off(FanCoil &c)
{
  switch (c.state)
  {
  case 0:
    c.next = 4;
    if (c.t4 == 0)
    {
      on_set_state(c, 5);
    }
    break;
  case 2:
    c.next = 4;
    break;
  case 3:
    on_set_state(c, 4);
    break;
  case 4:
    c.next = 5;
    break;
  default:
    break;
  }
}

// FanCoilOn_SetOnOff (called before `value` changes).
void on_set_on_off(FanCoil &c, bool on)
{
  switch (c.state)
  {
  case 0:
  case 4:
    c.t4 = c.lead;
    break;
  case 2:
  case 3:
    if (!on)
    {
      c.t4 = c.lead;
      on_control_off(c);
    }
    break;
  case 1:
  case 5:
    if (on)
    {
      on_set_state(c, 0);
    }
    break;
  default:
    break;
  }
}

// FanCoilOn_Kick body after the first-kick step.
void on_kick(FanCoil &c, std::uint32_t ms)
{
  switch (c.state)
  {
  case 2:
    if (count_down(c.t8, ms))
    {
      on_set_state(c, c.next);
    }
    break;
  case 3:
    count_down(c.t4, ms);
    break;
  case 4:
    count_down(c.t4, ms);
    if (count_down(c.t12, ms))
    {
      on_set_state(c, c.next);
    }
    break;
  case 5:
    count_down(c.t8, ms);
    count_down(c.t4, ms);
    break;
  case 0:
  case 1:
    count_down(c.t12, ms);
    count_down(c.t4, ms);
    if (c.t4 == 0 && c.t12 == 0)
    {
      on_set_state(c, c.next);
    }
    break;
  default:
    break;
  }
}

// --- Mode AUTO (FanCoilAuto_*) ---

// FanCoilAuto set-state (FUN_000c6b5e): 1 arms T4 (next 3), 3 arms T12 (protect off, next 4), 5 arms T8
// (protect on) and T4 (next 6), 6 becomes 0 when T4 is 0 (else next 0) and arms T12; 0, 2, 4 plain.
void auto_set_state(FanCoil &c, std::uint8_t s)
{
  switch (s)
  {
  case 1:
    c.t4 = c.lead;
    c.next = 3;
    break;
  case 3:
    c.t12 = c.protect_off;
    c.next = 4;
    break;
  case 5:
    c.t8 = c.protect_on;
    c.t4 = c.lead;
    c.next = 6;
    break;
  case 6:
    if (c.t4 == 0)
    {
      s = 0;
    }
    else
    {
      c.next = 0;
    }
    c.t12 = c.protect_off;
    break;
  default:
    break;
  }
  c.state = s;
}

// FanCoilAuto_SetControlOn.
void auto_control_on(FanCoil &c)
{
  switch (c.state)
  {
  case 0:
    auto_set_state(c, 1);
    c.next = 3;
    break;
  case 1:
    c.next = 3;
    break;
  case 2:
  case 6:
    auto_set_state(c, 3);
    break;
  case 3:
    c.next = 4;
    break;
  case 5:
    auto_set_state(c, 1);
    break;
  default:
    break;
  }
}

// FanCoilAuto set-control-off (FUN_000c6c04).
void auto_control_off(FanCoil &c)
{
  switch (c.state)
  {
  case 0:
  case 2:
  case 6:
    if (c.t4 == 0)
    {
      auto_set_state(c, 0);
    }
    break;
  case 1:
    c.next = 0;
    if (c.t4 == 0)
    {
      auto_set_state(c, 0);
    }
    break;
  case 3:
  case 4:
    auto_set_state(c, 5);
    break;
  case 5:
    c.next = 6;
    break;
  default:
    break;
  }
}

// FanCoilAuto kick body (FUN_000c6c66) after the first-kick step.
void auto_kick(FanCoil &c, std::uint32_t ms)
{
  switch (c.state)
  {
  case 0:
    count_down(c.t8, ms);
    count_down(c.t12, ms);
    break;
  case 1:
    count_down(c.t8, ms);
    count_down(c.t12, ms);
    count_down(c.t4, ms);
    if (c.t4 == 0)
    {
      auto_set_state(c, c.next);
    }
    break;
  case 3:
    if (count_down(c.t8, ms))
    {
      auto_set_state(c, c.next);
      c.t12 = c.protect_off;
    }
    break;
  case 4:
    count_down(c.t12, ms);
    break;
  case 5:
    if (count_down(c.t12, ms))
    {
      auto_set_state(c, c.next);
    }
    break;
  case 6:
    count_down(c.t8, ms);
    if (count_down(c.t4, ms))
    {
      auto_set_state(c, c.next);
    }
    break;
  default:
    break;
  }
}

// Clears state, next and the three timers (FanMode set to AUTO or ON).
void reset_timers(FanCoil &c)
{
  c.state = 0;
  c.next = 0;
  c.t4 = 0;
  c.t8 = 0;
  c.t12 = 0;
}

} // namespace

// FanMode set (FUN_000c6eb4): mode 0 only clears the state; AUTO and ON reset and enter their start state.
void fan_coil_set_mode(FanCoil &coil, std::uint8_t mode)
{
  if (mode == kModeOff)
  {
    coil.state = 0;
  }
  else if (mode == kModeAuto)
  {
    const bool was_off = coil.mode == kModeOff;
    reset_timers(coil);
    auto_set_state(coil, was_off ? 0 : 1);
  }
  else if (is_on_mode(mode))
  {
    reset_timers(coil);
    on_set_state(coil, 0);
  }
  else
  {
    return;
  }
  coil.mode = mode;
}

// Control-on dispatch (FUN_000c6e14): only while the thermostat is on.
void fan_coil_control_on(FanCoil &coil)
{
  if (!coil.value)
  {
    return;
  }
  if (coil.mode == kModeOff)
  {
    coil.state = 1;
  }
  else if (coil.mode == kModeAuto)
  {
    auto_control_on(coil);
  }
  else if (is_on_mode(coil.mode))
  {
    on_control_on(coil);
  }
}

// Control-off dispatch (FUN_000c6e64): only while the thermostat is on.
void fan_coil_control_off(FanCoil &coil)
{
  if (!coil.value)
  {
    return;
  }
  if (coil.mode == kModeOff)
  {
    coil.state = 0;
  }
  else if (coil.mode == kModeAuto)
  {
    auto_control_off(coil);
  }
  else if (is_on_mode(coil.mode))
  {
    on_control_off(coil);
  }
}

// May-be-on (FUN_000c70a0): OFF any state but 0, AUTO 4..5, ON 2..3.
bool fan_coil_may_be_on(const FanCoil &coil)
{
  if (coil.mode == kModeOff)
  {
    return coil.state != 0;
  }
  if (coil.mode == kModeAuto)
  {
    return coil.state == 4 || coil.state == 5;
  }
  if (is_on_mode(coil.mode))
  {
    return coil.state == 2 || coil.state == 3;
  }
  return false;
}

// May-be-off (FUN_000c70e8): OFF and AUTO states 0 and 6, ON states 0, 1, 4, 5.
bool fan_coil_may_be_off(const FanCoil &coil)
{
  if (coil.mode == kModeOff || coil.mode == kModeAuto)
  {
    return coil.state == 0 || coil.state == 6;
  }
  if (is_on_mode(coil.mode))
  {
    return coil.state <= 1 || coil.state == 4 || coil.state == 5;
  }
  return false;
}

// Fan wanted (FUN_000c7130): OFF never, AUTO states 1..5 or 6 with T4 running, ON while on or a timer runs.
bool fan_coil_fan_wanted(const FanCoil &coil)
{
  if (coil.mode == kModeAuto)
  {
    return (coil.state >= 1 && coil.state <= 5) || (coil.state == 6 && coil.t4 != 0);
  }
  if (is_on_mode(coil.mode))
  {
    return coil.value || coil.t4 != 0 || coil.t8 != 0;
  }
  return false;
}

// Thermostat on/off (FUN_000c6f60): only a change acts; the mode handler sees the old `value`.
void fan_coil_set_on_off(FanCoil &coil, bool on)
{
  if (coil.value == on)
  {
    return;
  }
  if (coil.mode == kModeOff)
  {
    coil.state = on ? 1 : 0;
  }
  else if (coil.mode == kModeAuto)
  {
    if (!on)
    {
      auto_control_off(coil);
    }
  }
  else if (is_on_mode(coil.mode))
  {
    on_set_on_off(coil, on);
  }
  coil.value = on;
}

// Kick (FUN_000c7178): elapsed time since the last kick, first-kick step of the mode, then the timers.
void fan_coil_kick(FanCoil &coil, std::uint32_t now_ms)
{
  const std::uint32_t elapsed = now_ms - coil.last_tick;
  coil.last_tick = now_ms;
  if (coil.mode == kModeOff)
  {
    coil.first_kick_done = true;
    return;
  }
  if (coil.mode == kModeAuto)
  {
    if (!coil.first_kick_done)
    {
      if (coil.state == 0)
      {
        auto_set_state(coil, 5);
        coil.t4 = 0;
      }
      coil.first_kick_done = true;
    }
    auto_kick(coil, elapsed);
    return;
  }
  if (is_on_mode(coil.mode))
  {
    if (!coil.first_kick_done)
    {
      if (coil.state == 0)
      {
        on_set_state(coil, 4);
      }
      coil.first_kick_done = true;
    }
    on_kick(coil, elapsed);
  }
}

} // namespace clu_objects::thermostat

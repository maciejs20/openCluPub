// Purpose: FanController of the Thermostat (fan speed 0..3), transcribed from CLU 5.15.24 N:147892-148440.
// Pure logic, see fan_controller.h.

#include "thermostat/fan_controller.h"

#include <cmath>

namespace clu_objects::thermostat
{
namespace
{

// Fan indexes of the three outputs.
constexpr int kLow = 0;
constexpr int kMedium = 1;
constexpr int kHigh = 2;

// Adds one fan call when the fan is present (FUN_000c643c checks the callback and its presence flag).
void add_call(const FanController &fc, FanCalls &out, int fan, bool on, bool force)
{
  if (!fc.present[fan] || out.count >= FanCalls::kMax)
  {
    return;
  }
  out.calls[out.count] = FanCall{static_cast<std::uint8_t>(fan), on, force};
  out.count += 1;
}

// Calls of the three outputs for (low, medium, high).
void set_outputs(const FanController &fc, FanCalls &out, bool low, bool medium, bool high, bool force)
{
  add_call(fc, out, kLow, low, force);
  add_call(fc, out, kMedium, medium, force);
  add_call(fc, out, kHigh, high, force);
}

// Speed decision of AUTO at current speed 0: below medium LOW, below high MEDIUM, else HIGH (a NaN distance
// matches none and keeps the speed).
int auto_from_zero(FanController &fc, float d, FanCalls &out)
{
  if (d < fc.medium)
  {
    fan_process_speed(fc, 1, out);
    return 0;
  }
  if (d < fc.high)
  {
    fan_process_speed(fc, 2, out);
    return 0;
  }
  if (fc.high <= d)
  {
    fan_process_speed(fc, 3, out);
    return 0;
  }
  return 1;
}

// AUTO at speed 1: above medium + hh up to MEDIUM, or HIGH without a medium fan, or LOW without both.
int auto_from_low(FanController &fc, float d, float hh, FanCalls &out)
{
  if (!(fc.medium + hh < d))
  {
    return 1;
  }
  if (fc.present[kMedium])
  {
    fan_process_speed(fc, 2, out);
    return 0;
  }
  if (fc.present[kHigh])
  {
    fan_process_speed(fc, 3, out);
    return 0;
  }
  fan_process_speed(fc, 1, out);
  return 1;
}

// AUTO at speed 2: above high + hh to HIGH (stay without a high fan), below medium - hh to LOW.
int auto_from_medium(FanController &fc, float d, float hh, FanCalls &out)
{
  if (fc.high + hh < d)
  {
    if (!fc.present[kHigh])
    {
      fan_process_speed(fc, 2, out);
      return 1;
    }
    fan_process_speed(fc, 3, out);
    return 0;
  }
  if (d < fc.medium - hh)
  {
    fan_process_speed(fc, 1, out);
    return 0;
  }
  return 1;
}

// AUTO at speed 3: below high - hh to MEDIUM, or LOW without a medium fan.
int auto_from_high(FanController &fc, float d, float hh, FanCalls &out)
{
  if (!(d < fc.high - hh))
  {
    return 1;
  }
  if (!fc.present[kMedium])
  {
    fan_process_speed(fc, 1, out);
    return 1;
  }
  fan_process_speed(fc, 2, out);
  return 0;
}

} // namespace

// MediumFanSpeedDelta setter (FUN_000c6200).
void fan_set_medium(FanController &fc, float d)
{
  if (d < 0.0f)
  {
    return;
  }
  if (fc.high < d)
  {
    fc.high = d;
  }
  fc.medium = d;
}

// HighFanSpeedDelta setter (FUN_000c624c).
void fan_set_high(FanController &fc, float d)
{
  if (d < 0.0f)
  {
    return;
  }
  if (d < fc.medium)
  {
    fc.medium = d;
  }
  fc.high = d;
}

// FanSpeedHysteresis setter (FUN_000c6768, new in 5.15.24).
void fan_set_hysteresis(FanController &fc, float d)
{
  if (d < 0.0f)
  {
    return;
  }
  fc.hyst = d;
}

// On/off (FUN_000c656c).
void fan_set_on_off(FanController &fc, bool on)
{
  if (!on)
  {
    if (fc.state != FanState::Off)
    {
      fc.last_state = fc.state;
      fc.state = FanState::Off;
    }
    return;
  }
  if (fc.state == FanState::Off)
  {
    fc.state = fc.last_state;
  }
}

// FanMode (FUN_000c6358).
void fan_set_mode(FanController &fc, std::uint8_t mode, FanCalls &out)
{
  if (mode == 0)
  {
    fc.state = FanState::Off;
    fan_process_speed(fc, 0, out);
    return;
  }
  if (mode > 4)
  {
    return;
  }
  if (fc.state != FanState::Off)
  {
    fc.state = mode == 1 ? FanState::Auto : FanState::Manual;
  }
  // Modes 2, 3, 4 pick LOW, MEDIUM, HIGH as the manual speed when that fan exists.
  if (mode >= 2 && fc.present[mode - 2])
  {
    fc.next_speed = static_cast<std::uint8_t>(mode - 1);
  }
}

// Marks fan `fan` as present.
void fan_set_present(FanController &fc, int fan)
{
  if (fan >= kLow && fan <= kHigh)
  {
    fc.present[fan] = true;
  }
}

// Speed change with the fallback through missing fans (FUN_000c649c).
int fan_process_speed(FanController &fc, std::uint8_t s, FanCalls &out)
{
  if (fc.speed == s)
  {
    return 1;
  }
  switch (s)
  {
  case 0:
    set_outputs(fc, out, false, false, false, false);
    break;
  case 1:
    if (!fc.present[kLow])
    {
      return 0;
    }
    set_outputs(fc, out, true, false, false, false);
    break;
  case 2:
    if (!fc.present[kMedium])
    {
      fan_process_speed(fc, 1, out);
      return 0;
    }
    set_outputs(fc, out, false, true, false, false);
    break;
  case 3:
    if (!fc.present[kHigh])
    {
      fan_process_speed(fc, 2, out);
      return 0;
    }
    set_outputs(fc, out, false, false, true, false);
    break;
  default:
    break;
  }
  fc.speed = s;
  return 0;
}

// Update (FUN_000c65b4): OFF 0; MANUAL the manual speed, 1; AUTO on the wrong side of the target LOW, 1;
// otherwise the speed from the distance with the half hysteresis.
int fan_update(FanController &fc, float temp, FanCalls &out)
{
  if (fc.state == FanState::Off)
  {
    return 0;
  }
  if (fc.state == FanState::Manual)
  {
    fan_process_speed(fc, fc.next_speed, out);
    return 1;
  }
  if (!(temp < fc.target) != fc.direction)
  {
    fan_process_speed(fc, 1, out);
    return 1;
  }
  const float d = std::fabs(fc.target - temp);
  const float hh = fc.hyst / 2.0f;
  switch (fc.speed)
  {
  case 0:
    return auto_from_zero(fc, d, out);
  case 1:
    return auto_from_low(fc, d, hh, out);
  case 2:
    return auto_from_medium(fc, d, hh, out);
  case 3:
    return auto_from_high(fc, d, hh, out);
  default:
    return 1;
  }
}

// Off-update (FUN_000c653c).
int fan_off_update(FanController &fc, FanCalls &out)
{
  if (fc.state == FanState::Manual)
  {
    return 0;
  }
  return fan_process_speed(fc, 0, out);
}

// Resend (FUN_000c6814).
void fan_resend(const FanController &fc, FanCalls &out)
{
  switch (fc.speed)
  {
  case 0:
    set_outputs(fc, out, false, false, false, true);
    break;
  case 1:
    set_outputs(fc, out, true, false, false, true);
    break;
  case 2:
    set_outputs(fc, out, false, true, false, true);
    break;
  case 3:
    set_outputs(fc, out, false, false, true, true);
    break;
  default:
    break;
  }
}

} // namespace clu_objects::thermostat

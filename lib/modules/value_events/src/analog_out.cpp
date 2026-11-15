// AnalogOUT field logic (lAnalogOUTClass of the CLU, dump:298743-299783 and accept_new_value
// dump:299854-299984): Value / ScaledValue setters with clamping and events, Scale, Ramp, Min, Max,
// HoldValue, Switch / SwitchOn / SwitchOff, the per-object timer `on_timer` and the simulated module
// output that follows the value with the ramp the CLU sends to the module.

#include "value_events.h"

#include "convert.h"

#include <cmath>

namespace grenton::value_events
{
namespace
{

// accept_new_value, TF-Bus 2.0 branch (dump 0xa35b8-0xa360e; 5.15.24 FUN_000a23bc ann:128619): OnValueChange (no
// argument), OnValueRise / OnValueLower, OnSwitchOn when leaving min or 0 (HOLDVAL = 1, dump 299904), OnSwitchOff
// when reaching min or 0 from above min (HOLDVAL = 0, dump 299922), so the next HoldValue steps down after a switch
// on and up after a switch off.  Nothing when the value did not change.
void accept_new_value(AnalogOut &f, std::uint32_t next, std::uint32_t prev, Plan &plan)
{
  if (prev == next)
  {
    return;
  }
  plan.add(kAoutOnValueChange);
  if (prev < next)
  {
    plan.add(kAoutOnValueRise);
  }
  if (prev > next)
  {
    plan.add(kAoutOnValueLower);
  }
  if (prev == f.min || prev == 0)
  {
    plan.add(kAoutOnSwitchOn);
    f.hold_val = 1;
  }
  if ((next == f.min || next == 0) && prev > f.min)
  {
    plan.add(kAoutOnSwitchOff);
    f.hold_val = 0;
  }
}

// Clamps `raw` into min..max with OnOutOfRange first, accepts it and stores it (common tail of
// lAnalogOUTClass_Value and _ScaledValue).
Plan store_value(AnalogOut &fields, std::uint32_t raw)
{
  Plan plan;
  const std::uint32_t prev = fields.value;
  if (raw > fields.max || raw < fields.min)
  {
    plan.add(kAoutOnOutOfRange);
    if (raw > fields.max)
    {
      raw = fields.max;
    }
    if (raw < fields.min)
    {
      raw = fields.min;
    }
  }
  accept_new_value(fields, raw, prev, plan);
  fields.value = raw;
  return plan;
}

// Full DAC range of the TF-Bus 2.0 hold step: 10 V * 400 steps * 100 ms (comment of the CLU at 0xa31e2,
// constant `.text_27` = 0x61a80 at 0xa3538).
constexpr std::uint32_t kHoldStepBase = 400000;
// Hold ramp used when the ramp is 0 (`MOVS R0, #10` at 0xa31d4).
constexpr std::uint32_t kHoldZeroRamp = 10;
// TFB_REQ_SETDACRAMP carries `ramp / 10` (UDIV by 10 at 0xa3200, 0xa32aa, 0xa3362, 0xa3408, 0xa2f2a).
constexpr std::uint32_t kRampUnitMs = 10;

// The SETDACRAMP record is 16 bits (analog-din.md 3.2: record = (uint16)(Ramp / 10)).
constexpr std::uint32_t kRampRecordMask = 0xFFFFu;
// aout_set_ramp: P = R / 100 ms (at least 1), S = P * 4095 / R output units.
constexpr std::uint32_t kRampPeriodDivisor = 100;
constexpr std::uint32_t kRampFullScale = 4095;

// Stores the ramp sent with TFB_REQ_SETDACRAMP: the module gets the 16-bit record `ramp / 10`, so the panel keeps
// that record * 10 in ms (Ramp 655360 wraps to 0).
void send_ramp(AnalogOut &f, std::uint32_t ramp)
{
  f.module_ramp = ((ramp / kRampUnitMs) & kRampRecordMask) * kRampUnitMs;
}

// TIM_SW part of on_timer (dump 0xa346e-0xa34be): a TIM_SW above 100 counts down by 100, 100 or less
// ends (`CMP R0, #101; BCC`); at 0 Value takes TIM_SW_VAL with the accept_new_value events.
void tick_switch_timer(AnalogOut &f, Plan &plan)
{
  if (f.tim_sw == 0)
  {
    return;
  }
  f.tim_sw = f.tim_sw > kAoutTimerStepMs ? f.tim_sw - kAoutTimerStepMs : 0;
  if (f.tim_sw == 0)
  {
    const std::uint32_t prev = f.value;
    f.value = f.tim_sw_val;
    accept_new_value(f, f.value, prev, plan);
  }
}

// HOLDTIME part of on_timer (dump 0xa34c2-0xa3512): below 100 ends, else counts down by 100
// (`CMP R0, #100; BCS`); at 0 HOLDVAL flips and the events compare Value with LAST_VALUE, which then
// takes Value.
void tick_hold_timer(AnalogOut &f, Plan &plan)
{
  if (f.hold_time == 0)
  {
    return;
  }
  f.hold_time = f.hold_time < kAoutTimerStepMs ? 0 : f.hold_time - kAoutTimerStepMs;
  if (f.hold_time == 0)
  {
    f.hold_val ^= 1u;
    accept_new_value(f, f.value, f.last_value, plan);
    f.last_value = f.value;
  }
}

} // namespace

// Value setter: volts * 400 cut to uint32 (lAnalogOUTClass_Value).
// TIM_SW_VAL takes the value before the change (dump 0xa2dd6), so a running Switch* timer ends there.
Plan analog_out_set_value(AnalogOut &fields, double volts)
{
  fields.tim_sw_val = fields.value;
  return store_value(fields, detail::to_u32(volts * kAoutStepsPerVolt));
}

// Control function: float `value * 400` cut to uint32; TIM_SW_VAL takes the value before the change like the
// Value setter (lAnalogOUTClass_Control, us:6892).
Plan analog_out_control(AnalogOut &fields, float value)
{
  fields.tim_sw_val = fields.value;
  return store_value(fields, detail::to_u32(static_cast<double>(value * static_cast<float>(kAoutStepsPerVolt))));
}

// ScaledValue setter: value * 400 * 1000 / scale, rounded (lAnalogOUTClass_ScaledValue); scale 0 = nil.
// Unlike Value it leaves TIM_SW_VAL and sends the Ramp field to the module (dump 0xa2f26-0xa2f32).
Plan analog_out_set_scaled(AnalogOut &fields, double value, bool &changed)
{
  changed = false;
  if (fields.scale == 0)
  {
    return Plan{};
  }
  changed = true;
  const double raw = value * (kAoutStepsPerVolt * 1000.0 / static_cast<double>(fields.scale));
  const Plan plan = store_value(fields, detail::to_u32(std::round(raw)));
  send_ramp(fields, fields.ramp);
  return plan;
}

// value / 400.
double analog_out_volts(const AnalogOut &fields)
{
  return static_cast<double>(fields.value) / kAoutStepsPerVolt;
}

// value * scale / (1000 * 400).
double analog_out_scaled(const AnalogOut &fields)
{
  return static_cast<double>(fields.value) * static_cast<double>(fields.scale) / (1000 * kAoutStepsPerVolt);
}

// scale * 1000 cut to uint32 (lAnalogOUTClass_Scale).
void analog_out_set_scale(AnalogOut &fields, double scale)
{
  fields.scale = detail::to_u32(scale * 1000);
}

// scale / 1000.
double analog_out_scale(const AnalogOut &fields)
{
  return static_cast<double>(fields.scale) / 1000.0;
}

// Min only for 0 <= volts < max/400 (lAnalogOUTClass_Min).
bool analog_out_set_min(AnalogOut &fields, double volts)
{
  if (!(volts < static_cast<double>(fields.max) / kAoutStepsPerVolt && volts >= 0))
  {
    return false;
  }
  fields.min = detail::to_u32(volts * kAoutStepsPerVolt);
  return true;
}

// Max only for min/400 < volts <= 10 (lAnalogOUTClass_Max).
bool analog_out_set_max(AnalogOut &fields, double volts)
{
  if (!(volts <= 10 && volts > static_cast<double>(fields.min) / kAoutStepsPerVolt))
  {
    return false;
  }
  fields.max = detail::to_u32(volts * kAoutStepsPerVolt);
  return true;
}

// `(uint_32)luaL_checknumber` of lAnalogOUTClass_Ramp, then SETDACRAMP `ramp / 10`.
void analog_out_set_ramp(AnalogOut &fields, double ramp)
{
  fields.ramp = detail::to_u32(ramp);
  send_ramp(fields, fields.ramp);
}

// lAnalogOUTClass_Hold, TF-Bus 2.0 branch (ANALOG_DIN is a module_2_0 type): step = (uint16)(400000 /
// ramp) (`UXTH` at 0xa31f4), 0 -> 1; up: value + step when it stays <= max, else max (0xa3212); down:
// value - step when min + step <= value, else min (0xa322e).  The CLU then sends SETDACRAMP and
// SETDACVAL; it raises no event here (0xa3248-0xa3258).
void analog_out_hold(AnalogOut &fields, bool has_ramp, std::uint32_t ramp)
{
  fields.hold_time = kAoutHoldTimeMs;
  std::uint32_t r = has_ramp ? ramp : fields.ramp;
  if (r == 0)
  {
    r = kHoldZeroRamp;
  }
  std::uint32_t step = static_cast<std::uint16_t>(kHoldStepBase / r);
  if (step == 0)
  {
    step = 1;
  }
  send_ramp(fields, r);
  if (fields.hold_val == 0)
  {
    fields.value = fields.max >= fields.value + step ? fields.value + step : fields.max;
  }
  else
  {
    fields.value = fields.min + step <= fields.value ? fields.value - step : fields.min;
  }
}

// lAnalogOUTClass_Switch / _SwitchOn / _SwitchOff: timeout and ramp are `(uint_32)luaL_checknumber`;
// the ramp goes to the module before the value; TIM_SW only when timeout > 0 (0xa32d0, 0xa3376, 0xa341c).
Plan analog_out_switch(AnalogOut &fields, AoutSwitch kind, double timeout, bool has_ramp, double ramp)
{
  const std::uint32_t time = detail::to_u32(timeout);
  const std::uint32_t prev = fields.value;
  send_ramp(fields, has_ramp ? detail::to_u32(ramp) : fields.ramp);
  // Switch turns on when the value is at or below min (`CMP; BCC` at 0xa32b6), otherwise off.
  const bool on = kind == AoutSwitch::On || (kind == AoutSwitch::Toggle && fields.value <= fields.min);
  fields.value = on ? fields.max : fields.min;
  fields.tim_sw_val = on ? fields.min : fields.max;
  if (time > 0)
  {
    fields.tim_sw = time;
  }
  Plan plan;
  accept_new_value(fields, fields.value, prev, plan);
  return plan;
}

// on_timer: the switch timer first, then the hold timer (the CLU order).
Plan analog_out_tick(AnalogOut &fields)
{
  Plan plan;
  tick_switch_timer(fields, plan);
  tick_hold_timer(fields, plan);
  return plan;
}

// P = max(1, R / 100).
std::uint32_t analog_out_step_period(std::uint32_t module_ramp)
{
  const std::uint32_t p = module_ramp / kRampPeriodDivisor;
  return p == 0 ? 1u : p;
}

// S = P * 4095 / R (R > 0).
std::uint32_t analog_out_step_size(std::uint32_t module_ramp)
{
  if (module_ramp == 0)
  {
    return 0;
  }
  const std::uint64_t p = analog_out_step_period(module_ramp);
  return static_cast<std::uint32_t>(p * kRampFullScale / module_ramp);
}

namespace
{

// One ramp step of S towards the target, or the target itself when it is at most S away.
void ramp_step(AnalogOut &f, std::uint32_t step)
{
  if (f.output < f.value)
  {
    f.output = f.value - f.output <= step ? f.value : f.output + step;
  }
  else
  {
    f.output = f.output - f.value <= step ? f.value : f.output - step;
  }
}

} // namespace

// DAC 0 and ramp 0 like the module start (analog-din.md 4), remembering the CLU value of the moment.
bool analog_out_module_reset(AnalogOut &fields)
{
  const bool changed = fields.output != 0;
  fields.output = 0;
  fields.module_ramp = 0;
  fields.ramping = false;
  fields.module_lost = true;
  fields.lost_value = fields.value;
  return changed;
}

// aout_poll with made-up steps: the k-th step of a ramp is due at its start + k * (P + 1) ms.  After a module reset
// nothing moves until the CLU sends a new value.
bool analog_out_follow(AnalogOut &fields, std::uint32_t now_ms)
{
  if (fields.module_lost)
  {
    if (fields.value == fields.lost_value)
    {
      return false;
    }
    fields.module_lost = false;
  }
  if (fields.output == fields.value)
  {
    fields.ramping = false;
    return false;
  }
  if (fields.module_ramp == 0)
  {
    fields.output = fields.value;
    fields.ramping = false;
    return true;
  }
  const std::uint32_t period = analog_out_step_period(fields.module_ramp);
  const std::uint32_t step = analog_out_step_size(fields.module_ramp);
  if (!fields.ramping)
  {
    // The first step comes at once: the module's last step time belongs to the previous ramp.
    fields.ramping = true;
    fields.last_step_ms = now_ms - (period + 1u);
  }
  bool changed = false;
  // Wrap-safe: now - last_step is the elapsed time even across the 32-bit wrap of the clock.
  while (fields.output != fields.value && now_ms - fields.last_step_ms > period)
  {
    ramp_step(fields, step);
    fields.last_step_ms += period + 1u;
    changed = true;
  }
  if (fields.output == fields.value)
  {
    fields.ramping = false;
  }
  return changed;
}

// output / 400.
double analog_out_output_volts(const AnalogOut &fields)
{
  return static_cast<double>(fields.output) / kAoutStepsPerVolt;
}

} // namespace grenton::value_events

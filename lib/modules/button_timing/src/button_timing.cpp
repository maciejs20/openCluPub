// CLU button timing shared by DIN and PANEL_BUTTON: hold ticks, release classification and the
// state-change report replay rules.  The CLU sources and dump lines are named in the header;
// here each function says which instructions it follows.
//
// Called from the grenton task only (or from native tests).

#include "button_timing.h"

namespace grenton::button_timing
{
namespace
{

// Appends one step to `plan` (the array always has room: at most 5 steps are planned).
void push_step(ReportPlan &plan, Event event, std::uint8_t value)
{
  plan.steps[plan.count] = Step{event, value};
  plan.count = static_cast<std::uint8_t>(plan.count + 1u);
}

// Appends the events of one SendOnChangeEvents run for `value` (DIN 0x99560, BUTT 0x9bd18):
// OnValueChange(value); for 1 OnSwitchOn; for 0 the release class, counter = 0, OnSwitchOff.
void push_change_events(ReportPlan &plan, Channel &channel, const Params &params, bool value)
{
  push_step(plan, Event::OnValueChange, value ? 1u : 0u);
  if (value)
  {
    push_step(plan, Event::OnSwitchOn, 1u);
    return;
  }
  push_step(plan, classify_release(channel, params), 0u);
  push_step(plan, Event::OnSwitchOff, 0u);
}

} // namespace

// ROUND_INT_TO of the CLU (0x992a4: SDIV to/2, ADDS, SDIV, MLA): signed truncating division,
// result taken as uint32 by the unsigned comparisons of on_timer.  Returns 0 for step 0.
std::uint32_t round_to_step(std::int64_t value, std::uint32_t step)
{
  if (step == 0)
  {
    return 0;
  }
  const auto s = static_cast<std::int64_t>(step);
  const std::int64_t plus_half = value + s / 2;
  // C++ division truncates toward zero like SDIV, so -150 + 50 = -100 stays -100.
  return static_cast<std::uint32_t>(plus_half / s * s);
}

// on_timer (DIN 0x996b0-0x996fc, BUTT 0x9bee4-0x9bf2e): counter += 100 while Value > 0;
// OnHold when counter >= rounded delay (BCC, unsigned) and (counter - delay) % rounded interval
// is 0 (UDIV/MLS, unsigned).  Returns true when OnHold fires.
bool tick(Channel &channel, bool value_on, std::int64_t hold_delay_ms, std::int64_t hold_interval_ms)
{
  if (!value_on)
  {
    return false;
  }
  channel.counter_ms += kTimerStepMs;
  const std::uint32_t delay = round_to_step(hold_delay_ms);
  if (channel.counter_ms < delay)
  {
    return false;
  }
  const std::uint32_t since_delay = channel.counter_ms - delay;
  const std::uint32_t interval = round_to_step(hold_interval_ms);
  // UDIV by 0 yields 0 on Cortex-M, so MLS leaves the dividend: only since_delay 0 matches.
  const std::uint32_t remainder = (interval == 0) ? since_delay : since_delay % interval;
  return remainder == 0;
}

// Release branch of SendOnChangeEvents: counter > 2000 → OnLongPress, counter >=
// short_press_min_ms → OnShortPress, otherwise OnClick; then counter = 0 (STR at 0x995b4).
Event classify_release(Channel &channel, const Params &params)
{
  const std::uint32_t counter = channel.counter_ms;
  channel.counter_ms = 0;
  if (counter > kLongPressAboveMs)
  {
    return Event::OnLongPress;
  }
  if (counter >= params.short_press_min_ms)
  {
    return Event::OnShortPress;
  }
  return Event::OnClick;
}

// TFBus_2_0_ActionDIN gate: compare the masked bit with the stored one, store it, report a difference only.
bool tfbus_din_gate(std::uint32_t &last_masked, std::uint8_t idx, bool bit)
{
  const std::uint32_t mask = idx < 32u ? (std::uint32_t{1} << idx) : 0u;
  const std::uint32_t masked = bit ? mask : 0u;
  const bool differs = masked != last_masked;
  last_masked = masked;
  return differs;
}

// InputType 1: the stored masked bit becomes ~bit & 1 (whole word inverted, then the low bit kept).
void tfbus_input_type_inverts(std::uint32_t &last_masked)
{
  last_masked = ~last_masked & 1u;
}

// value_now of lDinClass_Isr: InputType 0 keeps the module level, anything else inverts it.
bool din_value_now(std::int64_t input_type, bool raw)
{
  return input_type == 0 ? raw : !raw;
}

// Isr with D_EV_STATE_CHANGE (DIN 0x99670-0x996a8, BUTT 0x9be9e-0x9bede).  Returns the plan;
// the channel counter and INITIALIZED flag are updated here.
ReportPlan plan_state_change(Channel &channel, const Params &params, bool stored, bool reported)
{
  ReportPlan plan;
  if (stored == reported)
  {
    if (stored)
    {
      // Value 1 again: the release 1 -> 0 was missed (SendOnChangeEvents with dummy0).
      push_change_events(plan, channel, params, false);
    }
    else if (params.same_zero_needs_initialized && !channel.initialized)
    {
      // DIN, not initialized: return before storing anything (BEQ to the epilogue, 0x9968c).
      return plan;
    }
    else
    {
      // Value 0 again: a press was missed, replayed with length 0 (dummy1).
      push_change_events(plan, channel, params, true);
    }
  }
  plan.store = true;
  channel.initialized = true;
  push_change_events(plan, channel, params, reported);
  return plan;
}

} // namespace grenton::button_timing

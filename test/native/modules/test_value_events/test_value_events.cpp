// Field logic of the CLU value objects (lib/modules/value_events): AnalogIN reports with sensitivity and range
// events, AnalogOUT setters with clamping and accept_new_value events, HoldValue, Switch / SwitchOn /
// SwitchOff with their timer, the module output ramp of ANALOG_DIN, the 1-Wire hub report rules,
// ONEW_SENSOR readings, connect / disconnect / status reports and the "no reading" start value -2550 of the CLU.
// Run: bash .claude/skills/openclu-coding/test.sh test_value_events

#include "hub_report.h"
#include "value_events.h"

#include <unity.h>

#include <cstdint>
#include <initializer_list>

using namespace grenton::value_events;

void setUp() {}
void tearDown() {}

namespace
{

// Compares the event numbers of `plan` with `expected` (count first).
void expect_events(const Plan &plan, std::initializer_list<int> expected)
{
  TEST_ASSERT_EQUAL_UINT(expected.size(), plan.count);
  std::size_t i = 0;
  for (int event : expected)
  {
    TEST_ASSERT_EQUAL_INT(event, plan.steps[i].event);
    ++i;
  }
}

} // namespace

// Start values of lAnalogINClass_Init: Value 0 (the CLU constant before the first report), scale 1,
// min 0, max 24, sensitivity 0.01.
void test_analog_in_start_values()
{
  const AnalogIn f;
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.0, analog_in_value(f));
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.0, analog_in_percent(f));
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 1.0, f.scale);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 24.0, f.max);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.01, f.sensitivity);
}

// A first report of 5.00 V: OnValueChange with the scaled value, OnValueRise, OnSwitchOn (crossing min
// upward); prev follows curr.
void test_analog_in_first_report_rises_and_switches_on()
{
  AnalogIn f;
  f.scale = 2;
  const Plan plan = analog_in_report(f, 500);
  expect_events(plan, {kAinOnValueChange, kAinOnValueRise, kAinOnSwitchOn});
  TEST_ASSERT_TRUE(plan.steps[0].has_arg);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 10.0, plan.steps[0].arg);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 5.0, f.prev);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 10.0, analog_in_value(f));
}

// A change within the sensitivity stores curr but raises nothing and keeps prev; the same value twice
// changes nothing; the boundary (diff == sensitivity) raises nothing (strict comparison).
void test_analog_in_sensitivity_boundary()
{
  AnalogIn f;
  f.sensitivity = 0.5;
  TEST_ASSERT_EQUAL_UINT(0, analog_in_report(f, 50).count); // diff 0.5 == sensitivity
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.5, f.curr);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.0, f.prev);
  TEST_ASSERT_EQUAL_UINT(0, analog_in_report(f, 50).count); // same value
  const Plan plan = analog_in_report(f, 51);                 // diff 0.51 > 0.5
  TEST_ASSERT_EQUAL_UINT(3, plan.count);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.51, f.prev);
}

// Leaving the range raises OnOutOfRange; coming back raises OnInRange; falling to min raises OnSwitchOff.
void test_analog_in_range_events()
{
  AnalogIn f;
  f.min = 1;
  f.max = 5;
  expect_events(analog_in_report(f, 600), {kAinOnValueChange, kAinOnValueRise, kAinOnOutOfRange,
                                           kAinOnSwitchOn});
  expect_events(analog_in_report(f, 300), {kAinOnValueChange, kAinOnValueLower, kAinOnInRange});
  expect_events(analog_in_report(f, 100), {kAinOnValueChange, kAinOnValueLower, kAinOnSwitchOff});
}

// MinValue only below max, MaxValue only above min; Value% follows curr * 100 / (max / scale).
void test_analog_in_setters_and_percent()
{
  AnalogIn f;
  TEST_ASSERT_FALSE(analog_in_set_min(f, 24));
  TEST_ASSERT_TRUE(analog_in_set_min(f, 2));
  TEST_ASSERT_FALSE(analog_in_set_max(f, 2));
  TEST_ASSERT_TRUE(analog_in_set_max(f, 10));
  analog_in_report(f, 250);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 25.0, analog_in_percent(f));
}

// AnalogOUT start values and Value setter: 5 V = 2000 steps, events change, rise, switch-on.
void test_analog_out_set_value_events()
{
  AnalogOut f;
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.0, analog_out_volts(f));
  const Plan plan = analog_out_set_value(f, 5);
  expect_events(plan, {kAoutOnValueChange, kAoutOnValueRise, kAoutOnSwitchOn});
  TEST_ASSERT_FALSE(plan.steps[0].has_arg);
  TEST_ASSERT_EQUAL_UINT32(2000, f.value);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 5.0, analog_out_volts(f));
  expect_events(analog_out_set_value(f, 0), {kAoutOnValueChange, kAoutOnValueLower, kAoutOnSwitchOff});
  TEST_ASSERT_EQUAL_UINT(0, analog_out_set_value(f, 0).count);
}

// Control function: value * 400 in float like the CLU - 0.35f gives 140 steps (the double product of the same
// float, 139.99999..., gives 139 through the Value setter); TIM_SW_VAL keeps the value before the change.
void test_analog_out_control_float_product()
{
  AnalogOut f;
  expect_events(analog_out_control(f, 1.0f), {kAoutOnValueChange, kAoutOnValueRise, kAoutOnSwitchOn});
  TEST_ASSERT_EQUAL_UINT32(400, f.value);
  analog_out_control(f, 0.35f);
  TEST_ASSERT_EQUAL_UINT32(140, f.value);
  TEST_ASSERT_EQUAL_UINT32(400, f.tim_sw_val);
  analog_out_set_value(f, static_cast<double>(0.35f));
  TEST_ASSERT_EQUAL_UINT32(139, f.value);
}

// Above max: OnOutOfRange first, then the value is clamped to 10 V; a negative number becomes 0.
void test_analog_out_clamps_out_of_range()
{
  AnalogOut f;
  expect_events(analog_out_set_value(f, 12), {kAoutOnOutOfRange, kAoutOnValueChange, kAoutOnValueRise,
                                              kAoutOnSwitchOn});
  TEST_ASSERT_EQUAL_UINT32(4000, f.value);
  expect_events(analog_out_set_value(f, -3), {kAoutOnValueChange, kAoutOnValueLower, kAoutOnSwitchOff});
  TEST_ASSERT_EQUAL_UINT32(0, f.value);
}

// ScaledValue: with scale 2 a scaled 4 is 2 V; scale 0 changes nothing.
void test_analog_out_scaled_value()
{
  AnalogOut f;
  analog_out_set_scale(f, 2);
  TEST_ASSERT_EQUAL_UINT32(2000, f.scale);
  bool changed = false;
  analog_out_set_scaled(f, 4, changed);
  TEST_ASSERT_TRUE(changed);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 2.0, analog_out_volts(f));
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 4.0, analog_out_scaled(f));
  analog_out_set_scale(f, 0);
  const Plan none = analog_out_set_scaled(f, 9, changed);
  TEST_ASSERT_FALSE(changed);
  TEST_ASSERT_EQUAL_UINT(0, none.count);
}

// Min / Max setters keep their CLU bounds.
void test_analog_out_min_max_bounds()
{
  AnalogOut f;
  TEST_ASSERT_FALSE(analog_out_set_min(f, -1));
  TEST_ASSERT_FALSE(analog_out_set_min(f, 10));
  TEST_ASSERT_TRUE(analog_out_set_min(f, 1));
  TEST_ASSERT_EQUAL_UINT32(400, f.min);
  TEST_ASSERT_FALSE(analog_out_set_max(f, 10.5));
  TEST_ASSERT_FALSE(analog_out_set_max(f, 1));
  TEST_ASSERT_TRUE(analog_out_set_max(f, 8));
  TEST_ASSERT_EQUAL_UINT32(3200, f.max);
}

// Before the first reading the sensor reads -255.0 (UNREACHABLE_STATE is a valid temperature),
// Status 0, serial numbers 0; 85.0 and 0x7fff are not temperatures.
void test_one_wire_start_values()
{
  const OneWire f;
  double value = 0;
  TEST_ASSERT_TRUE(one_wire_value(f, value));
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, -255.0, value);
  TEST_ASSERT_EQUAL_INT16(kOwDisconnected, f.status);
  TEST_ASSERT_EQUAL_UINT32(0, f.hub_sn);
  TEST_ASSERT_FALSE(one_wire_valid(850));
  TEST_ASSERT_FALSE(one_wire_valid(0x7fff));
  TEST_ASSERT_TRUE(one_wire_valid(849));
}

// First reading 21.5: change (21.5), rise, connect; a step below the threshold only stores the value.
void test_one_wire_reading_events()
{
  OneWire f;
  const Plan first = one_wire_reading(f, 215);
  expect_events(first, {kOwOnValueChange, kOwOnValueRise, kOwOnConnect});
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 21.5, first.steps[0].arg);
  TEST_ASSERT_EQUAL_UINT(0, one_wire_reading(f, 220).count); // 0.5 < threshold 1.0
  expect_events(one_wire_reading(f, 225), {kOwOnValueChange, kOwOnValueRise}); // 1.0 == threshold
  expect_events(one_wire_reading(f, 200), {kOwOnValueChange, kOwOnValueLower});
  TEST_ASSERT_EQUAL_UINT(0, one_wire_reading(f, 850).count); // not a temperature
}

// Out of range (default 0..100 degrees) raises OnOutOfRange before the change.
void test_one_wire_out_of_range()
{
  OneWire f;
  one_wire_set_max(f, 30);
  TEST_ASSERT_EQUAL_INT16(300, f.max);
  expect_events(one_wire_reading(f, 310), {kOwOnOutOfRange, kOwOnValueChange, kOwOnValueRise, kOwOnConnect});
}

// Status report: a parameter 1 connects, the same status changes nothing, leaving CONNECTED disconnects.
void test_one_wire_status()
{
  OneWire f;
  expect_events(one_wire_status(f, 1), {kOwOnConnect});
  TEST_ASSERT_EQUAL_INT16(kOwConnected, f.status);
  TEST_ASSERT_EQUAL_UINT(0, one_wire_status(f, 1).count);
  expect_events(one_wire_status(f, 2), {kOwOnDisconnect});
  TEST_ASSERT_EQUAL_INT16(2, f.status);
}

// Threshold setter takes tenths, cut like the CLU int16 cast.
void test_one_wire_threshold()
{
  OneWire f;
  one_wire_set_threshold(f, 0.5);
  TEST_ASSERT_EQUAL_INT16(5, f.trigger);
  one_wire_set_min(f, -55);
  TEST_ASSERT_EQUAL_INT16(-550, f.min);
}

// Runs every test of the value object logic.
// Runs `n` timer steps and returns the plan of the last one.
static Plan ticks(AnalogOut &f, int n)
{
  Plan last;
  for (int i = 0; i < n; ++i)
  {
    last = analog_out_tick(f);
  }
  return last;
}

// Ramp setter: the number cut to uint32 and the module ramp `ramp / 10` (kept in ms).
void test_analog_out_ramp_setter_sends_module_ramp()
{
  AnalogOut f;
  TEST_ASSERT_EQUAL_UINT32(0, f.module_ramp);
  analog_out_set_ramp(f, 1234.9);
  TEST_ASSERT_EQUAL_UINT32(1234, f.ramp);
  TEST_ASSERT_EQUAL_UINT32(1230, f.module_ramp);
  analog_out_set_ramp(f, 9);
  TEST_ASSERT_EQUAL_UINT32(0, f.module_ramp);
}

// HoldValue with ramp 1000: step 400000 / 1000 = 400 up from 0, no events, HOLDTIME 300; at max the
// value stops at max.
void test_analog_out_hold_steps_up_to_max()
{
  AnalogOut f;
  analog_out_hold(f, true, 1000);
  TEST_ASSERT_EQUAL_UINT32(400, f.value);
  TEST_ASSERT_EQUAL_UINT32(300, f.hold_time);
  TEST_ASSERT_EQUAL_UINT32(1000, f.module_ramp);
  f.value = 3601;
  analog_out_hold(f, true, 1000);
  TEST_ASSERT_EQUAL_UINT32(4000, f.value);
  f.value = 3600; // value + step == max: still a step
  analog_out_hold(f, true, 1000);
  TEST_ASSERT_EQUAL_UINT32(4000, f.value);
}

// Without a ramp argument HoldValue uses the Ramp field (500 -> step 800); ramp 0 counts as 10 (step
// 40000, cut to 16 bits = 40000); a ramp above 400000 gives step 0 -> 1; ramp 6 gives 66666 -> 1130.
void test_analog_out_hold_step_from_ramp()
{
  AnalogOut f;
  analog_out_hold(f, false, 0);
  TEST_ASSERT_EQUAL_UINT32(800, f.value);
  f.value = 0;
  analog_out_hold(f, true, 0);
  TEST_ASSERT_EQUAL_UINT32(4000, f.value);
  TEST_ASSERT_EQUAL_UINT32(10, f.module_ramp);
  f.value = 0;
  analog_out_hold(f, true, 500000);
  TEST_ASSERT_EQUAL_UINT32(1, f.value);
  f.value = 0;
  analog_out_hold(f, true, 6);
  TEST_ASSERT_EQUAL_UINT32(66666u & 0xffffu, f.value);
}

// The hold ends 300 ms after the last call (third tick): HOLDVAL flips and the events compare Value
// with LAST_VALUE; the next HoldValue steps down and stops at min.
void test_analog_out_hold_end_events_and_direction()
{
  AnalogOut f;
  analog_out_hold(f, true, 1000);
  TEST_ASSERT_EQUAL_UINT(0, ticks(f, 2).count);
  analog_out_hold(f, true, 1000); // a new call restarts HOLDTIME
  TEST_ASSERT_EQUAL_UINT(0, ticks(f, 2).count);
  expect_events(analog_out_tick(f), {kAoutOnValueChange, kAoutOnValueRise, kAoutOnSwitchOn});
  TEST_ASSERT_EQUAL_UINT32(1, f.hold_val);
  TEST_ASSERT_EQUAL_UINT32(800, f.last_value);
  analog_out_hold(f, true, 1000);
  TEST_ASSERT_EQUAL_UINT32(400, f.value);
  analog_out_hold(f, true, 1000);
  TEST_ASSERT_EQUAL_UINT32(0, f.value);
  f.min = 100;
  f.value = 499; // min + step > value: min
  analog_out_hold(f, true, 1000);
  TEST_ASSERT_EQUAL_UINT32(100, f.value);
  expect_events(ticks(f, 3), {kAoutOnValueChange, kAoutOnValueLower, kAoutOnSwitchOff});
  TEST_ASSERT_EQUAL_UINT32(0, f.hold_val);
}

// HoldValue during a running output ramp (R 1000: 40 units every 11 ms) moves the target: the output stops at
// the held value instead of going on to max.
void test_analog_out_hold_stops_ramp()
{
  AnalogOut f;
  analog_out_set_ramp(f, 1000);
  analog_out_switch(f, AoutSwitch::On, 0, false, 0);
  TEST_ASSERT_TRUE(analog_out_follow(f, 0));
  TEST_ASSERT_TRUE(analog_out_follow(f, 22));
  TEST_ASSERT_EQUAL_UINT32(120, f.output);
  f.hold_val = 1;
  analog_out_hold(f, true, 1000);
  TEST_ASSERT_EQUAL_UINT32(3600, f.value);
  TEST_ASSERT_TRUE(analog_out_follow(f, 5000));
  TEST_ASSERT_EQUAL_UINT32(3600, f.output);
  TEST_ASSERT_FALSE(f.ramping);
}

// SwitchOn: max at once with the events, TIM_SW_VAL = min; after `timeout` ms the value goes back
// to min with the events.  250 ms: 150, 50, 0 -> back on the third tick.
void test_analog_out_switch_on_with_time()
{
  AnalogOut f;
  expect_events(analog_out_switch(f, AoutSwitch::On, 250, false, 0),
                {kAoutOnValueChange, kAoutOnValueRise, kAoutOnSwitchOn});
  TEST_ASSERT_EQUAL_UINT32(4000, f.value);
  TEST_ASSERT_EQUAL_UINT32(250, f.tim_sw);
  TEST_ASSERT_EQUAL_UINT(0, ticks(f, 2).count);
  expect_events(analog_out_tick(f), {kAoutOnValueChange, kAoutOnValueLower, kAoutOnSwitchOff});
  TEST_ASSERT_EQUAL_UINT32(0, f.value);
  TEST_ASSERT_EQUAL_UINT(0, ticks(f, 5).count);
}

// Timer boundary: 100 ms ends on the first tick, 101 ms on the second.
void test_analog_out_switch_timer_boundary()
{
  AnalogOut f;
  analog_out_switch(f, AoutSwitch::On, 100, false, 0);
  expect_events(analog_out_tick(f), {kAoutOnValueChange, kAoutOnValueLower, kAoutOnSwitchOff});
  analog_out_switch(f, AoutSwitch::On, 101, false, 0);
  TEST_ASSERT_EQUAL_UINT(0, analog_out_tick(f).count);
  TEST_ASSERT_EQUAL_UINT32(1, f.tim_sw);
  expect_events(analog_out_tick(f), {kAoutOnValueChange, kAoutOnValueLower, kAoutOnSwitchOff});
}

// SwitchOff from max: min with the events, TIM_SW_VAL = max; timeout 0 starts no timer; a second
// SwitchOff changes nothing.
void test_analog_out_switch_off()
{
  AnalogOut f;
  f.value = 4000;
  expect_events(analog_out_switch(f, AoutSwitch::Off, 0, false, 0),
                {kAoutOnValueChange, kAoutOnValueLower, kAoutOnSwitchOff});
  TEST_ASSERT_EQUAL_UINT32(0, f.value);
  TEST_ASSERT_EQUAL_UINT32(4000, f.tim_sw_val);
  TEST_ASSERT_EQUAL_UINT32(0, f.tim_sw);
  TEST_ASSERT_EQUAL_UINT(0, analog_out_switch(f, AoutSwitch::Off, 0, false, 0).count);
}

// Switch toggles: at or below min -> max, above min -> min (also from a middle value).
void test_analog_out_switch_toggles()
{
  AnalogOut f;
  f.min = 400;
  f.value = 400;
  analog_out_switch(f, AoutSwitch::Toggle, 0, false, 0);
  TEST_ASSERT_EQUAL_UINT32(4000, f.value);
  TEST_ASSERT_EQUAL_UINT32(400, f.tim_sw_val);
  analog_out_switch(f, AoutSwitch::Toggle, 0, false, 0);
  TEST_ASSERT_EQUAL_UINT32(400, f.value);
  f.value = 401;
  analog_out_switch(f, AoutSwitch::Toggle, 0, false, 0);
  TEST_ASSERT_EQUAL_UINT32(400, f.value);
  f.value = 0; // below min (set by HoldValue clamp elsewhere)
  analog_out_switch(f, AoutSwitch::Toggle, 0, false, 0);
  TEST_ASSERT_EQUAL_UINT32(4000, f.value);
}

// A new switch call replaces the running timer; with timeout 0 the running timer keeps going and ends
// at the new TIM_SW_VAL; a Value set during the timer makes it end at the value before the set.
void test_analog_out_new_call_and_running_timer()
{
  AnalogOut f;
  analog_out_switch(f, AoutSwitch::On, 1000, false, 0);
  analog_out_switch(f, AoutSwitch::On, 300, false, 0);
  TEST_ASSERT_EQUAL_UINT(0, ticks(f, 2).count);
  TEST_ASSERT_EQUAL_UINT(3, analog_out_tick(f).count);
  TEST_ASSERT_EQUAL_UINT32(0, f.value);
  analog_out_switch(f, AoutSwitch::On, 500, false, 0);
  analog_out_switch(f, AoutSwitch::Off, 0, false, 0); // TIM_SW stays 500, TIM_SW_VAL = max
  ticks(f, 5);
  TEST_ASSERT_EQUAL_UINT32(4000, f.value);
  analog_out_switch(f, AoutSwitch::Off, 300, false, 0);
  analog_out_set_value(f, 5); // TIM_SW_VAL = 0, the value before the set
  ticks(f, 3);
  TEST_ASSERT_EQUAL_UINT32(0, f.value);
}

// The switch methods send the ramp argument (or the Ramp field) to the module; ScaledValue sends Ramp.
void test_analog_out_switch_ramp_argument()
{
  AnalogOut f;
  analog_out_switch(f, AoutSwitch::On, 0, true, 2000);
  TEST_ASSERT_EQUAL_UINT32(2000, f.module_ramp);
  analog_out_switch(f, AoutSwitch::Off, 0, false, 0);
  TEST_ASSERT_EQUAL_UINT32(500, f.module_ramp);
  f.module_ramp = 0;
  bool changed = false;
  analog_out_set_scaled(f, 1, changed);
  TEST_ASSERT_EQUAL_UINT32(500, f.module_ramp);
}

// Module ramp 0: the output jumps to the value at once.
void test_analog_out_ramp_zero_jumps()
{
  AnalogOut f;
  analog_out_set_value(f, 2);
  TEST_ASSERT_TRUE(analog_out_follow(f, 0));
  TEST_ASSERT_EQUAL_UINT32(800, f.output);
  TEST_ASSERT_FALSE(analog_out_follow(f, 1));
}

// aout_set_ramp: R 1000 → P 10 ms, S 40; R 100 → P 1, S 40; R 50 → P 1, S 81; R 15000 → P 150, S 40.
void test_analog_out_ramp_period_and_step()
{
  TEST_ASSERT_EQUAL_UINT32(10, analog_out_step_period(1000));
  TEST_ASSERT_EQUAL_UINT32(40, analog_out_step_size(1000));
  TEST_ASSERT_EQUAL_UINT32(1, analog_out_step_period(100));
  TEST_ASSERT_EQUAL_UINT32(40, analog_out_step_size(100));
  TEST_ASSERT_EQUAL_UINT32(1, analog_out_step_period(50));
  TEST_ASSERT_EQUAL_UINT32(81, analog_out_step_size(50));
  TEST_ASSERT_EQUAL_UINT32(150, analog_out_step_period(15000));
  TEST_ASSERT_EQUAL_UINT32(40, analog_out_step_size(15000));
}

// R 1000, 0 → 10 V (4000): the first step at once, then every 11 ms; the 100th step (at 1089 ms) snaps to 4000.
void test_analog_out_ramp_1000_full_scale_time()
{
  AnalogOut f;
  analog_out_set_ramp(f, 1000);
  analog_out_set_value(f, 10);
  TEST_ASSERT_TRUE(analog_out_follow(f, 0));
  TEST_ASSERT_EQUAL_UINT32(40, f.output);
  TEST_ASSERT_FALSE(analog_out_follow(f, 10));
  TEST_ASSERT_TRUE(analog_out_follow(f, 11));
  TEST_ASSERT_EQUAL_UINT32(80, f.output);
  TEST_ASSERT_TRUE(analog_out_follow(f, 1088));
  TEST_ASSERT_EQUAL_UINT32(3960, f.output);
  TEST_ASSERT_TRUE(analog_out_follow(f, 1089));
  TEST_ASSERT_EQUAL_UINT32(4000, f.output);
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 10.0f, static_cast<float>(analog_out_output_volts(f)));
}

// A new value during a ramp continues from the current output (no jump back), at the same step times.
void test_analog_out_ramp_restart_mid_ramp()
{
  AnalogOut f;
  analog_out_set_ramp(f, 1000);
  analog_out_set_value(f, 10);
  analog_out_follow(f, 0);
  analog_out_follow(f, 110);
  TEST_ASSERT_EQUAL_UINT32(440, f.output);
  analog_out_set_value(f, 0);
  TEST_ASSERT_TRUE(analog_out_follow(f, 121));
  TEST_ASSERT_EQUAL_UINT32(400, f.output);
  TEST_ASSERT_TRUE(analog_out_follow(f, 1000));
  TEST_ASSERT_EQUAL_UINT32(0, f.output);
}

// The SETDACRAMP record is 16 bits: Ramp 655350 stays, 655360 wraps to 0 (a jump).
void test_analog_out_ramp_record_wraps()
{
  AnalogOut f;
  analog_out_set_ramp(f, 655350);
  analog_out_set_value(f, 1);
  TEST_ASSERT_EQUAL_UINT32(655350, f.module_ramp);
  analog_out_set_ramp(f, 655360);
  analog_out_set_value(f, 2);
  TEST_ASSERT_EQUAL_UINT32(0, f.module_ramp);
}

// DFM hub: first valid reading always gives a value record (last value 0x8000), then state 1; tenths truncated.
void test_hub_dfm_first_reading_and_truncation()
{
  HubSensor h;
  HubReport r = hub_reading(h, HubKind::DigitalInFm, 2137);
  TEST_ASSERT_TRUE(r.value_record);
  TEST_ASSERT_EQUAL_INT16(213, r.tenths);
  TEST_ASSERT_TRUE(r.state_record);
  TEST_ASSERT_EQUAL_UINT8(1, r.state);
  hub_reset(h, HubKind::DigitalInFm);
  TEST_ASSERT_EQUAL_INT16(-213, hub_reading(h, HubKind::DigitalInFm, -2137).tenths);
  hub_reset(h, HubKind::DigitalInFm);
  TEST_ASSERT_EQUAL_INT16(0, hub_reading(h, HubKind::DigitalInFm, -5).tenths);
}

// DFM hub: a move of 9 hundredths gives nothing, 10 gives a value record; the state record only on a change.
void test_hub_dfm_threshold()
{
  HubSensor h;
  hub_reading(h, HubKind::DigitalInFm, 2000);
  HubReport r = hub_reading(h, HubKind::DigitalInFm, 2009);
  TEST_ASSERT_FALSE(r.value_record);
  TEST_ASSERT_FALSE(r.state_record);
  r = hub_reading(h, HubKind::DigitalInFm, 2010);
  TEST_ASSERT_TRUE(r.value_record);
  TEST_ASSERT_EQUAL_INT16(201, r.tenths);
  r = hub_reading(h, HubKind::DigitalInFm, 2001);
  TEST_ASSERT_FALSE(r.value_record);
}

// DFM hub: 85.00 gives state 2 without a value; the return gives the value then state 1.
void test_hub_dfm_power_on_value()
{
  HubSensor h;
  hub_reading(h, HubKind::DigitalInFm, 2000);
  HubReport r = hub_reading(h, HubKind::DigitalInFm, kHubPowerOnHundredths);
  TEST_ASSERT_FALSE(r.value_record);
  TEST_ASSERT_TRUE(r.state_record);
  TEST_ASSERT_EQUAL_UINT8(2, r.state);
  r = hub_reading(h, HubKind::DigitalInFm, 2100);
  TEST_ASSERT_TRUE(r.value_record);
  TEST_ASSERT_TRUE(r.state_record);
  TEST_ASSERT_EQUAL_UINT8(1, r.state);
}

// Loss: state 0 once; the last value survives, so a return with the same value gives only state 1; a reset (CLU
// start) gives a value record again.
void test_hub_loss_keeps_last_value()
{
  HubSensor h;
  hub_reading(h, HubKind::DigitalInFm, 2000);
  HubReport r = hub_lost(h, HubKind::DigitalInFm);
  TEST_ASSERT_TRUE(r.state_record);
  TEST_ASSERT_EQUAL_UINT8(0, r.state);
  TEST_ASSERT_FALSE(hub_lost(h, HubKind::DigitalInFm).state_record);
  r = hub_reading(h, HubKind::DigitalInFm, 2000);
  TEST_ASSERT_FALSE(r.value_record);
  TEST_ASSERT_TRUE(r.state_record);
  hub_reset(h, HubKind::DigitalInFm);
  TEST_ASSERT_TRUE(hub_reading(h, HubKind::DigitalInFm, 2000).value_record);
}

// ANA hub: any change is reported (also 6 hundredths = 1/16 degree), 850 is sent with state 2, a first 0.0 is not
// sent (initial value 0), the initial state is 0 so a lost sensor from the start sends nothing.
void test_hub_analog_din_rules()
{
  HubSensor h;
  TEST_ASSERT_FALSE(hub_lost(h, HubKind::AnalogDin).state_record);
  HubReport r = hub_reading(h, HubKind::AnalogDin, 0);
  TEST_ASSERT_FALSE(r.value_record);
  TEST_ASSERT_TRUE(r.state_record);
  r = hub_reading(h, HubKind::AnalogDin, 6);
  TEST_ASSERT_TRUE(r.value_record);
  TEST_ASSERT_EQUAL_INT16(0, r.tenths);
  r = hub_reading(h, HubKind::AnalogDin, kHubPowerOnHundredths);
  TEST_ASSERT_TRUE(r.value_record);
  TEST_ASSERT_EQUAL_INT16(850, r.tenths);
  TEST_ASSERT_EQUAL_UINT8(2, r.state);
}

// accept_new_value sets HOLDVAL with the switch events (dump 299904, 299922, Z-830): SetValue(5) from 0 switches
// on, so HoldValue steps down to 4.0 V; SwitchOff from max switches off, so HoldValue steps up.
void test_analog_out_accept_sets_hold_direction()
{
  AnalogOut f;
  analog_out_set_value(f, 5);
  TEST_ASSERT_EQUAL_UINT32(1, f.hold_val);
  analog_out_hold(f, true, 1000);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 4.0, analog_out_volts(f));
  AnalogOut g;
  g.value = 4000;
  g.hold_val = 1;
  analog_out_switch(g, AoutSwitch::Off, 0, false, 0);
  TEST_ASSERT_EQUAL_UINT32(0, g.hold_val);
  analog_out_hold(g, true, 1000);
  TEST_ASSERT_EQUAL_UINT32(400, g.value);
  // A change that neither leaves nor reaches min / 0 keeps HOLDVAL.
  analog_out_set_value(g, 3);
  TEST_ASSERT_EQUAL_UINT32(0, g.hold_val);
}

// Runs every test of the value object field logic.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_analog_in_start_values);
  RUN_TEST(test_analog_in_first_report_rises_and_switches_on);
  RUN_TEST(test_analog_in_sensitivity_boundary);
  RUN_TEST(test_analog_in_range_events);
  RUN_TEST(test_analog_in_setters_and_percent);
  RUN_TEST(test_analog_out_set_value_events);
  RUN_TEST(test_analog_out_control_float_product);
  RUN_TEST(test_analog_out_clamps_out_of_range);
  RUN_TEST(test_analog_out_scaled_value);
  RUN_TEST(test_analog_out_min_max_bounds);
  RUN_TEST(test_analog_out_ramp_setter_sends_module_ramp);
  RUN_TEST(test_analog_out_hold_steps_up_to_max);
  RUN_TEST(test_analog_out_hold_step_from_ramp);
  RUN_TEST(test_analog_out_hold_end_events_and_direction);
  RUN_TEST(test_analog_out_hold_stops_ramp);
  RUN_TEST(test_analog_out_accept_sets_hold_direction);
  RUN_TEST(test_analog_out_switch_on_with_time);
  RUN_TEST(test_analog_out_switch_timer_boundary);
  RUN_TEST(test_analog_out_switch_off);
  RUN_TEST(test_analog_out_switch_toggles);
  RUN_TEST(test_analog_out_new_call_and_running_timer);
  RUN_TEST(test_analog_out_switch_ramp_argument);
  RUN_TEST(test_analog_out_ramp_zero_jumps);
  RUN_TEST(test_analog_out_ramp_period_and_step);
  RUN_TEST(test_analog_out_ramp_1000_full_scale_time);
  RUN_TEST(test_analog_out_ramp_restart_mid_ramp);
  RUN_TEST(test_analog_out_ramp_record_wraps);
  RUN_TEST(test_hub_dfm_first_reading_and_truncation);
  RUN_TEST(test_hub_dfm_threshold);
  RUN_TEST(test_hub_dfm_power_on_value);
  RUN_TEST(test_hub_loss_keeps_last_value);
  RUN_TEST(test_hub_analog_din_rules);
  RUN_TEST(test_one_wire_start_values);
  RUN_TEST(test_one_wire_reading_events);
  RUN_TEST(test_one_wire_out_of_range);
  RUN_TEST(test_one_wire_status);
  RUN_TEST(test_one_wire_threshold);
  return UNITY_END();
}

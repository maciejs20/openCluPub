// Purpose: native tests of the pure Thermostat decisions (fixed-point conversions, set point, Mode, heating with
// hysteresis, output events, heat-up step, `%v` text) and of the FanCoil and FanController state machines.
// Run: bash .claude/skills/openclu-coding/test.sh test_thermo_logic

#include "thermostat/fan_coil.h"
#include "thermostat/fan_controller.h"
#include "thermostat/thermo_logic.h"

#include <unity.h>

#include <cmath>
#include <cstring>
#include <limits>

using namespace clu_objects::thermostat;
namespace lg = clu_objects::thermostat::logic;

// Unity hook before each test.
void setUp()
{
}

// Unity hook after each test.
void tearDown()
{
}

// Set point conversions truncate like the CLU: PointValue with a double product (img 0xa4bce, __aeabi_dmul),
// Holiday and Hysteresis with a float product (vmul.f32 at 0xa525c and 0xa54ea), so 23.3 gives 23300 and 0.7
// gives 700 (the float product rounds up), while 0.0015 gives 1 (1.5 truncated).
void test_fixed_point_conversions()
{
  TEST_ASSERT_EQUAL_INT32(22900, lg::point_to_fixed(22.9));
  TEST_ASSERT_EQUAL_INT32(23300, lg::holiday_to_fixed(23.3));
  TEST_ASSERT_EQUAL_INT32(1, lg::holiday_to_fixed(0.0015));
  TEST_ASSERT_EQUAL_UINT32(700, lg::hysteresis_to_fixed(0.7));
  TEST_ASSERT_EQUAL_UINT32(1, lg::hysteresis_to_fixed(0.0015));
  TEST_ASSERT_EQUAL_UINT32(0, lg::hysteresis_to_fixed(-1.0));
  TEST_ASSERT_EQUAL_UINT16(64536, lg::heatup_to_fixed(-1.0));
  TEST_ASSERT_EQUAL_UINT16(1500, lg::heatup_to_fixed(1.5));
}

// float / double -> unsigned saturate like VCVT: negative and NaN 0, above the range the maximum.
void test_unsigned_conversions_saturate()
{
  TEST_ASSERT_EQUAL_UINT32(0, lg::float_to_u32(-3.0f));
  TEST_ASSERT_EQUAL_UINT32(0, lg::float_to_u32(std::numeric_limits<float>::quiet_NaN()));
  TEST_ASSERT_EQUAL_UINT32(4294967295u, lg::double_to_u32(1e12));
  TEST_ASSERT_EQUAL_UINT32(1, lg::double_to_u32(1.9));
  TEST_ASSERT_EQUAL_INT32(-2147483647 - 1, lg::double_to_i32(-1e12));
  TEST_ASSERT_EQUAL_INT32(0, lg::double_to_i32(std::numeric_limits<double>::quiet_NaN()));
}

// Current set point: NORMAL, the schedule only in AUTO with a Scheduler, heat-up added, HOLIDAY over all.
void test_current_set_point_rules()
{
  TEST_ASSERT_EQUAL_FLOAT(22.0f, lg::current_set_point(22000, 7000, 0, true, 18.5f, 0));
  TEST_ASSERT_EQUAL_FLOAT(22.0f, lg::current_set_point(22000, 7000, lg::kFlagAuto, false, 18.5f, 0));
  TEST_ASSERT_EQUAL_FLOAT(18.5f, lg::current_set_point(22000, 7000, lg::kFlagAuto, true, 18.5f, 0));
  TEST_ASSERT_EQUAL_FLOAT(20.0f, lg::current_set_point(22000, 7000, lg::kFlagAuto, true, 18.5f, 1500));
  const std::uint8_t both = lg::kFlagHoliday | lg::kFlagAuto;
  TEST_ASSERT_EQUAL_FLOAT(7.0f, lg::current_set_point(22000, 7000, both, true, 18.5f, 1500));
  TEST_ASSERT_EQUAL_FLOAT(static_cast<float>(22.0 + 64.536), lg::current_set_point(22000, 7000, 0, false, 0, 64536));
}

// Mode get priority: heat-up > holiday > auto > manual.
void test_mode_priority()
{
  TEST_ASSERT_EQUAL_INT(0, lg::mode_of(0, 0));
  TEST_ASSERT_EQUAL_INT(2, lg::mode_of(lg::kFlagAuto, 0));
  TEST_ASSERT_EQUAL_INT(1, lg::mode_of(lg::kFlagAuto | lg::kFlagHoliday, 0));
  TEST_ASSERT_EQUAL_INT(3, lg::mode_of(lg::kFlagHoliday, 1));
}

// Binary heating switches strictly beyond sp +/- h/2.
void test_heating_binary_thresholds()
{
  TEST_ASSERT_EQUAL_FLOAT(1.0f, lg::heating(true, false, 23.0f, 22.0f, 2000));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, lg::heating(true, false, 23.01f, 22.0f, 2000));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, lg::heating(false, false, 21.0f, 22.0f, 2000));
  TEST_ASSERT_EQUAL_FLOAT(1.0f, lg::heating(false, false, 20.99f, 22.0f, 2000));
}

// Analogue heating ramps over h/2: 0.25 above sp with h 1.0 gives 0.5, 0.5 above gives 0; h 0 gives 1 / 0.
void test_heating_analog_ramp_half_hysteresis()
{
  TEST_ASSERT_EQUAL_FLOAT(0.5f, lg::heating(true, true, 22.25f, 22.0f, 1000));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, lg::heating(true, true, 22.5f, 22.0f, 1000));
  TEST_ASSERT_EQUAL_FLOAT(1.0f, lg::heating(true, true, 21.0f, 22.0f, 1000));
  TEST_ASSERT_EQUAL_FLOAT(0.5f, lg::heating(false, true, 21.75f, 22.0f, 1000));
  TEST_ASSERT_EQUAL_FLOAT(1.0f, lg::heating(false, true, 21.9f, 22.0f, 0));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, lg::heating(true, true, 22.1f, 22.0f, 0));
}

// interpret: skip_hyst uses hysteresis 0 once; the phase ends at 0 / 1; cooling is 1 - heating.
void test_interpret_phases_skip_and_cooling()
{
  bool before = true;
  bool skip = true;
  // With skip the threshold is sp itself: 22.5 > 22 switches off at once although h/2 = 1.
  TEST_ASSERT_EQUAL_FLOAT(0.0f, lg::interpret(before, skip, false, false, 22.5f, 22.0f, 2000));
  TEST_ASSERT_FALSE(before);
  TEST_ASSERT_FALSE(skip);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, lg::interpret(before, skip, false, false, 21.5f, 22.0f, 2000));
  TEST_ASSERT_EQUAL_FLOAT(1.0f, lg::interpret(before, skip, false, false, 20.5f, 22.0f, 2000));
  TEST_ASSERT_TRUE(before);
  // Cooling: heating 1 below sp becomes 0; the phase follows the heating output.
  TEST_ASSERT_EQUAL_FLOAT(0.0f, lg::interpret(before, skip, false, true, 20.5f, 22.0f, 2000));
  TEST_ASSERT_TRUE(before);
  TEST_ASSERT_EQUAL_FLOAT(1.0f, lg::interpret(before, skip, false, true, 23.5f, 22.0f, 2000));
  TEST_ASSERT_FALSE(before);
}

// Output events: rise from 0 on, fall to 0 off, 0.3 -> 0.5 nothing, off_event_on_init off unless it rises.
void test_output_events()
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(lg::OutEvent::On), static_cast<int>(lg::output_event(1.0f, 0, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(lg::OutEvent::Off), static_cast<int>(lg::output_event(0.0f, 1000, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(lg::OutEvent::None), static_cast<int>(lg::output_event(0.5f, 300, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(lg::OutEvent::None), static_cast<int>(lg::output_event(0.0f, 0, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(lg::OutEvent::Off), static_cast<int>(lg::output_event(0.0f, 0, true)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(lg::OutEvent::Off), static_cast<int>(lg::output_event(0.7f, 500, true)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(lg::OutEvent::On), static_cast<int>(lg::output_event(0.7f, 0, true)));
}

// Heat-up step: minutes count down; at 0 the value is cleared and the step asks for a notify (every period).
void test_heatup_step()
{
  std::uint16_t value = 1500;
  std::uint16_t minutes = 1;
  TEST_ASSERT_FALSE(lg::heatup_step(value, minutes));
  TEST_ASSERT_EQUAL_UINT16(0, minutes);
  TEST_ASSERT_EQUAL_UINT16(1500, value);
  TEST_ASSERT_TRUE(lg::heatup_step(value, minutes));
  TEST_ASSERT_EQUAL_UINT16(0, value);
  TEST_ASSERT_TRUE(lg::heatup_step(value, minutes));
}

// ReadableResult of a float: "1", "0", "0.35", "0.50"; find_v finds the first "%v".
void test_readable_float_and_find_v()
{
  char out[32];
  lg::readable_float(1.0f, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("1", out);
  lg::readable_float(0.0f, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  lg::readable_float(0.35f, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0.35", out);
  lg::readable_float(0.5f, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0.50", out);
  const char *text = "DOU:set(0, %v) X = %v";
  TEST_ASSERT_EQUAL_PTR(text + 11, lg::find_v(text));
  TEST_ASSERT_NULL(lg::find_v("no mark"));
}

// FanCoil mode OFF (default): control acts only while on; may-be-on follows the state; fans never wanted.
void test_fan_coil_off_mode()
{
  FanCoil coil;
  fan_coil_control_on(coil);
  TEST_ASSERT_EQUAL_UINT8(0, coil.state);
  TEST_ASSERT_TRUE(fan_coil_may_be_off(coil));
  fan_coil_set_on_off(coil, true);
  TEST_ASSERT_EQUAL_UINT8(1, coil.state);
  TEST_ASSERT_TRUE(fan_coil_may_be_on(coil));
  fan_coil_control_off(coil);
  TEST_ASSERT_EQUAL_UINT8(0, coil.state);
  TEST_ASSERT_TRUE(fan_coil_may_be_off(coil));
  TEST_ASSERT_FALSE(fan_coil_fan_wanted(coil));
}

// FanCoil mode ON: start state 0 arms T4; the first kick goes to state 4 (T12 = protect on, next 5); T12 out
// gives state 5.
void test_fan_coil_on_mode_first_kick()
{
  FanCoil coil;
  coil.lead = 3000;
  coil.protect_on = 2000;
  fan_coil_set_mode(coil, 2);
  TEST_ASSERT_EQUAL_UINT8(2, coil.mode);
  TEST_ASSERT_EQUAL_UINT32(3000, coil.t4);
  TEST_ASSERT_EQUAL_UINT8(1, coil.next);
  fan_coil_kick(coil, 1000);
  TEST_ASSERT_EQUAL_UINT8(4, coil.state);
  TEST_ASSERT_EQUAL_UINT8(5, coil.next);
  TEST_ASSERT_EQUAL_UINT32(1000, coil.t12);
  TEST_ASSERT_EQUAL_UINT32(2000, coil.t4);
  fan_coil_kick(coil, 2000);
  TEST_ASSERT_EQUAL_UINT8(5, coil.state);
  TEST_ASSERT_TRUE(fan_coil_may_be_off(coil));
  TEST_ASSERT_FALSE(fan_coil_may_be_on(coil));
}

// FanCoil mode AUTO: control-on from 0 arms T4 with next 3; T4 out enters 3 (T12 = protect off, next 4).
void test_fan_coil_auto_mode_control_on()
{
  FanCoil coil;
  coil.lead = 500;
  coil.protect_off = 700;
  fan_coil_set_mode(coil, 1);
  fan_coil_set_on_off(coil, true);
  coil.first_kick_done = true;
  fan_coil_control_on(coil);
  TEST_ASSERT_EQUAL_UINT8(1, coil.state);
  TEST_ASSERT_EQUAL_UINT8(3, coil.next);
  TEST_ASSERT_TRUE(fan_coil_fan_wanted(coil));
  fan_coil_kick(coil, 500);
  TEST_ASSERT_EQUAL_UINT8(3, coil.state);
  TEST_ASSERT_EQUAL_UINT32(700, coil.t12);
  TEST_ASSERT_EQUAL_UINT8(4, coil.next);
}

// FanCoil FanMode above 4 is ignored; on/off acts only on a change.
void test_fan_coil_mode_above_4_ignored()
{
  FanCoil coil;
  fan_coil_set_mode(coil, 5);
  TEST_ASSERT_EQUAL_UINT8(0, coil.mode);
  fan_coil_set_on_off(coil, false);
  TEST_ASSERT_FALSE(coil.value);
}

// FanController speed changes fall back through missing fans; the same speed answers 1.
void test_fan_controller_process_speed_fallback()
{
  FanController fc;
  FanCalls calls;
  TEST_ASSERT_EQUAL_INT(1, fan_process_speed(fc, 0, calls));
  TEST_ASSERT_EQUAL_INT(0, fan_process_speed(fc, 1, calls));
  TEST_ASSERT_EQUAL_UINT8(0, fc.speed);
  fan_set_present(fc, 0);
  TEST_ASSERT_EQUAL_INT(0, fan_process_speed(fc, 3, calls));
  TEST_ASSERT_EQUAL_UINT8(1, fc.speed);
  TEST_ASSERT_EQUAL_INT(1, calls.count);
  TEST_ASSERT_TRUE(calls.calls[0].on);
  TEST_ASSERT_FALSE(calls.calls[0].force);
}

// FanController AUTO: distance below medium LOW, above medium + hh MEDIUM; manual uses the FanMode speed; off-update.
void test_fan_controller_update_auto_manual_off()
{
  FanController fc;
  fan_set_present(fc, 0);
  fan_set_present(fc, 1);
  fan_set_present(fc, 2);
  fan_set_high(fc, 4.0f);
  // Heating (direction 0, as a recalculation without CTRL_DIR sets it): the distance counts below the target.
  fc.direction = false;
  fc.target = 22.0f;
  FanCalls calls;
  TEST_ASSERT_EQUAL_INT(0, fan_update(fc, 21.0f, calls));
  TEST_ASSERT_EQUAL_UINT8(1, fc.speed);
  TEST_ASSERT_EQUAL_INT(0, fan_update(fc, 19.0f, calls));
  TEST_ASSERT_EQUAL_UINT8(2, fc.speed);
  // Above the target on heating: LOW and resend.
  TEST_ASSERT_EQUAL_INT(1, fan_update(fc, 23.0f, calls));
  TEST_ASSERT_EQUAL_UINT8(1, fc.speed);
  fan_set_mode(fc, 4, calls);
  TEST_ASSERT_EQUAL_INT(1, fan_update(fc, 21.9f, calls));
  TEST_ASSERT_EQUAL_UINT8(3, fc.speed);
  TEST_ASSERT_EQUAL_INT(0, fan_off_update(fc, calls));
  fan_set_mode(fc, 1, calls);
  TEST_ASSERT_EQUAL_INT(0, fan_off_update(fc, calls));
  TEST_ASSERT_EQUAL_UINT8(0, fc.speed);
  TEST_ASSERT_EQUAL_INT(1, fan_off_update(fc, calls));
}

// Delta setters keep medium <= high and ignore negatives; off/on returns to the earlier state; resend forces.
void test_fan_controller_setters_on_off_resend()
{
  FanController fc;
  fan_set_high(fc, 1.0f);
  TEST_ASSERT_EQUAL_FLOAT(1.0f, fc.medium);
  fan_set_medium(fc, 3.0f);
  TEST_ASSERT_EQUAL_FLOAT(3.0f, fc.high);
  fan_set_hysteresis(fc, -1.0f);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, fc.hyst);
  FanCalls calls;
  fan_set_mode(fc, 2, calls);
  fan_set_on_off(fc, false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FanState::Off), static_cast<int>(fc.state));
  fan_set_on_off(fc, true);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FanState::Manual), static_cast<int>(fc.state));
  fan_set_present(fc, 0);
  fan_resend(fc, calls);
  TEST_ASSERT_EQUAL_INT(1, calls.count);
  TEST_ASSERT_TRUE(calls.calls[0].force);
  TEST_ASSERT_FALSE(calls.calls[0].on);
}

// Unity test runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_fixed_point_conversions);
  RUN_TEST(test_unsigned_conversions_saturate);
  RUN_TEST(test_current_set_point_rules);
  RUN_TEST(test_mode_priority);
  RUN_TEST(test_heating_binary_thresholds);
  RUN_TEST(test_heating_analog_ramp_half_hysteresis);
  RUN_TEST(test_interpret_phases_skip_and_cooling);
  RUN_TEST(test_output_events);
  RUN_TEST(test_heatup_step);
  RUN_TEST(test_readable_float_and_find_v);
  RUN_TEST(test_fan_coil_off_mode);
  RUN_TEST(test_fan_coil_on_mode_first_kick);
  RUN_TEST(test_fan_coil_auto_mode_control_on);
  RUN_TEST(test_fan_coil_mode_above_4_ignored);
  RUN_TEST(test_fan_controller_process_speed_fallback);
  RUN_TEST(test_fan_controller_update_auto_manual_off);
  RUN_TEST(test_fan_controller_setters_on_off_resend);
  return UNITY_END();
}

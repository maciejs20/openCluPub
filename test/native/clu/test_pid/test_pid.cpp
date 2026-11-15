// Purpose: native tests of the PIDcontroller (class 14): the model of pid_core (stage 1 to 2 by four samples and by
// TIMEPOS 600, the stage-2 end formulas at their boundaries, the duty cycle over one period, Kaczmarz error paths,
// the PID anti-windup window, the TIMEPOS wrap) and the Lua plugin (codes 100/101/102/201/202, the Mode bits, Stop
// events on every call, Pause, DutyCycle, float getters, a nil Source as a Lua error, the pool of 64).
// Run: bash .claude/skills/openclu-coding/test.sh test_pid

#include "pid/pid_core.h"
#include "../../support/vm_fixture.h"

#include <unity.h>

#include <string>

namespace
{

namespace pid = clu_objects::pid;
using test_support::fixture_eval;
using test_support::fixture_load;

// Number of `e` in `ev`.
int count(const pid::Events &ev, std::uint8_t e)
{
  int n = 0;
  for (std::uint8_t i = 0; i < ev.n; ++i)
  {
    n += ev.ev[i] == e ? 1 : 0;
  }
  return n;
}

// A running controller in mode `mode`.
pid::Pid running(std::uint8_t mode)
{
  pid::Pid p;
  p.flags = static_cast<std::uint8_t>((mode << 4) | pid::kRunning);
  return p;
}

} // namespace

// Unity hook: the RTC starts at 0.
void setUp()
{
  test_support::fixture_uptime() = 0;
}

// Unity hook after each test.
void tearDown()
{
}

// Defaults of Create / Init: State 0, Mode 2, stage 1, duty 500, switch time 600.
void test_defaults()
{
  const pid::Pid p;
  TEST_ASSERT_EQUAL_UINT8(0, pid::state_of(p));
  TEST_ASSERT_EQUAL_UINT8(2, pid::mode_of(p));
  TEST_ASSERT_EQUAL_UINT8(1, p.modelling);
  TEST_ASSERT_EQUAL_INT32(500, p.dutycycle);
  TEST_ASSERT_EQUAL_UINT32(600, p.switchtime);
  TEST_ASSERT_EQUAL_INT32(20000, p.u);
}

// Stage 1 ends after four samples: noise level, stage 2, output 1 with OnChange and OnOutOn.
void test_stage1_by_four_samples()
{
  pid::Pid p = running(pid::kModePid);
  pid::Events ev;
  pid::source(p, 20.0, ev);
  pid::source(p, 20.5, ev);
  pid::source(p, 19.5, ev);
  TEST_ASSERT_EQUAL_UINT8(1, p.modelling);
  pid::source(p, 20.0, ev);
  TEST_ASSERT_EQUAL_UINT8(2, p.modelling);
  TEST_ASSERT_EQUAL_UINT8(1, p.outvalue);
  TEST_ASSERT_EQUAL_FLOAT(1.0f, p.noise_lvl);
  TEST_ASSERT_EQUAL_INT(1, count(ev, pid::kEvOutOn));
  TEST_ASSERT_EQUAL_FLOAT(0.5f, p.ds);
}

// Stage 1 ends by the timer at TIMEPOS 600 without samples; Source does nothing while stopped.
void test_stage1_by_timepos()
{
  pid::Pid p = running(pid::kModePid);
  pid::Events ev;
  for (int i = 0; i < 600; ++i)
  {
    pid::timer_step(p, ev);
  }
  TEST_ASSERT_EQUAL_UINT8(1, p.modelling);
  pid::timer_step(p, ev);
  TEST_ASSERT_EQUAL_UINT8(2, p.modelling);
  TEST_ASSERT_EQUAL_UINT32(600, p.stage2_start);
  pid::Pid stopped;
  pid::source(stopped, 5.0, ev);
  TEST_ASSERT_EQUAL_UINT16(0, stopped.count_s);
}

// Stage-2 end after more than 20 samples once y > base + 10 * ds: dt 7000 > 6000 -> max_st 3000, stage 0.
void test_stage2_end_long_step()
{
  pid::Pid p = running(pid::kModePid);
  p.modelling = 2;
  p.count_s = 4;
  p.base_s = 10.0f;
  p.y_1 = 10.0f;
  p.y = 10.0f;
  p.ds = 0.1f;
  p.stage2_start = 0;
  pid::Events ev;
  for (int i = 1; i <= 21; ++i)
  {
    p.timepos = static_cast<std::uint32_t>(i * 21);
    pid::source(p, 10.0, ev);
  }
  TEST_ASSERT_EQUAL_UINT8(2, p.modelling);
  p.timepos = 7000;
  pid::source(p, 12.0, ev);
  TEST_ASSERT_EQUAL_UINT8(0, p.modelling);
  TEST_ASSERT_EQUAL_UINT32(3000, p.max_st);
  TEST_ASSERT_EQUAL_UINT32(0, p.timepos);
  TEST_ASSERT_EQUAL_UINT16(1, p.count_s);
  TEST_ASSERT_EQUAL_FLOAT(1000.0f, p.skaler);
}

// Stage-2 end with dt >> 1 <= 20: max_st 3000 and SWITCHTIME the middle; average interval 0 -> min_st 20; dt 6000
// -> max_st dt >> 1 = 3000.
void test_stage2_end_short_step_boundaries()
{
  pid::Pid p = running(pid::kModePid);
  p.modelling = 2;
  p.count_s = 4;
  p.base_s = 1.0f;
  p.ds = 0.01f;
  p.intrv_c = 21;
  p.intrv_sum = 22 * 30;
  p.stage2_start = 100;
  p.timepos = 141;
  p.last_update = 141;
  pid::Events ev;
  pid::source(p, 5.0, ev);
  TEST_ASSERT_EQUAL_UINT32(30, p.min_st);
  TEST_ASSERT_EQUAL_UINT32(3000, p.max_st);
  TEST_ASSERT_EQUAL_UINT32((30 + 3000) >> 1, p.switchtime);
  pid::Pid q = running(pid::kModePid);
  q.modelling = 2;
  q.count_s = 4;
  q.base_s = 1.0f;
  q.ds = 0.01f;
  q.intrv_c = 21;
  q.intrv_sum = 0;
  q.stage2_start = 0;
  q.timepos = 6000;
  q.last_update = 6000;
  pid::source(q, 5.0, ev);
  TEST_ASSERT_EQUAL_UINT32(20, q.min_st);
  TEST_ASSERT_EQUAL_UINT32(3000, q.max_st);
}

// Control: duty cycle 300 per mille of switch time 100 -> on for 30 steps of every 100 with OnOutOn / OnOutOff.
void test_control_duty_cycle()
{
  pid::Pid p = running(7);
  p.modelling = 0;
  p.switchtime = 100;
  p.u = 3000;
  pid::Events ev;
  int on_steps = 0;
  for (int i = 0; i < 100; ++i)
  {
    pid::timer_step(p, ev);
    on_steps += p.outvalue;
  }
  TEST_ASSERT_EQUAL_INT32(300, p.dutycycle);
  TEST_ASSERT_EQUAL_INT(30, on_steps);
  TEST_ASSERT_EQUAL_INT(1, count(ev, pid::kEvOutOn));
  TEST_ASSERT_EQUAL_INT(1, count(ev, pid::kEvOutOff));
}

// Kaczmarz: b becoming non-positive is an error and stops the controller at the period start.
void test_kaczmarz_error_stops()
{
  pid::Pid p = running(pid::kModeKaczmarz);
  p.b = -1.0f;
  p.autotune = false;
  TEST_ASSERT_TRUE(pid::kaczmarz(p));
  p.autotune = true;
  p.y = 0.0f;
  p.y_1 = 0.0f;
  p.u = 0;
  p.alpha = 0.0f;
  TEST_ASSERT_FALSE(pid::kaczmarz(p));
  pid::Pid q = running(pid::kModeKaczmarz);
  q.modelling = 0;
  q.switchtime = 100;
  q.b = -5.0f;
  pid::Events ev;
  pid::timer_step(q, ev);
  TEST_ASSERT_EQUAL_UINT8(pid::kStopped, pid::state_of(q));
}

// PID: the integral takes the old error only inside -2000..12000; output clamped to 0..10000.
void test_pid_windup_window()
{
  pid::Pid p = running(pid::kModePid);
  p.r = 1.0f;
  p.y = 0.0f;
  p.err = 0.5f;
  pid::pid_step(p);
  TEST_ASSERT_EQUAL_FLOAT(0.5f, p.i_err);
  TEST_ASSERT_EQUAL_INT32(3500, p.u);
  pid::Pid q = running(pid::kModePid);
  q.r = 10.0f;
  q.err = 1.0f;
  pid::pid_step(q);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, q.i_err);
  TEST_ASSERT_EQUAL_INT32(10000, q.u);
}

// TIMEPOS wraps at 0xFFFFFFFE with LAST_UPDATE.
void test_timepos_wrap()
{
  pid::Pid p = running(pid::kModePid);
  p.modelling = 2;
  p.outvalue = 1;
  p.timepos = 0xFFFFFFFDu;
  p.last_update = 5;
  pid::Events ev;
  pid::timer_step(p, ev);
  TEST_ASSERT_EQUAL_UINT32(0, p.timepos);
  TEST_ASSERT_EQUAL_UINT32(0, p.last_update);
}

// Plugin: codes of SwitchTime, Kp, A; Mode bits; float getters; DutyCycle and Pause.
void test_plugin_codes_and_getters()
{
  fixture_load("PID = OBJECT:new(14, \"PID1\")\n");
  TEST_ASSERT_EQUAL_STRING("100", fixture_eval("PID:set(6, 30)").c_str());
  TEST_ASSERT_EQUAL_STRING("201", fixture_eval("PID:set(3, 0.5)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PID:set(10, 0.5)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PID:set(9, 17.9)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("PID:get(9)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PID:set(3, 0.5)").c_str());
  TEST_ASSERT_EQUAL_STRING("201", fixture_eval("PID:set(10, 0.5)").c_str());
  TEST_ASSERT_EQUAL_STRING("float", fixture_eval("math.type(PID:get(3))").c_str());
  TEST_ASSERT_EQUAL_STRING("float", fixture_eval("math.type(PID:get(2))").c_str());
  TEST_ASSERT_EQUAL_STRING("60", fixture_eval("PID:get(6)").c_str());
  TEST_ASSERT_EQUAL_STRING("500", fixture_eval("PID:get(12)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PID:set(12, 7)").c_str());
}

// Plugin: Stop raises OnStop and OnOutOff on every call; Pause (method 3) OnOutOff without OnStop; a nil Source is a
// Lua error (N-3).
void test_plugin_stop_pause_and_nil_source()
{
  fixture_load("PID = OBJECT:new(14, \"PID1\")\n"
               "st, off = 0, 0\n"
               "PID:add_event(2, function() st = st + 1 end)\n"
               "PID:add_event(5, function() off = off + 1 end)\n");
  fixture_eval("PID:execute(2)");
  fixture_eval("PID:execute(2)");
  fixture_eval("PID:execute(3)");
  TEST_ASSERT_EQUAL_STRING("2", fixture_eval("st").c_str());
  TEST_ASSERT_EQUAL_STRING("3", fixture_eval("off").c_str());
  TEST_ASSERT_TRUE(test_support::fixture_error("PID:execute(0, nil)"));
  fixture_eval("PID:execute(1)");
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("PID:get(1)").c_str());
}

// Pool of 64: the 65th OBJECT:new(14) is nil.
void test_plugin_pool_of_64()
{
  std::string om;
  for (int i = 1; i <= 65; ++i)
  {
    om += "C" + std::to_string(i) + " = OBJECT:new(14, \"PID" + std::to_string(i) + "\")\n";
  }
  fixture_load(om);
  TEST_ASSERT_EQUAL_STRING("true", fixture_eval("C65 == nil and C64 ~= nil").c_str());
}

// Kp and A refusals come before the argument is read (ann:129717-129935, Z-836); in the matching mode a bad
// argument is a Lua error; Mode converts with d2uiz.
void test_plugin_refusal_before_argument_and_mode_d2uiz()
{
  fixture_load("PID = OBJECT:new(14, \"PID2\")\n");
  // Kaczmarz (default mode 2): Kp refused with 201 without reading "abc".
  TEST_ASSERT_EQUAL_STRING("201", fixture_eval("PID:set(3, \"abc\")").c_str());
  TEST_ASSERT_TRUE(test_support::fixture_error("PID:set(10, \"x\")"));
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PID:set(9, 1)").c_str());
  TEST_ASSERT_TRUE(test_support::fixture_error("PID:set(3, \"abc\")"));
  TEST_ASSERT_EQUAL_STRING("201", fixture_eval("PID:set(10, \"x\")").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PID:set(9, -1)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("PID:get(9)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PID:set(9, 2147483648)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("PID:get(9)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PID:set(9, 2)").c_str());
  TEST_ASSERT_EQUAL_STRING("2", fixture_eval("PID:get(9)").c_str());
}

// The refusal codes of the pure model: A/B in Kaczmarz mode before identification 202, in PID mode 201.
void test_model_and_gain_refusal_codes()
{
  pid::Pid k = running(pid::kModeKaczmarz);
  k.modelling = 0;
  TEST_ASSERT_EQUAL_INT(pid::kCodeNotModelled, pid::model_refusal(k));
  TEST_ASSERT_EQUAL_INT(pid::kCodeWrongMode, pid::gain_refusal(k));
  k.modelling = 1;
  TEST_ASSERT_EQUAL_INT(0, pid::model_refusal(k));
  pid::Pid q = running(pid::kModePid);
  TEST_ASSERT_EQUAL_INT(pid::kCodeWrongMode, pid::model_refusal(q));
  TEST_ASSERT_EQUAL_INT(0, pid::gain_refusal(q));
  // The setters return the same codes and store nothing.
  pid::Events ev;
  float kp = 0.5f;
  TEST_ASSERT_EQUAL_INT(pid::kCodeWrongMode, pid::set_gain(k, kp, 2.0, ev));
  TEST_ASSERT_EQUAL_FLOAT(0.5f, kp);
  TEST_ASSERT_EQUAL_INT(pid::kCodeWrongMode, pid::set_model(q, kp, 2.0, ev));
  TEST_ASSERT_EQUAL_UINT8(0, ev.n);
}

// The x10000 product in single precision (dump 0xa443c-0xa4460): kp 1, err 0.0002f -> u 2 (double gave 1); 0.0004f
// -> 4.
void test_pid_step_single_precision_product()
{
  pid::Pid p = running(pid::kModePid);
  p.kp = 1.0f;
  p.ki = 0.0f;
  p.kd = 0.0f;
  p.r = 0.0002f;
  pid::pid_step(p);
  TEST_ASSERT_EQUAL_INT32(2, p.u);
  pid::Pid q = running(pid::kModePid);
  q.kp = 1.0f;
  q.ki = 0.0f;
  q.kd = 0.0f;
  q.r = 0.0004f;
  pid::pid_step(q);
  TEST_ASSERT_EQUAL_INT32(4, q.u);
}

// Unity test runner.
int main()
{
  if (!test_support::fixture_open())
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_plugin_refusal_before_argument_and_mode_d2uiz);
  RUN_TEST(test_model_and_gain_refusal_codes);
  RUN_TEST(test_pid_step_single_precision_product);
  RUN_TEST(test_defaults);
  RUN_TEST(test_stage1_by_four_samples);
  RUN_TEST(test_stage1_by_timepos);
  RUN_TEST(test_stage2_end_long_step);
  RUN_TEST(test_stage2_end_short_step_boundaries);
  RUN_TEST(test_control_duty_cycle);
  RUN_TEST(test_kaczmarz_error_stops);
  RUN_TEST(test_pid_windup_window);
  RUN_TEST(test_timepos_wrap);
  RUN_TEST(test_plugin_codes_and_getters);
  RUN_TEST(test_plugin_stop_pause_and_nil_source);
  RUN_TEST(test_plugin_pool_of_64);
  return UNITY_END();
}

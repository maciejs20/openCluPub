// Purpose: native tests of Statistics / StatisticsPulse (classes 47 / 48): the measurement context (defaults refuse
// every value, the state and type combinations of feed, the binary clamp, the meter that only rises, the StatisticState
// side effects with the unit of the state) and the Lua plugin (Value only with a state and a type, OnValueChange,
// TriggerPulse on every call, the pulse Value, the shared tables and pool of 64).
// Run: bash .claude/skills/openclu-coding/test.sh test_statistics

#include "statistics/measure.h"
#include "../../support/vm_fixture.h"

#include <unity.h>

#include <string>

namespace
{

namespace st = clu_objects::statistics;
using test_support::fixture_eval;
using test_support::fixture_load;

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

// Defaults: state 0 and type 21 refuse; state 1 with type 21 still refuses.
void test_measure_defaults_refuse()
{
  st::Measure m;
  TEST_ASSERT_FALSE(st::feed(m, 5.0f, 5.0f, nullptr, 0));
  st::set_state(m, 4);
  TEST_ASSERT_FALSE(st::feed(m, 5.0f, 5.0f, nullptr, 0));
  st::set_type(m, 4, 3);
  TEST_ASSERT_TRUE(st::feed(m, 5.0f, 5.0f, nullptr, 0));
  TEST_ASSERT_EQUAL_UINT16(1, m.count);
}

// StatisticState: the low byte, 0..10 stored; the unit of the state; types 1, 9, 10 fixed to 10, 18, 19.
void test_measure_state_side_effects()
{
  st::Measure m;
  st::set_state(m, 5);
  TEST_ASSERT_EQUAL_UINT8(5, m.state);
  TEST_ASSERT_EQUAL_UINT8(2, m.unit);
  TEST_ASSERT_EQUAL_UINT8(10, m.type[1]);
  TEST_ASSERT_EQUAL_UINT8(18, m.type[9]);
  TEST_ASSERT_EQUAL_UINT8(19, m.type[10]);
  st::set_state(m, 11);
  TEST_ASSERT_EQUAL_UINT8(5, m.state);
  st::set_state(m, 259);
  TEST_ASSERT_EQUAL_UINT8(3, m.state);
  TEST_ASSERT_EQUAL_UINT8(2, m.unit);
}

// Binary type 10 (state 1): negative -> 0.0, at 1.0000001 and above -> 1.0, written back.
void test_measure_binary_clamp()
{
  st::Measure m;
  st::set_state(m, 1);
  float out = -3.0f;
  TEST_ASSERT_TRUE(st::feed(m, -3.0f, -3.0f, &out, 0));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, out);
  out = 2.0f;
  st::feed(m, 2.0f, 2.0f, &out, 1000);
  TEST_ASSERT_EQUAL_FLOAT(1.0f, out);
  out = 1.0f;
  st::feed(m, 1.0f, 1.0f, &out, 2000);
  TEST_ASSERT_EQUAL_FLOAT(1.0f, out);
}

// Meter type 11: the first value, then only a higher one.
void test_measure_meter_rises()
{
  st::Measure m;
  st::set_state(m, 5);
  st::set_type(m, 5, 11);
  TEST_ASSERT_TRUE(st::feed(m, 10.0f, 10.0f, nullptr, 0));
  TEST_ASSERT_FALSE(st::feed(m, 9.0f, 9.0f, nullptr, 0));
  TEST_ASSERT_FALSE(st::feed(m, 10.0f, 10.0f, nullptr, 0));
  TEST_ASSERT_TRUE(st::feed(m, 11.0f, 11.0f, nullptr, 0));
}

// Pulse path (state 2, type 16): a value of at least 1.0 counts; the pulse Value is count x load.
void test_measure_pulse_value()
{
  st::Measure m;
  st::set_state(m, 2);
  TEST_ASSERT_FALSE(st::feed(m, 1.0f, 0.0f, nullptr, 0));
  st::set_type(m, 2, 16);
  st::set_load(m, 2.5f);
  TEST_ASSERT_TRUE(st::feed(m, 1.0f, 0.0f, nullptr, 0));
  TEST_ASSERT_TRUE(st::feed(m, 0.5f, 0.0f, nullptr, 0));
  TEST_ASSERT_EQUAL_FLOAT(2.5f, st::pulse_value(m));
  st::set_load(m, -1.0f);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, m.load);
}

// Plugin: Value is ignored until StatisticState and a type are set (N-7); then OnValueChange on a change only.
void test_plugin_value_needs_state()
{
  fixture_load("STA = OBJECT:new(47, \"STA1\")\n"
               "ch = 0\nSTA:add_event(0, function() ch = ch + 1 end)\n");
  fixture_eval("STA:set(0, 12.5)");
  TEST_ASSERT_EQUAL_STRING("0.0", fixture_eval("tostring(STA:get(0))").c_str());
  TEST_ASSERT_EQUAL_STRING("21.0", fixture_eval("tostring(STA:get(4))").c_str());
  fixture_eval("STA:set(1, 4)");
  fixture_eval("STA:set(4, 3)");
  TEST_ASSERT_EQUAL_STRING("3.0", fixture_eval("tostring(STA:get(5))").c_str());
  fixture_eval("STA:set(0, 12.5)");
  fixture_eval("STA:set(0, 12.5)");
  fixture_eval("STA:set(0, 'x')");
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("ch").c_str());
  TEST_ASSERT_EQUAL_STRING("12.5", fixture_eval("tostring(STA:get(0))").c_str());
}

// Plugin: TriggerPulse raises OnPulseTriggered on every call; StatisticsPulse Value counts pulses x Load in state 2.
void test_plugin_trigger_pulse()
{
  fixture_load("STP = OBJECT:new(48, \"STP1\")\n"
               "tp = 0\nSTP:add_event(1, function() tp = tp + 1 end)\n"
               "STP:set(1, 2)\nSTP:set(3, 17)\nSTP:set(2, 4)\n");
  fixture_eval("STP:execute(0)");
  fixture_eval("STP:execute(0)");
  TEST_ASSERT_EQUAL_STRING("2", fixture_eval("tp").c_str());
  TEST_ASSERT_EQUAL_STRING("8.0", fixture_eval("tostring(STP:get(10))").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("STP:set(10, 3)").c_str());
}

// Pool of 64 shared by classes 47 and 48.
void test_plugin_shared_pool()
{
  std::string om;
  for (int i = 1; i <= 64; ++i)
  {
    om += "S" + std::to_string(i) + " = OBJECT:new(" + (i % 2 == 0 ? "47" : "48") + ", \"ST" + std::to_string(i) +
          "\")\n";
  }
  om += "S65 = OBJECT:new(47, \"ST65\")\n";
  fixture_load(om);
  TEST_ASSERT_EQUAL_STRING("true", fixture_eval("S65 == nil and S64 ~= nil").c_str());
}

// Unity test runner.
int main()
{
  if (!test_support::fixture_open())
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_measure_defaults_refuse);
  RUN_TEST(test_measure_state_side_effects);
  RUN_TEST(test_measure_binary_clamp);
  RUN_TEST(test_measure_meter_rises);
  RUN_TEST(test_measure_pulse_value);
  RUN_TEST(test_plugin_value_needs_state);
  RUN_TEST(test_plugin_trigger_pulse);
  RUN_TEST(test_plugin_shared_pool);
  return UNITY_END();
}

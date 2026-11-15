// Purpose: native tests of the PresenceSensor (class 40): the core operations with their uint32 time arithmetic and
// the Lua plugin (events on every Start / Stop, State and Mode sets, getters while disabled, Locked events, the 1 s
// timer switching off, the pool of 64); the per-object timer itself is tested in test_engine_core.
// Run: bash .claude/skills/openclu-coding/test.sh test_presence

#include "presence/presence_core.h"
#include "../../support/vm_fixture.h"

#include <unity.h>

#include <string>

namespace
{

namespace pr = clu_objects::presence;
using test_support::fixture_eval;
using test_support::fixture_load;
using test_support::fixture_ticks;

// om.lua part counting the events of PRS.
const char *kCounters = "on_start, on_stop, on_on, on_off = 0, 0, 0, 0\n"
                        "PRS:add_event(0, function() on_start = on_start + 1 end)\n"
                        "PRS:add_event(1, function() on_stop = on_stop + 1 end)\n"
                        "PRS:add_event(2, function() on_on = on_on + 1 end)\n"
                        "PRS:add_event(3, function() on_off = on_off + 1 end)\n";

// om.lua with one sensor and the counters.
std::string one_sensor()
{
  return std::string("PRS = OBJECT:new(40, \"PRS1\")\n") + kCounters;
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

// Construct defaults: Timeout 10, delay 2, disabled, impulse mode.
void test_core_defaults()
{
  const pr::Core c;
  TEST_ASSERT_EQUAL_UINT32(10, c.timeout);
  TEST_ASSERT_EQUAL_UINT32(2, c.delay);
  TEST_ASSERT_FALSE(c.enabled);
  TEST_ASSERT_EQUAL_UINT8(pr::kModeImpulse, c.mode);
}

// Kick: None while disabled; SwitchOn once, None while detected; refused while locked or in the delay.
void test_core_kick_cases()
{
  pr::Core c;
  TEST_ASSERT_TRUE(pr::kick(c, 5) == pr::Result::None);
  TEST_ASSERT_EQUAL_UINT32(0, c.last_kick);
  pr::start(c);
  TEST_ASSERT_TRUE(pr::kick(c, 5) == pr::Result::SwitchOn);
  TEST_ASSERT_TRUE(pr::kick(c, 6) == pr::Result::None);
  TEST_ASSERT_EQUAL_UINT32(6, c.last_kick);
  c.detected = false;
  c.delay_flag = true;
  TEST_ASSERT_TRUE(pr::kick(c, 7) == pr::Result::None);
  TEST_ASSERT_FALSE(c.detected);
}

// Update: the switch-off needs last kick + timeout < now (strict); at equality the presence stays.
void test_core_update_strict_timeout()
{
  pr::Core c;
  pr::start(c);
  pr::kick(c, 100);
  TEST_ASSERT_TRUE(pr::update(c, 110) == pr::Result::None);
  TEST_ASSERT_TRUE(c.detected);
  TEST_ASSERT_TRUE(pr::update(c, 111) == pr::Result::SwitchOff);
  TEST_ASSERT_FALSE(c.detected);
}

// State mode: a kick holds the presence until Undetect, then the timeout runs.
void test_core_state_mode_holds()
{
  pr::Core c;
  pr::start(c);
  c.mode = pr::kModeState;
  pr::kick(c, 0);
  TEST_ASSERT_TRUE(pr::update(c, 500) == pr::Result::None);
  TEST_ASSERT_TRUE(c.detected);
  pr::undetect(c, 500);
  TEST_ASSERT_TRUE(pr::update(c, 510) == pr::Result::None);
  TEST_ASSERT_TRUE(pr::update(c, 511) == pr::Result::SwitchOff);
}

// A clock step back makes TimeFromLastPresence a huge uint32.
void test_core_time_from_last_wraps()
{
  pr::Core c;
  pr::start(c);
  pr::kick(c, 100);
  pr::update(c, 50);
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFCEu, c.time_from_last);
}

// Unlock arms the delay only when it is not 0; the delay ends at now - unlock >= delay; Stop keeps was_detected.
void test_core_unlock_delay()
{
  pr::Core c;
  pr::start(c);
  TEST_ASSERT_TRUE(pr::set_locked(c, true, 10) == pr::Result::SwitchOn);
  TEST_ASSERT_TRUE(pr::set_locked(c, false, 20) == pr::Result::SwitchOff);
  TEST_ASSERT_TRUE(c.delay_flag);
  pr::update(c, 21);
  TEST_ASSERT_TRUE(c.delay_flag);
  pr::update(c, 22);
  TEST_ASSERT_FALSE(c.delay_flag);
  c.delay = 0;
  pr::set_locked(c, true, 30);
  pr::set_locked(c, false, 31);
  TEST_ASSERT_FALSE(c.delay_flag);
  pr::stop(c);
  TEST_ASSERT_TRUE(c.was_detected);
}

// Plugin: OnStart / OnStop on every call; State 1 twice gives two OnStart; State 0 does nothing.
void test_plugin_start_stop_state()
{
  fixture_load(one_sensor());
  fixture_eval("PRS:execute(0)");
  fixture_eval("PRS:execute(0)");
  fixture_eval("PRS:execute(1)");
  fixture_eval("PRS:execute(1)");
  TEST_ASSERT_EQUAL_STRING("2", fixture_eval("on_start").c_str());
  TEST_ASSERT_EQUAL_STRING("2", fixture_eval("on_stop").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PRS:set(1, 1)").c_str());
  fixture_eval("PRS:set(1, 1)");
  TEST_ASSERT_EQUAL_STRING("4", fixture_eval("on_start").c_str());
  fixture_eval("PRS:set(1, 0)");
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("PRS:get(1)").c_str());
  TEST_ASSERT_EQUAL_STRING("2", fixture_eval("on_stop").c_str());
}

// Plugin: Mode 2 ignored, 256 accepted as 0; getters while disabled; read-only sets answer 0.
void test_plugin_mode_and_getters()
{
  fixture_load(one_sensor());
  fixture_eval("PRS:set(6, 1)");
  fixture_eval("PRS:set(6, 2)");
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("PRS:get(6)").c_str());
  fixture_eval("PRS:set(6, 256)");
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("PRS:get(6)").c_str());
  fixture_eval("PRS:execute(2)");
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("PRS:get(2)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("PRS:get(3)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("PRS:set(2, 1)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PRS:set(0, -5.4)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("PRS:get(0)").c_str());
  fixture_eval("PRS:set(4, 2.5)");
  TEST_ASSERT_EQUAL_STRING("3", fixture_eval("PRS:get(4)").c_str());
}

// Plugin: Locked set raises OnSwitchOn / OnSwitchOff; a kick raises OnSwitchOn; the 1 s timer switches off after the
// timeout with OnSwitchOff.
void test_plugin_lock_kick_and_timeout()
{
  fixture_load(one_sensor() + "PRS:set(0, 2)\nPRS:execute(0)\n");
  fixture_eval("PRS:set(5, 1)");
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("on_on").c_str());
  fixture_eval("PRS:set(5, 0)");
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("on_off").c_str());
  std::uint32_t now = fixture_ticks(0, 30);
  fixture_eval("PRS:execute(2)");
  TEST_ASSERT_EQUAL_STRING("2", fixture_eval("on_on").c_str());
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("PRS:get(2)").c_str());
  now = fixture_ticks(now, 20);
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("on_off").c_str());
  fixture_ticks(now, 20);
  TEST_ASSERT_EQUAL_STRING("2", fixture_eval("on_off").c_str());
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("PRS:get(2)").c_str());
}

// Plugin: a non-number Timeout is a Lua error like luaL_checknumber.
void test_plugin_timeout_type_error()
{
  fixture_load(one_sensor());
  TEST_ASSERT_TRUE(test_support::fixture_error("PRS:set(0, {})"));
}

// Pool of 64: the 65th OBJECT:new(40) is nil (A-entry, H-1) and counts as pool full.
void test_plugin_pool_of_64()
{
  std::string om;
  for (int i = 1; i <= 65; ++i)
  {
    om += "P" + std::to_string(i) + " = OBJECT:new(40, \"PRS" + std::to_string(i) + "\")\n";
  }
  fixture_load(om);
  TEST_ASSERT_EQUAL_STRING("false", fixture_eval("P64 == nil").c_str());
  TEST_ASSERT_EQUAL_STRING("true", fixture_eval("P65 == nil").c_str());
  TEST_ASSERT_EQUAL_INT(1, test_support::fixture_vm().pool_full());
}

// Unity test runner.
int main()
{
  if (!test_support::fixture_open())
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_core_defaults);
  RUN_TEST(test_core_kick_cases);
  RUN_TEST(test_core_update_strict_timeout);
  RUN_TEST(test_core_state_mode_holds);
  RUN_TEST(test_core_time_from_last_wraps);
  RUN_TEST(test_core_unlock_delay);
  RUN_TEST(test_plugin_start_stop_state);
  RUN_TEST(test_plugin_mode_and_getters);
  RUN_TEST(test_plugin_lock_kick_and_timeout);
  RUN_TEST(test_plugin_timeout_type_error);
  RUN_TEST(test_plugin_pool_of_64);
  return UNITY_END();
}

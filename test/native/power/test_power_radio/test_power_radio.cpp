// Tests of the radio option decisions (lib/power/power_radio/radio_plan.h, Z-1023, Z-1018): 802.11r only after the
// platform accepted roaming, the light sleep switch condition and the refusal flag.
// Run: bash .claude/skills/openclu-coding/test.sh test_power_radio

#include <unity.h>

#include <cstdint>
#include <initializer_list>

#include "radio_plan.h"

using namespace power_radio;

// Unity hook: the functions keep no state.
void setUp()
{
}

// Unity hook: nothing to release.
void tearDown()
{
}

// Roaming off: no 802.11r, whatever the platform answered.
void test_roaming_off()
{
  for (const bool accepted : {false, true})
  {
    const RoamingPlan p = plan_roaming(false, accepted);
    TEST_ASSERT_FALSE(p.fast_transition);
    TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(RoamingNote::Off), static_cast<std::uint8_t>(p.note));
  }
}

// Roaming on and accepted: 802.11r on.
void test_roaming_on_accepted()
{
  const RoamingPlan p = plan_roaming(true, true);
  TEST_ASSERT_TRUE(p.fast_transition);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(RoamingNote::On), static_cast<std::uint8_t>(p.note));
}

// Roaming on but refused by the platform: 802.11r stays off.
void test_roaming_on_refused()
{
  const RoamingPlan p = plan_roaming(true, false);
  TEST_ASSERT_FALSE(p.fast_transition);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(RoamingNote::Refused), static_cast<std::uint8_t>(p.note));
}

// Light sleep is switched only when the setting differs from the platform state.
void test_light_sleep_needs_switch()
{
  TEST_ASSERT_FALSE(light_sleep_needs_switch(false, false));
  TEST_ASSERT_FALSE(light_sleep_needs_switch(true, true));
  TEST_ASSERT_TRUE(light_sleep_needs_switch(true, false));
  TEST_ASSERT_TRUE(light_sleep_needs_switch(false, true));
}

// Refused only when wanted, switched and the switch failed.
void test_light_sleep_refused()
{
  TEST_ASSERT_TRUE(light_sleep_refused(true, true, false));
  TEST_ASSERT_FALSE(light_sleep_refused(true, true, true));
  TEST_ASSERT_FALSE(light_sleep_refused(true, false, false));
  TEST_ASSERT_FALSE(light_sleep_refused(false, true, false));
  TEST_ASSERT_FALSE(light_sleep_refused(false, false, true));
}

// Runs the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_roaming_off);
  RUN_TEST(test_roaming_on_accepted);
  RUN_TEST(test_roaming_on_refused);
  RUN_TEST(test_light_sleep_needs_switch);
  RUN_TEST(test_light_sleep_refused);
  return UNITY_END();
}

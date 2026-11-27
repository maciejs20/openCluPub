// Unit tests for bewave_map Satel values and the unknown latch (lib/clu/clu_bewave_map/src/bewave_values.h).
// Run: bash .claude/skills/openclu-coding/test.sh test_bewave_values

#include "bewave_values.h"

#include <unity.h>

using namespace bewave_map;

namespace
{

// Record with the given arming_status.
Record zone(const char *s)
{
  Record r;
  r.arming_status = s;
  return r;
}

// Asserts an optional value: -1 means nullopt.
void expect(int want, std::optional<std::uint8_t> got)
{
  TEST_ASSERT_EQUAL_INT(want, got ? static_cast<int>(*got) : -1);
}

} // namespace

// Stateless functions: nothing to reset.
void setUp() {}

// Nothing to clean up.
void tearDown() {}

// violation wins over input_state; input_state maps NORMAL/VIOLATION; other values unknown.
void test_input_value_violation_precedence()
{
  Record r;
  r.violation = Bit::Off;
  r.input_state = "VIOLATION";
  expect(0, input_value(r));
  r.violation = Bit::Unknown;
  expect(-1, input_value(r));
  r.violation = Bit::Absent;
  expect(1, input_value(r));
  r.input_state = "NORMAL";
  expect(0, input_value(r));
  r.input_state = "TAMPER";
  expect(-1, input_value(r));
  r.input_state.reset();
  expect(-1, input_value(r));
  r.violation = Bit::On;
  expect(1, input_value(r));
}

// Output value follows on_off; absent or unknown is unknown.
void test_output_value_on_off()
{
  Record r;
  expect(-1, output_value(r));
  r.on_off = Bit::On;
  expect(1, output_value(r));
  r.on_off = Bit::Off;
  expect(0, output_value(r));
  r.on_off = Bit::Unknown;
  expect(-1, output_value(r));
}

// PARTIALLY_ARMED and ARMED are 1, DISARMED 0, others and absent unknown.
void test_zone_partially_armed_is_one()
{
  expect(1, zone_value(zone("PARTIALLY_ARMED")));
  expect(1, zone_value(zone("ARMED")));
  expect(0, zone_value(zone("DISARMED")));
  expect(-1, zone_value(zone("EXIT_TIME")));
  expect(-1, zone_value(Record{}));
}

// An unknown zone status keeps the previous Value.
void test_zone_unknown_keeps_previous()
{
  TrackedValue v;
  TEST_ASSERT_EQUAL_INT8(-1, v.value);
  TEST_ASSERT_TRUE(v.update(zone_value(zone("ARMED"))).changed);
  const TrackedValue::Update u = v.update(zone_value(zone("EXIT_TIME")));
  TEST_ASSERT_FALSE(u.changed);
  TEST_ASSERT_EQUAL_INT8(1, v.value);
  TEST_ASSERT_FALSE(v.update(zone_value(zone("ARMED"))).changed);
}

// The first unknown is counted, the second is not.
void test_unknown_counted_once()
{
  TrackedValue v;
  TEST_ASSERT_TRUE(v.update(std::nullopt).count_unknown);
  TEST_ASSERT_FALSE(v.update(std::nullopt).count_unknown);
  TEST_ASSERT_TRUE(v.latch.latched());
}

// A known value clears the latch, so the next unknown is counted again.
void test_unknown_recovery_clears()
{
  UnknownLatch l;
  TEST_ASSERT_TRUE(l.on_value(false));
  TEST_ASSERT_FALSE(l.on_value(true));
  TEST_ASSERT_FALSE(l.latched());
  TEST_ASSERT_TRUE(l.on_value(false));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_input_value_violation_precedence);
  RUN_TEST(test_output_value_on_off);
  RUN_TEST(test_zone_partially_armed_is_one);
  RUN_TEST(test_zone_unknown_keeps_previous);
  RUN_TEST(test_unknown_counted_once);
  RUN_TEST(test_unknown_recovery_clears);
  return UNITY_END();
}

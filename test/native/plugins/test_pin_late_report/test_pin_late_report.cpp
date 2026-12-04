// Native tests of the late pin-gap warning state (lib/plugins/plugins_model/src/pin_clock.h late_gap_logged(), Z-1031).
// Run: bash .claude/skills/openclu-coding/test.sh test_pin_late_report

#include <unity.h>

#include "pin_clock.h"

using plugins::late_gap_logged;
using plugins::LateReport;

namespace
{
// Quiet time of the tests; the firmware value is cfg::kPinLateQuietMs.
constexpr uint32_t kQuiet = 60000;
} // namespace

// Unity hooks (no shared state).
void setUp() {}
void tearDown() {}

// The first gap is logged; the next ones of the same run (A8 log: about 30 within 3 s) are not.
void test_first_gap_logged_rest_silent()
{
  LateReport r;
  TEST_ASSERT_TRUE(late_gap_logged(r, 1000, kQuiet));
  for (uint32_t i = 1; i <= 30; ++i)
  {
    TEST_ASSERT_FALSE(late_gap_logged(r, 1000 + i * 100, kQuiet));
  }
}

// Quiet time boundaries: one below stays silent, at and above logs again.
void test_quiet_time_boundaries()
{
  LateReport below;
  late_gap_logged(below, 0, kQuiet);
  TEST_ASSERT_FALSE(late_gap_logged(below, kQuiet - 1, kQuiet));
  LateReport at;
  late_gap_logged(at, 0, kQuiet);
  TEST_ASSERT_TRUE(late_gap_logged(at, kQuiet, kQuiet));
  LateReport above;
  late_gap_logged(above, 0, kQuiet);
  TEST_ASSERT_TRUE(late_gap_logged(above, kQuiet + 1, kQuiet));
}

// Gaps keep coming every 30 s: the quiet time counts from the last gap, so only the first is logged.
void test_steady_gaps_logged_once()
{
  LateReport r;
  TEST_ASSERT_TRUE(late_gap_logged(r, 0, kQuiet));
  TEST_ASSERT_FALSE(late_gap_logged(r, 30000, kQuiet));
  TEST_ASSERT_FALSE(late_gap_logged(r, 60000, kQuiet));
  TEST_ASSERT_FALSE(late_gap_logged(r, 89999, kQuiet));
}

// After a logged recovery a new run logs once again, then is silent.
void test_second_run_logged_once()
{
  LateReport r;
  late_gap_logged(r, 0, kQuiet);
  TEST_ASSERT_TRUE(late_gap_logged(r, 100000, kQuiet));
  TEST_ASSERT_FALSE(late_gap_logged(r, 100100, kQuiet));
}

// Unity runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_first_gap_logged_rest_silent);
  RUN_TEST(test_quiet_time_boundaries);
  RUN_TEST(test_steady_gaps_logged_once);
  RUN_TEST(test_second_run_logged_once);
  return UNITY_END();
}

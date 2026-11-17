// Tests of the late pin gap context (lib/plugins/plugins_model late_context.h): flash write within the gap at its
// boundaries and across the millis() wrap, the busiest core-0 task choice and the exact text of the log line.
// Run: .claude/skills/openclu-coding/test.sh test_late_context

#include <unity.h>

#include <cstdint>
#include <cstring>

#include "late_context.h"

namespace
{
// Task entry shaped like cpuload::TaskLoad (name, core, permille).
struct Task
{
  char name[16];
  int8_t core;
  uint16_t permille;
};

// Formats `c` into a fresh buffer.
const char *text(const plugins::LateContext &c)
{
  static char buf[160];
  plugins::format_late_context(buf, sizeof buf, c);
  return buf;
}
} // namespace

// No shared state to reset.
void setUp() {}

// Nothing to clean.
void tearDown() {}

// Gap of 42 ms late at a 10 ms period: a write 52 ms before the read is in it, 53 ms is not, 0 ms is.
void test_write_in_gap_boundaries()
{
  TEST_ASSERT_TRUE(plugins::write_in_gap(10000, 42, 10, 10000 - 52));
  TEST_ASSERT_FALSE(plugins::write_in_gap(10000, 42, 10, 10000 - 53));
  TEST_ASSERT_TRUE(plugins::write_in_gap(10000, 42, 10, 10000));
}

// A write recorded after the read (clock order) is not in the gap.
void test_write_after_read_not_in_gap()
{
  TEST_ASSERT_FALSE(plugins::write_in_gap(10000, 42, 10, 10001));
}

// Across the 32-bit millis() wrap: a write 20 ms before a read just after the wrap is in the gap.
void test_write_in_gap_across_wrap()
{
  TEST_ASSERT_TRUE(plugins::write_in_gap(5, 42, 10, UINT32_MAX - 14));
}

// The busiest task on core 0 or unpinned wins; core 1 and idle tasks are skipped.
void test_busiest_core0_skips_core1_and_idle()
{
  const Task tasks[] = {{"loopTask", 1, 600}, {"IDLE0", 0, 500}, {"tiT", -1, 120}, {"cluplug", 0, 300}};
  TEST_ASSERT_EQUAL_INT(3, plugins::busiest_core0(tasks, 4));
}

// Equal loads keep the first entry.
void test_busiest_core0_tie_keeps_first()
{
  const Task tasks[] = {{"a", 0, 100}, {"b", 0, 100}};
  TEST_ASSERT_EQUAL_INT(0, plugins::busiest_core0(tasks, 2));
}

// No entries, or only core-1 and idle ones: -1.
void test_busiest_core0_none()
{
  const Task tasks[] = {{"IDLE0", 0, 900}, {"loopTask", 1, 50}};
  TEST_ASSERT_EQUAL_INT(-1, plugins::busiest_core0(tasks, 0));
  TEST_ASSERT_EQUAL_INT(-1, plugins::busiest_core0(tasks, 2));
}

// Exact line with a flash write and a CPU window.
void test_text_write_and_task()
{
  plugins::LateContext c;
  c.writer = "settings";
  c.write_ago_ms = 12;
  c.task = "tiT";
  c.task_permille = 412;
  c.window_ms = 2000;
  TEST_ASSERT_EQUAL_STRING("late pin gap: flash write settings 12 ms before; core 0 busiest: tiT 41.2% of 2000 ms",
                           text(c));
}

// Exact line without a write and without a CPU window.
void test_text_nothing()
{
  TEST_ASSERT_EQUAL_STRING("late pin gap: no flash write; no cpu window", text(plugins::LateContext{}));
}

// Exact line for a window without a core-0 task.
void test_text_window_without_task()
{
  plugins::LateContext c;
  c.task = "";
  c.window_ms = 2000;
  TEST_ASSERT_EQUAL_STRING("late pin gap: no flash write; no core 0 task in 2000 ms", text(c));
}

// A short buffer is cut and stays NUL-terminated; the full length is reported.
void test_text_truncated()
{
  char buf[8];
  const int n = plugins::format_late_context(buf, sizeof buf, plugins::LateContext{});
  TEST_ASSERT_EQUAL_STRING("late pi", buf);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(std::strlen("late pin gap: no flash write; no cpu window")), n);
}

// Runs the tests of this suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_write_in_gap_boundaries);
  RUN_TEST(test_write_after_read_not_in_gap);
  RUN_TEST(test_write_in_gap_across_wrap);
  RUN_TEST(test_busiest_core0_skips_core1_and_idle);
  RUN_TEST(test_busiest_core0_tie_keeps_first);
  RUN_TEST(test_busiest_core0_none);
  RUN_TEST(test_text_write_and_task);
  RUN_TEST(test_text_nothing);
  RUN_TEST(test_text_window_without_task);
  RUN_TEST(test_text_truncated);
  return UNITY_END();
}

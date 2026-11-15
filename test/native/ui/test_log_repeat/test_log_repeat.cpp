// Native tests of the log repeat filter (lib/ui/log_repeat, Z-933).
// Run: bash .claude/skills/openclu-coding/test.sh test_log_repeat
#include <unity.h>

#include <string>

#include "log_repeat.h"

using log_repeat::Filter;
using log_repeat::Verdict;

// Unity hooks: every test builds its own filter, nothing shared.
void setUp() {}
// Unity hook: nothing to clean up.
void tearDown() {}

// The first line is logged with nothing held back.
void test_first_line_logged()
{
  Filter f;
  const Verdict v = f.feed("a");
  TEST_ASSERT_TRUE(v.log);
  TEST_ASSERT_EQUAL_UINT32(0, v.skipped);
}

// The same line again is not logged and is counted.
void test_repeat_held_back()
{
  Filter f;
  f.feed("a");
  const Verdict v = f.feed("a");
  TEST_ASSERT_FALSE(v.log);
  TEST_ASSERT_EQUAL_UINT32(0, v.skipped);
  TEST_ASSERT_EQUAL_UINT32(1, f.pending());
}

// A new line is logged with the count of the held-back repeats, and the count starts again from zero.
void test_new_line_reports_count_and_resets()
{
  Filter f;
  f.feed("a");
  f.feed("a");
  f.feed("a");
  const Verdict v = f.feed("b");
  TEST_ASSERT_TRUE(v.log);
  TEST_ASSERT_EQUAL_UINT32(2, v.skipped);
  TEST_ASSERT_EQUAL_UINT32(0, f.pending());
  const Verdict w = f.feed("c");
  TEST_ASSERT_TRUE(w.log);
  TEST_ASSERT_EQUAL_UINT32(0, w.skipped);
}

// Going back to an earlier line is a new line again.
void test_alternating_lines_all_logged()
{
  Filter f;
  TEST_ASSERT_TRUE(f.feed("a").log);
  TEST_ASSERT_TRUE(f.feed("b").log);
  TEST_ASSERT_TRUE(f.feed("a").log);
}

// nullptr counts as the empty line.
void test_null_is_empty_line()
{
  Filter f;
  TEST_ASSERT_TRUE(f.feed(nullptr).log);
  TEST_ASSERT_FALSE(f.feed("").log);
}

// Lines that agree in the first kKeep characters count as repeats; a difference at kKeep - 1 does not.
void test_compare_limit()
{
  const std::string base(Filter::kKeep, 'x');
  Filter f;
  f.feed((base + "1").c_str());
  TEST_ASSERT_FALSE(f.feed((base + "2").c_str()).log);
  std::string other = base;
  other[Filter::kKeep - 1] = 'y';
  TEST_ASSERT_TRUE(f.feed(other.c_str()).log);
}

// Runs the tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_first_line_logged);
  RUN_TEST(test_repeat_held_back);
  RUN_TEST(test_new_line_reports_count_and_resets);
  RUN_TEST(test_alternating_lines_all_logged);
  RUN_TEST(test_null_is_empty_line);
  RUN_TEST(test_compare_limit);
  return UNITY_END();
}

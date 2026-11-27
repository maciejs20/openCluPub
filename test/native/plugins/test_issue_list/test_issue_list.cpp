// Purpose: host tests of the bounded binding issue list (lib/plugins/plugins_model issue_list.h): keeps the first N,
// counts all saturating at 255, clear resets.  Run on the PC: bash .claude/skills/openclu-coding/test.sh
// plugins/test_issue_list
#include <unity.h>

#include "issue_list.h"

using plugins::IssueList;

namespace
{

constexpr std::size_t kCap = 8;
using List = IssueList<int, kCap>;

// Adds `n` issues numbered 1..n.
void add_n(List &l, int n)
{
  for (int i = 1; i <= n; ++i)
  {
    l.add(i);
  }
}

} // namespace

// Unity hook: nothing to reset, every test builds its own list.
void setUp()
{
}

// Unity hook: nothing to clean.
void tearDown()
{
}

// A new list keeps and counts nothing.
void test_empty_list()
{
  const List l;
  TEST_ASSERT_EQUAL_UINT8(0, l.count());
  TEST_ASSERT_EQUAL_UINT8(0, l.kept());
}

// Below the cap every issue is kept in order.
void test_add_below_cap_keeps_all()
{
  List l;
  add_n(l, 7);
  TEST_ASSERT_EQUAL_UINT8(7, l.count());
  TEST_ASSERT_EQUAL_UINT8(7, l.kept());
  for (std::size_t i = 0; i < 7; ++i)
  {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(i) + 1, l.at(i));
  }
}

// At the cap all N are kept.
void test_at_cap_keeps_first_n()
{
  List l;
  add_n(l, 8);
  TEST_ASSERT_EQUAL_UINT8(8, l.count());
  TEST_ASSERT_EQUAL_UINT8(8, l.kept());
  TEST_ASSERT_EQUAL_INT(8, l.at(7));
}

// Above the cap the first N stay, the count goes on.
void test_above_cap_counts_all()
{
  List l;
  add_n(l, 9);
  TEST_ASSERT_EQUAL_UINT8(9, l.count());
  TEST_ASSERT_EQUAL_UINT8(8, l.kept());
  TEST_ASSERT_EQUAL_INT(1, l.at(0));
  TEST_ASSERT_EQUAL_INT(8, l.at(7));
}

// The count stops at 255 (254, 255, 256 added).
void test_count_saturates_at_255()
{
  List l;
  add_n(l, 254);
  TEST_ASSERT_EQUAL_UINT8(254, l.count());
  l.add(0);
  TEST_ASSERT_EQUAL_UINT8(255, l.count());
  l.add(0);
  TEST_ASSERT_EQUAL_UINT8(255, l.count());
  TEST_ASSERT_EQUAL_UINT8(8, l.kept());
}

// clear() empties the list; the next add starts at index 0.
void test_clear_resets()
{
  List l;
  add_n(l, 9);
  l.clear();
  TEST_ASSERT_EQUAL_UINT8(0, l.count());
  TEST_ASSERT_EQUAL_UINT8(0, l.kept());
  l.add(42);
  TEST_ASSERT_EQUAL_UINT8(1, l.count());
  TEST_ASSERT_EQUAL_INT(42, l.at(0));
}

// Runs the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_empty_list);
  RUN_TEST(test_add_below_cap_keeps_all);
  RUN_TEST(test_at_cap_keeps_first_n);
  RUN_TEST(test_above_cap_counts_all);
  RUN_TEST(test_count_saturates_at_255);
  RUN_TEST(test_clear_resets);
  return UNITY_END();
}

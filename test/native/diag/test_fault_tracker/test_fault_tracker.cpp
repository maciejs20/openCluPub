// Native tests of the fault tracker (lib/diag/diag_faults fault_tracker.h): first seen kept, reset after a clear,
// two sources, catalogue order, per-code and total limits with rest counts, rest added by more(), the
// instance count of a set of areas (count_areas).
// Run: bash .claude/skills/openclu-coding/test.sh test_fault_tracker
#include <unity.h>

#include <array>

#include "fault_tracker.h"

using faults::Entry;
using faults::Tracker;

namespace
{

std::array<Entry, 4> g_table;

const uint8_t kHeap = faults::code("sys.heapLow");
const uint8_t kStack = faults::code("sys.stackLow");
const uint8_t kSafe = faults::code("sys.safeMode");

} // namespace

// Fresh table for every test.
void setUp()
{
  g_table = {};
}
// Nothing to clean up.
void tearDown() {}

// A new instance gets the pass time; it keeps it on the next pass; after a pass without it, a new occurrence gets the
// new time.
void test_first_seen_kept_and_reset()
{
  Tracker t(g_table, 2);
  t.begin(1000);
  t.add(kHeap, "memory");
  t.end();
  TEST_ASSERT_EQUAL_UINT32(1, t.entries().size());
  TEST_ASSERT_EQUAL_UINT32(1000, t.entries()[0].first_seen_ms);
  t.begin(2000);
  t.add(kHeap, "memory");
  t.end();
  TEST_ASSERT_EQUAL_UINT32(1000, t.entries()[0].first_seen_ms);
  t.begin(3000);
  t.end();
  TEST_ASSERT_EQUAL_UINT32(0, t.entries().size());
  t.begin(4000);
  t.add(kHeap, "memory");
  t.end();
  TEST_ASSERT_EQUAL_UINT32(4000, t.entries()[0].first_seen_ms);
}

// Two sources of one code are two instances; a repeat in the pass is one; the order is catalogue order.
void test_two_sources_and_order()
{
  Tracker t(g_table, 2);
  t.begin(10);
  t.add(kStack, "app");
  t.add(kHeap, "memory");
  t.add(kStack, "ui");
  t.add(kStack, "app");
  t.add(kSafe, "openclu");
  t.end();
  const auto e = t.entries();
  TEST_ASSERT_EQUAL_UINT32(4, e.size());
  TEST_ASSERT_EQUAL_UINT8(kSafe, e[0].code);
  TEST_ASSERT_EQUAL_UINT8(kHeap, e[1].code);
  TEST_ASSERT_EQUAL_STRING("app", e[2].source);
  TEST_ASSERT_EQUAL_STRING("ui", e[3].source);
  TEST_ASSERT_EQUAL_UINT16(0, t.rest(kStack));
}

// Per-code limit 2: below (1) and at (2) tracked, above (3rd, 4th) counted in rest(); the rest resets each pass.
void test_per_code_limit()
{
  Tracker t(g_table, 2);
  t.begin(0);
  t.add(kStack, "a");
  TEST_ASSERT_EQUAL_UINT32(1, t.entries().size());
  t.add(kStack, "b");
  t.add(kStack, "c");
  t.add(kStack, "d");
  t.end();
  TEST_ASSERT_EQUAL_UINT32(2, t.entries().size());
  TEST_ASSERT_EQUAL_UINT16(2, t.rest(kStack));
  t.begin(1);
  t.add(kStack, "a");
  t.add(kStack, "b");
  t.end();
  TEST_ASSERT_EQUAL_UINT16(0, t.rest(kStack));
}

// Total limit 4 (table size): the 4th instance fits, the 5th is counted; a cleared one frees its place next pass.
void test_total_limit()
{
  Tracker t(g_table, 4);
  t.begin(0);
  t.add(kStack, "a");
  t.add(kStack, "b");
  t.add(kStack, "c");
  t.add(kHeap, "memory");
  t.add(kSafe, "openclu");
  t.end();
  TEST_ASSERT_EQUAL_UINT32(4, t.entries().size());
  TEST_ASSERT_EQUAL_UINT16(1, t.rest(kSafe));
  t.begin(5);
  t.add(kStack, "a");
  t.add(kSafe, "openclu");
  t.end();
  TEST_ASSERT_EQUAL_UINT32(1, t.entries().size());
  t.begin(6);
  t.add(kStack, "a");
  t.add(kSafe, "openclu");
  t.end();
  TEST_ASSERT_EQUAL_UINT32(2, t.entries().size());
  TEST_ASSERT_EQUAL_UINT8(kSafe, t.entries()[0].code);
  TEST_ASSERT_EQUAL_UINT32(6, t.entries()[0].first_seen_ms);
}

// A long source is cut to 23 characters and still matches itself; an unknown code and a null source are handled.
void test_source_cut_and_bad_input()
{
  Tracker t(g_table, 2);
  t.begin(0);
  t.add(kHeap, "123456789012345678901234567890");
  t.add(faults::kNoIndex, "x");
  t.add(kSafe, nullptr);
  t.end();
  TEST_ASSERT_EQUAL_UINT32(2, t.entries().size());
  TEST_ASSERT_EQUAL_STRING("", t.entries()[0].source);
  TEST_ASSERT_EQUAL_STRING("12345678901234567890123", t.entries()[1].source);
  t.begin(1);
  t.add(kHeap, "123456789012345678901234567890");
  t.end();
  TEST_ASSERT_EQUAL_UINT32(1, t.entries().size());
  TEST_ASSERT_EQUAL_UINT16(0, t.rest(faults::kNoIndex));
}

// more() adds to the rest of its code (with the limit rest of the same pass), saturates at 65535, resets each pass
// and ignores an unknown code.
void test_more_adds_rest()
{
  Tracker t(g_table, 1);
  t.begin(0);
  t.add(kStack, "a");
  t.add(kStack, "b");
  t.more(kStack, 3);
  t.more(faults::kNoIndex, 5);
  t.end();
  TEST_ASSERT_EQUAL_UINT16(4, t.rest(kStack));
  TEST_ASSERT_EQUAL_UINT16(0, t.rest(kHeap));
  t.begin(1);
  t.more(kHeap, 65534);
  TEST_ASSERT_EQUAL_UINT16(65534, t.rest(kHeap));
  t.more(kHeap, 1);
  TEST_ASSERT_EQUAL_UINT16(65535, t.rest(kHeap));
  t.more(kHeap, 2);
  TEST_ASSERT_EQUAL_UINT16(65535, t.rest(kHeap));
  TEST_ASSERT_EQUAL_UINT16(0, t.rest(kStack));
  t.end();
}

// count_areas counts the instances and the rest counts of the codes of the listed areas only (the Grenton tab: clu and
// gate), nothing for no area, and saturates at 65535.
void test_count_areas()
{
  std::array<Entry, 4> e{};
  e[0].code = faults::code("sys.heapLow");
  e[1].code = faults::code("clu.notListening");
  e[2].code = faults::code("clu.notListening");
  e[3].code = faults::code("gate.alarmNotRunning");
  std::array<uint16_t, faults::kFullCount> rest{};
  rest[faults::code("clu.poolFull")] = 2;
  rest[faults::code("sys.stackLow")] = 5;
  const std::string_view grenton[] = { "clu", "gate" };
  const std::string_view clu[] = { "clu" };
  TEST_ASSERT_EQUAL_UINT16(5, faults::count_areas(e, rest, grenton));
  TEST_ASSERT_EQUAL_UINT16(4, faults::count_areas(e, rest, clu));
  TEST_ASSERT_EQUAL_UINT16(3, faults::count_areas(e, {}, grenton));
  TEST_ASSERT_EQUAL_UINT16(0, faults::count_areas(e, rest, {}));
  e[0].code = faults::kNoIndex;
  TEST_ASSERT_EQUAL_UINT16(5, faults::count_areas(e, rest, grenton));
  rest[faults::code("clu.poolFull")] = 65535;
  TEST_ASSERT_EQUAL_UINT16(65535, faults::count_areas(e, rest, grenton));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_first_seen_kept_and_reset);
  RUN_TEST(test_two_sources_and_order);
  RUN_TEST(test_per_code_limit);
  RUN_TEST(test_total_limit);
  RUN_TEST(test_source_cut_and_bad_input);
  RUN_TEST(test_more_adds_rest);
  RUN_TEST(test_count_areas);
  return UNITY_END();
}

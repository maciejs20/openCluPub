// Native tests of the snapshot-to-notifier conversion (lib/diag/diag_faults fault_notify.h): empty snapshot, one
// entry, a full 24-entry table, the millis() wrap between first seen and now, the unset clock, an unknown code and
// the notifier warnings of the health verdict, and the copy-then-clock order of collect_notify (R-8, R-9).
// Run: bash .claude/skills/openclu-coding/test.sh test_fault_notify
#include <unity.h>

#include <array>
#include <cstring>
#include <string>
#include <vector>

#include "fault_notify.h"

using faults::Entry;

namespace
{

constexpr int64_t kWall = 1764000000000; // 2025-11-24, a set clock
std::vector<notify::Fault> g_out;

const uint8_t kHeap = faults::code("sys.heapLow");
const uint8_t kStack = faults::code("sys.stackLow");

// An entry of full-catalogue index `code` with `source` first seen at uptime `first_ms`.
Entry entry(uint8_t code, const char *source, uint32_t first_ms)
{
  Entry e;
  e.code = code;
  std::strncpy(e.source, source, sizeof e.source - 1);
  e.first_seen_ms = first_ms;
  e.seen = true;
  return e;
}

// Fake firmware sources of collect_notify(): a fault table whose last pass runs during the copy (it adds an instance
// first seen at the clock of that pass), a clock that moves 7 ms per pass, and a copy that can fail.
uint32_t g_clock = 0;
bool g_copy_fails = false;
uint8_t g_copies = 0;

// Copy of the snapshot: the pass that published it ran at the clock reading taken now (later than any reading the
// caller took before the copy).
bool fake_copy(Entry *out, uint8_t cap, uint8_t &n)
{
  ++g_copies;
  if (g_copy_fails || cap == 0)
  {
    n = 0;
    return false;
  }
  g_clock += 7;
  out[0] = entry(kHeap, "memory", g_clock);
  n = 1;
  return true;
}

// Uptime clock of the fake.
uint32_t fake_uptime()
{
  return g_clock;
}

// Set wall clock of the fake.
int64_t fake_wall()
{
  return kWall;
}

// Sources with the fakes and a 60 s settle time.
faults::NotifySources fake_sources()
{
  faults::NotifySources src;
  src.copy = &fake_copy;
  src.uptime_ms = &fake_uptime;
  src.wall_ms = &fake_wall;
  src.settle_ms = 60000;
  return src;
}

} // namespace

// Fresh output with a stale item, so every test sees it replaced.
void setUp()
{
  g_out.assign(1, notify::Fault{ "stale", "", 1 });
  g_clock = 0;
  g_copy_fails = false;
  g_copies = 0;
}
// Nothing to clean up.
void tearDown() {}

// No entry: the output is empty (the stale item is gone).
void test_empty()
{
  faults::to_notify(nullptr, 0, 5000, kWall, g_out);
  TEST_ASSERT_EQUAL_size_t(0, g_out.size());
}

// One entry: code text, source and first seen = wall - age.
void test_one()
{
  const Entry e = entry(kHeap, "memory", 1000);
  faults::to_notify(&e, 1, 61000, kWall, g_out);
  TEST_ASSERT_EQUAL_size_t(1, g_out.size());
  TEST_ASSERT_EQUAL_STRING("sys.heapLow", g_out[0].code.c_str());
  TEST_ASSERT_EQUAL_STRING("memory", g_out[0].source.c_str());
  TEST_ASSERT_TRUE(g_out[0].first_seen_ms == kWall - 60000);
  TEST_ASSERT_FALSE(g_out[0].held);
  TEST_ASSERT_FALSE(g_out[0].silenced);
}

// 24 entries (the LITE fault_entries) keep their order; a 23-character source is kept whole.
void test_full_table()
{
  std::array<Entry, 24> table;
  for (uint32_t i = 0; i < table.size(); ++i)
  {
    table[i] = entry(i % 2 == 0 ? kHeap : kStack, "abcdefghijklmnopqrstuvw", i);
  }
  faults::to_notify(table.data(), 24, 100, kWall, g_out);
  TEST_ASSERT_EQUAL_size_t(24, g_out.size());
  TEST_ASSERT_EQUAL_STRING("sys.stackLow", g_out[23].code.c_str());
  TEST_ASSERT_EQUAL_STRING("abcdefghijklmnopqrstuvw", g_out[23].source.c_str());
  TEST_ASSERT_TRUE(g_out[23].first_seen_ms == kWall - 77);
}

// millis() wrapped since first seen: uint32 0xFFFFFF00 to 0x100 is 512 ms, never a 49-day age; uptime equal to first
// seen gives the wall time itself.
void test_uptime_wrap()
{
  const Entry e = entry(kHeap, "memory", 0xFFFFFF00u);
  faults::to_notify(&e, 1, 0x100u, kWall, g_out);
  TEST_ASSERT_TRUE(g_out[0].first_seen_ms == kWall - 512);
  faults::to_notify(&e, 1, 0xFFFFFF00u, kWall, g_out);
  TEST_ASSERT_TRUE(g_out[0].first_seen_ms == kWall);
}

// R-8: an instance added by the pass that ran during the copy is not dated 49.7 days back: the clock is read after
// the copy, so its age is 0 and its first seen time is the wall clock.
void test_collect_reads_clock_after_copy()
{
  g_clock = 100000;
  std::array<Entry, 4> buf{};
  bool settled = false;
  faults::collect_notify(fake_sources(), buf.data(), 4, g_out, settled);
  TEST_ASSERT_EQUAL_size_t(1, g_out.size());
  TEST_ASSERT_TRUE(g_out[0].first_seen_ms == kWall);
  TEST_ASSERT_TRUE(settled);
}

// R-9: a failed copy gives an empty list that is not settled (never read as "all cleared").
void test_collect_failed_copy_not_settled()
{
  g_clock = 100000;
  g_copy_fails = true;
  std::array<Entry, 4> buf{};
  bool settled = true;
  faults::collect_notify(fake_sources(), buf.data(), 4, g_out, settled);
  TEST_ASSERT_EQUAL_size_t(0, g_out.size());
  TEST_ASSERT_FALSE(settled);
  TEST_ASSERT_EQUAL_UINT8(1, g_copies);
}

// Settle time: 1 ms short of it not settled, at it settled (the copy adds 7 ms to the fake clock).
void test_collect_settle_boundary()
{
  std::array<Entry, 4> buf{};
  bool settled = true;
  g_clock = 60000 - 7 - 1;
  faults::collect_notify(fake_sources(), buf.data(), 4, g_out, settled);
  TEST_ASSERT_FALSE(settled);
  g_clock = 60000 - 7;
  faults::collect_notify(fake_sources(), buf.data(), 4, g_out, settled);
  TEST_ASSERT_TRUE(settled);
}

// Wall time 0 (clock not set): first seen 0.
void test_clock_not_set()
{
  const Entry e = entry(kHeap, "memory", 1000);
  faults::to_notify(&e, 1, 61000, 0, g_out);
  TEST_ASSERT_TRUE(g_out[0].first_seen_ms == 0);
}

// An entry of a code outside the full catalogue (kNoIndex) is skipped.
void test_unknown_code_skipped()
{
  std::array<Entry, 2> table = { entry(kHeap, "a", 0), entry(kHeap, "b", 0) };
  table[0].code = faults::kNoIndex;
  faults::to_notify(table.data(), 2, 0, kWall, g_out);
  TEST_ASSERT_EQUAL_size_t(1, g_out.size());
  TEST_ASSERT_EQUAL_STRING("b", g_out[0].source.c_str());
}

// Notifier warnings: 0 keeps a ready verdict; 1 makes it degraded with the notify reason; a degraded or critical
// verdict keeps its severity and reason.
void test_notify_warnings_in_verdict()
{
  faults::HealthVerdict v;
  faults::add_notify_warnings(v, 0);
  TEST_ASSERT_EQUAL(static_cast<int>(health_eval::Severity::Ok), static_cast<int>(v.worst));
  TEST_ASSERT_EQUAL_STRING("", v.reason);
  faults::add_notify_warnings(v, 1);
  TEST_ASSERT_EQUAL(static_cast<int>(health_eval::Severity::Degraded), static_cast<int>(v.worst));
  TEST_ASSERT_EQUAL_STRING("notify: ostrzezenia powiadomien (1)", v.reason);
  faults::HealthVerdict d;
  d.worst = health_eval::Severity::Degraded;
  std::strcpy(d.reason, "storage");
  faults::add_notify_warnings(d, 2);
  TEST_ASSERT_EQUAL_STRING("storage", d.reason);
  faults::HealthVerdict c;
  c.worst = health_eval::Severity::Critical;
  std::strcpy(c.reason, "net");
  faults::add_notify_warnings(c, 2);
  TEST_ASSERT_EQUAL(static_cast<int>(health_eval::Severity::Critical), static_cast<int>(c.worst));
  TEST_ASSERT_EQUAL_STRING("net", c.reason);
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_empty);
  RUN_TEST(test_one);
  RUN_TEST(test_full_table);
  RUN_TEST(test_uptime_wrap);
  RUN_TEST(test_clock_not_set);
  RUN_TEST(test_unknown_code_skipped);
  RUN_TEST(test_notify_warnings_in_verdict);
  RUN_TEST(test_collect_reads_clock_after_copy);
  RUN_TEST(test_collect_failed_copy_not_settled);
  RUN_TEST(test_collect_settle_boundary);
  return UNITY_END();
}

// Tests of the port coalescing during the CLU emulation pause (lib/clu/grenton_task_loop/paused_ports.h, Z-1016):
// latest value per port, delivery at the resume only on a change against what Lua saw, second release, discard,
// capacity, and the overflow counting rule.
// Run: bash .claude/skills/openclu-coding/test.sh test_paused_ports

#include <unity.h>

#include <cstdint>
#include <utility>
#include <vector>

#include "paused_ports.h"

using namespace grenton::task_loop;

namespace
{

using Delivered = std::vector<std::pair<std::uint64_t, bool>>;

// Releases `p` and returns what it delivered, in table order.
Delivered release_all(PausedPorts<bool> &p)
{
  Delivered out;
  p.release([&out](std::uint64_t key, bool v) { out.emplace_back(key, v); });
  return out;
}

} // namespace

// Unity hook: every test builds its own table.
void setUp()
{
}

// Unity hook: nothing to release.
void tearDown()
{
}

// Many edges on one port during the pause: only the latest value is delivered, once.
void test_many_edges_deliver_latest_once()
{
  PausedPorts<bool> p(4);
  p.note_seen(1, false);
  for (int i = 0; i < 40; ++i)
  {
    p.record(1, (i % 2) == 0);
  }
  p.record(1, true);
  const Delivered d = release_all(p);
  TEST_ASSERT_EQUAL_UINT32(1, d.size());
  TEST_ASSERT_EQUAL_UINT64(1, d[0].first);
  TEST_ASSERT_TRUE(d[0].second);
}

// A port that ends the pause at the value Lua saw is not delivered.
void test_back_to_seen_value_not_delivered()
{
  PausedPorts<bool> p(4);
  p.note_seen(1, true);
  p.record(1, false);
  p.record(1, true);
  TEST_ASSERT_EQUAL_UINT32(0, release_all(p).size());
}

// A port Lua never saw is delivered.
void test_never_seen_port_delivered()
{
  PausedPorts<bool> p(4);
  p.record(7, false);
  const Delivered d = release_all(p);
  TEST_ASSERT_EQUAL_UINT32(1, d.size());
  TEST_ASSERT_EQUAL_UINT64(7, d[0].first);
  TEST_ASSERT_FALSE(d[0].second);
}

// A port without events during the pause is not delivered.
void test_port_without_events_not_delivered()
{
  PausedPorts<bool> p(4);
  p.note_seen(1, false);
  p.note_seen(2, true);
  p.record(2, false);
  const Delivered d = release_all(p);
  TEST_ASSERT_EQUAL_UINT32(1, d.size());
  TEST_ASSERT_EQUAL_UINT64(2, d[0].first);
}

// A second release delivers nothing.
void test_second_release_empty()
{
  PausedPorts<bool> p(4);
  p.record(1, true);
  TEST_ASSERT_EQUAL_UINT32(1, release_all(p).size());
  TEST_ASSERT_EQUAL_UINT32(0, release_all(p).size());
  TEST_ASSERT_EQUAL_UINT32(0, p.pending());
}

// After the resume the delivered value counts as seen: the next pause ending at it delivers nothing, a new value does.
void test_state_after_resume()
{
  PausedPorts<bool> p(4);
  p.note_seen(1, false);
  p.record(1, true);
  release_all(p);
  p.record(1, true);
  TEST_ASSERT_EQUAL_UINT32(0, release_all(p).size());
  p.record(1, false);
  const Delivered d = release_all(p);
  TEST_ASSERT_EQUAL_UINT32(1, d.size());
  TEST_ASSERT_FALSE(d[0].second);
}

// Discard clears the pending ports and keeps the seen value.
void test_discard()
{
  PausedPorts<bool> p(4);
  p.note_seen(1, false);
  p.record(1, true);
  TEST_ASSERT_EQUAL_UINT32(1, p.pending());
  p.discard();
  TEST_ASSERT_EQUAL_UINT32(0, p.pending());
  p.record(1, false);
  TEST_ASSERT_EQUAL_UINT32(0, release_all(p).size());
}

// Capacity: below and at the limit new ports are taken, above it refused; a known port is always taken.
void test_capacity()
{
  PausedPorts<bool> p(2);
  TEST_ASSERT_TRUE(p.record(1, true));
  TEST_ASSERT_TRUE(p.note_seen(2, true));
  TEST_ASSERT_FALSE(p.record(3, true));
  TEST_ASSERT_FALSE(p.note_seen(3, true));
  TEST_ASSERT_TRUE(p.record(2, false));
  TEST_ASSERT_EQUAL_UINT32(2, release_all(p).size());
}

// Refused posts count toward the overflow fault only outside the pause.
void test_counts_port_overflow()
{
  TEST_ASSERT_TRUE(counts_port_overflow(false));
  TEST_ASSERT_FALSE(counts_port_overflow(true));
}

// Runs the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_many_edges_deliver_latest_once);
  RUN_TEST(test_back_to_seen_value_not_delivered);
  RUN_TEST(test_never_seen_port_delivered);
  RUN_TEST(test_port_without_events_not_delivered);
  RUN_TEST(test_second_release_empty);
  RUN_TEST(test_state_after_resume);
  RUN_TEST(test_discard);
  RUN_TEST(test_capacity);
  RUN_TEST(test_counts_port_overflow);
  return UNITY_END();
}

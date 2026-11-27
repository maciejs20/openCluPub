// Unit tests for the GATE ALARM command queue (lib/clu/clu_bewave_map/src/bewave_queue.h).
// Run: bash .claude/skills/openclu-coding/test.sh test_bewave_queue

#include "bewave_queue.h"

#include <unity.h>

#include <memory>

using namespace bewave_map;

namespace
{

constexpr std::uint16_t kDepth = 16;
constexpr std::uint8_t kPerS = 2;
constexpr std::uint32_t kUnconfirmed = 5000;

std::unique_ptr<Queue> g_q;
std::int8_t g_value = -1; // mapped value returned to watch()

// Value callback for watch().
std::int8_t value_of(const Command &)
{
  return g_value;
}

// Output command on device `nr`.
Command out(std::uint16_t nr, Action a = Action::SwitchOn)
{
  return Command{TargetKind::Output, nr, a};
}

// take_ready + mark_sent; returns take_ready.
bool send(std::uint32_t now, Command &c)
{
  if (!g_q->take_ready(now, c))
  {
    return false;
  }
  g_q->mark_sent(c, now);
  return true;
}

} // namespace

// Fresh queue and unknown value before every test.
void setUp()
{
  g_q = std::make_unique<Queue>(kDepth, kPerS, kUnconfirmed);
  g_value = -1;
}

// Releases the queue.
void tearDown()
{
  g_q.reset();
}

// A newer command for the same target replaces the pending one; the last one is sent.
void test_coalescing_keeps_last()
{
  TEST_ASSERT_EQUAL(PushResult::Queued, g_q->push(out(5, Action::SwitchOn)));
  TEST_ASSERT_EQUAL(PushResult::Coalesced, g_q->push(out(5, Action::SwitchOff)));
  TEST_ASSERT_EQUAL(1, g_q->size());
  TEST_ASSERT_EQUAL(1, g_q->counters().coalesced);
  Command c;
  TEST_ASSERT_TRUE(send(0, c));
  TEST_ASSERT_EQUAL(Action::SwitchOff, c.action);
  TEST_ASSERT_FALSE(send(0, c));
}

// Same Nr on another kind is another target.
void test_kinds_are_separate_targets()
{
  g_q->push(out(5));
  g_q->push(Command{TargetKind::Zone, 5, Action::Arm});
  TEST_ASSERT_EQUAL(2, g_q->size());
}

// Two per target per second: the third at 999 ms is held and released at 1000 ms.
void test_two_per_second()
{
  Command c;
  g_q->push(out(5));
  TEST_ASSERT_TRUE(send(0, c));
  g_q->push(out(5));
  TEST_ASSERT_TRUE(send(0, c));
  g_q->push(out(5));
  TEST_ASSERT_FALSE(send(999, c));
  TEST_ASSERT_EQUAL(1, g_q->size());
  TEST_ASSERT_TRUE(send(1000, c));
  TEST_ASSERT_EQUAL(3, g_q->counters().sent);
}

// A held target does not block another target behind it.
void test_held_does_not_block_other_target()
{
  Command c;
  for (int i = 0; i < 2; ++i)
  {
    g_q->push(out(5));
    send(0, c);
  }
  g_q->push(out(5));
  g_q->push(out(6));
  TEST_ASSERT_TRUE(send(1, c));
  TEST_ASSERT_EQUAL(6, c.nr);
  TEST_ASSERT_EQUAL(1, g_q->size());
}

// A released command that is not published does not count against the rate.
void test_unpublished_release_not_counted()
{
  Command c;
  for (int i = 0; i < 3; ++i)
  {
    g_q->push(out(5));
    TEST_ASSERT_TRUE(g_q->take_ready(0, c));
  }
  TEST_ASSERT_EQUAL(0, g_q->counters().sent);
}

// Depth 16 accepted, the 17th distinct target refused; a pending target still coalesces.
void test_depth_16_17()
{
  for (std::uint16_t i = 1; i <= kDepth; ++i)
  {
    TEST_ASSERT_FALSE(g_q->full_for(out(i)));
    TEST_ASSERT_EQUAL(PushResult::Queued, g_q->push(out(i)));
  }
  TEST_ASSERT_TRUE(g_q->full_for(out(17)));
  TEST_ASSERT_EQUAL(PushResult::Full, g_q->push(out(17)));
  TEST_ASSERT_FALSE(g_q->full_for(out(3)));
  TEST_ASSERT_EQUAL(PushResult::Coalesced, g_q->push(out(3)));
}

// Value still different at unconfirmed_ms - 1: not counted; at unconfirmed_ms: counted once.
void test_unconfirmed_boundary()
{
  Command c;
  g_q->push(out(5, Action::SwitchOn));
  send(100, c);
  g_value = 0;
  g_q->watch(100 + kUnconfirmed - 1, value_of);
  TEST_ASSERT_EQUAL(0, g_q->counters().unconfirmed);
  g_q->watch(100 + kUnconfirmed, value_of);
  TEST_ASSERT_EQUAL(1, g_q->counters().unconfirmed);
  g_q->watch(100 + 2 * kUnconfirmed, value_of);
  TEST_ASSERT_EQUAL(1, g_q->counters().unconfirmed);
}

// The expected value within the time confirms; no count later.
void test_confirmed_in_time()
{
  Command c;
  g_q->push(Command{TargetKind::Zone, 1, Action::Disarm});
  send(0, c);
  g_value = 1;
  g_q->watch(10, value_of);
  g_value = 0;
  g_q->watch(20, value_of);
  g_value = 1;
  g_q->watch(kUnconfirmed + 1, value_of);
  TEST_ASSERT_EQUAL(0, g_q->counters().unconfirmed);
}

// A value already equal at release counts as confirmed.
void test_already_equal_confirmed()
{
  Command c;
  g_value = 1;
  g_q->push(Command{TargetKind::Zone, 1, Action::Arm});
  send(0, c);
  g_q->watch(0, value_of);
  g_value = 0;
  g_q->watch(kUnconfirmed, value_of);
  TEST_ASSERT_EQUAL(0, g_q->counters().unconfirmed);
}

// Scene START is never counted unconfirmed.
void test_scene_not_counted()
{
  Command c;
  g_q->push(Command{TargetKind::Scene, 201, Action::SwitchOn});
  send(0, c);
  g_q->watch(kUnconfirmed * 2, value_of);
  TEST_ASSERT_EQUAL(0, g_q->counters().unconfirmed);
}

// Expected values: Arm/SwitchOn 1, Disarm/SwitchOff 0.
void test_expected_values()
{
  TEST_ASSERT_EQUAL(1, Queue::expected(Action::Arm));
  TEST_ASSERT_EQUAL(1, Queue::expected(Action::SwitchOn));
  TEST_ASSERT_EQUAL(0, Queue::expected(Action::Disarm));
  TEST_ASSERT_EQUAL(0, Queue::expected(Action::SwitchOff));
}

// restore: a taken command goes back to the head, not counted; the next take returns it before older ones.
void test_restore_puts_back_at_head()
{
  g_q->push(out(1));
  g_q->push(out(2));
  Command c;
  TEST_ASSERT_TRUE(g_q->take_ready(0, c));
  TEST_ASSERT_EQUAL(1, c.nr);
  g_q->restore(c);
  TEST_ASSERT_EQUAL(2, g_q->size());
  TEST_ASSERT_EQUAL(0, g_q->counters().sent);
  TEST_ASSERT_EQUAL(0, g_q->counters().coalesced);
  TEST_ASSERT_TRUE(g_q->take_ready(0, c));
  TEST_ASSERT_EQUAL(1, c.nr);
}

// restore: a newer pending command of the same target wins; the restored one is dropped silently.
void test_restore_newer_pending_wins()
{
  g_q->push(out(1, Action::SwitchOn));
  Command c;
  TEST_ASSERT_TRUE(g_q->take_ready(0, c));
  g_q->push(out(1, Action::SwitchOff));
  g_q->restore(c);
  TEST_ASSERT_EQUAL(1, g_q->size());
  TEST_ASSERT_TRUE(g_q->take_ready(0, c));
  TEST_ASSERT_EQUAL(Action::SwitchOff, c.action);
}

// Runs the queue tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_coalescing_keeps_last);
  RUN_TEST(test_kinds_are_separate_targets);
  RUN_TEST(test_two_per_second);
  RUN_TEST(test_held_does_not_block_other_target);
  RUN_TEST(test_unpublished_release_not_counted);
  RUN_TEST(test_depth_16_17);
  RUN_TEST(test_unconfirmed_boundary);
  RUN_TEST(test_confirmed_in_time);
  RUN_TEST(test_already_equal_confirmed);
  RUN_TEST(test_scene_not_counted);
  RUN_TEST(test_expected_values);
  RUN_TEST(test_restore_puts_back_at_head);
  RUN_TEST(test_restore_newer_pending_wins);
  return UNITY_END();
}

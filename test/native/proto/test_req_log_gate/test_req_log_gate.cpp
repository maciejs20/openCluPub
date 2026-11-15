// Native tests of the unanswered req: log rate limit (lib/proto/grenton_proto/req_log_gate.h, Z-862 audit A3-06).
// Run: bash .claude/skills/openclu-coding/test.sh proto/test_req_log_gate

#include <unity.h>

#include "req_log_gate.h"

using grenton::proto::ReqLogDecision;
using grenton::proto::ReqLogGate;

// Unity hook: every test builds its own gate.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// The first unanswered req: is logged with no repeats to report.
void test_first_is_logged()
{
  ReqLogGate gate;
  const ReqLogDecision d = gate.on_unanswered("lua error", "x", "body");
  TEST_ASSERT_TRUE(d.log);
  TEST_ASSERT_EQUAL_UINT32(0, d.repeats);
}

// The same reason, detail and body again: not logged, counted; the second and third repeat too.
void test_same_condition_counted_not_logged()
{
  ReqLogGate gate;
  gate.on_unanswered("lua error", "x", "body");
  TEST_ASSERT_FALSE(gate.on_unanswered("lua error", "x", "body").log);
  const ReqLogDecision d = gate.on_unanswered("lua error", "x", "body");
  TEST_ASSERT_FALSE(d.log);
  TEST_ASSERT_EQUAL_UINT32(0, d.repeats);
}

// A changed reason, detail or body is logged and reports the repeats of the previous condition once.
void test_changed_condition_logged_with_repeats()
{
  ReqLogGate gate;
  gate.on_unanswered("lua error", "x", "body");
  gate.on_unanswered("lua error", "x", "body");
  gate.on_unanswered("lua error", "x", "body");
  ReqLogDecision d = gate.on_unanswered("lua error", "x", "body2");
  TEST_ASSERT_TRUE(d.log);
  TEST_ASSERT_EQUAL_UINT32(2, d.repeats);
  d = gate.on_unanswered("lua error", "y", "body2");
  TEST_ASSERT_TRUE(d.log);
  TEST_ASSERT_EQUAL_UINT32(0, d.repeats);
  d = gate.on_unanswered("too long", "y", "body2");
  TEST_ASSERT_TRUE(d.log);
  TEST_ASSERT_EQUAL_UINT32(0, d.repeats);
}

// Field boundaries count: "ab"+"c" is not the same condition as "a"+"bc".
void test_field_boundaries_differ()
{
  ReqLogGate gate;
  gate.on_unanswered("ab", "c", "");
  TEST_ASSERT_TRUE(gate.on_unanswered("a", "bc", "").log);
}

// An answered req: returns the unlogged repeats and resets: the same condition is logged again afterwards, and a
// second answer returns 0.
void test_answer_resets()
{
  ReqLogGate gate;
  TEST_ASSERT_EQUAL_UINT32(0, gate.on_answered());
  gate.on_unanswered("lua error", "", "body");
  gate.on_unanswered("lua error", "", "body");
  TEST_ASSERT_EQUAL_UINT32(1, gate.on_answered());
  TEST_ASSERT_EQUAL_UINT32(0, gate.on_answered());
  const ReqLogDecision d = gate.on_unanswered("lua error", "", "body");
  TEST_ASSERT_TRUE(d.log);
  TEST_ASSERT_EQUAL_UINT32(0, d.repeats);
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_first_is_logged);
  RUN_TEST(test_same_condition_counted_not_logged);
  RUN_TEST(test_changed_condition_logged_with_repeats);
  RUN_TEST(test_field_boundaries_differ);
  RUN_TEST(test_answer_resets);
  return UNITY_END();
}

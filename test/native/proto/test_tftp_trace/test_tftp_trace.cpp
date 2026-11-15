// Native tests of the per-transaction TFTP trace (lib/proto/tftp_server/tftp_trace.h, Z-862 audit A3-07).
// Run: bash .claude/skills/openclu-coding/test.sh proto/test_tftp_trace

#include <unity.h>

#include "tftp_trace.h"

// Unity hook: every test builds its own trace.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// RRQ and WRQ get a line, an ERROR answer gets a line, DATA/ACK traffic does not.
void test_line_per_request_and_error()
{
  tftp::TransferTrace t;
  TEST_ASSERT_TRUE(t.on_packet(tftp::kTraceOpRrq, 3));
  TEST_ASSERT_TRUE(t.on_packet(tftp::kTraceOpWrq, 4));
  TEST_ASSERT_FALSE(t.on_packet(4, 3));
  TEST_ASSERT_FALSE(t.on_packet(3, 4));
  TEST_ASSERT_FALSE(t.on_packet(4, 0));
  TEST_ASSERT_TRUE(t.on_packet(3, tftp::kTraceOpError));
  TEST_ASSERT_FALSE(t.on_packet(0, 0));
}

// The summary comes once, when an open transaction ended, with the packets in and the answers out; then counts reset.
void test_summary_once_at_end()
{
  tftp::TransferTrace t;
  TEST_ASSERT_FALSE(t.after(false).has_value());
  t.on_packet(tftp::kTraceOpRrq, 3);
  TEST_ASSERT_FALSE(t.after(true).has_value());
  t.on_packet(4, 3);
  t.on_packet(4, 0);
  TEST_ASSERT_FALSE(t.after(true).has_value());
  const auto done = t.after(false);
  TEST_ASSERT_TRUE(done.has_value());
  TEST_ASSERT_EQUAL_UINT32(3, done->in);
  TEST_ASSERT_EQUAL_UINT32(2, done->out);
  TEST_ASSERT_FALSE(t.after(false).has_value());
  t.on_packet(tftp::kTraceOpWrq, 4);
  t.after(true);
  const auto next = t.after(false);
  TEST_ASSERT_TRUE(next.has_value());
  TEST_ASSERT_EQUAL_UINT32(1, next->in);
  TEST_ASSERT_EQUAL_UINT32(1, next->out);
}

// Runs the tests.
// A transaction replaced inside one packet: its own counts come at once, the request counts for the next one (Z-888).
void test_replaced_transaction_keeps_both_summaries()
{
  tftp::TransferTrace t;
  t.on_packet(tftp::kTraceOpWrq, 4);
  t.after(true);
  t.on_packet(3, 4);
  t.after(true);
  const auto first = t.on_replaced();
  TEST_ASSERT_TRUE(first.has_value());
  TEST_ASSERT_EQUAL_UINT32(2, first->in);
  TEST_ASSERT_EQUAL_UINT32(2, first->out);
  TEST_ASSERT_TRUE(t.on_packet(tftp::kTraceOpWrq, 4));
  TEST_ASSERT_FALSE(t.after(true).has_value());
  const auto second = t.after(false);
  TEST_ASSERT_TRUE(second.has_value());
  TEST_ASSERT_EQUAL_UINT32(1, second->in);
  TEST_ASSERT_EQUAL_UINT32(1, second->out);
}

// Without an open transaction a replacement has no summary, also on a second call.
void test_replaced_without_open_transaction_is_empty()
{
  tftp::TransferTrace t;
  TEST_ASSERT_FALSE(t.on_replaced().has_value());
  t.on_packet(tftp::kTraceOpWrq, 4);
  t.after(true);
  TEST_ASSERT_TRUE(t.on_replaced().has_value());
  TEST_ASSERT_FALSE(t.on_replaced().has_value());
}

// Runs the trace tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_line_per_request_and_error);
  RUN_TEST(test_summary_once_at_end);
  RUN_TEST(test_replaced_transaction_keeps_both_summaries);
  RUN_TEST(test_replaced_without_open_transaction_is_empty);
  return UNITY_END();
}

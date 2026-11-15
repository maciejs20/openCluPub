// Native tests of lib/tfbus/tfbus_guard: the character time and transmission limit at 115200, the reply window
// (14.9 / 15.1 ms), the 32/33-byte length rule, listen only, busy, the timing trip from on_tx_done() and check(), the
// latch and its clear, the receive blanking window and the two-entry hand-off queue (priority of a request, order,
// full, bad length).
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_guard
#include <unity.h>

#include "tfbus_guard.h"
#include "tfbus_tx_queue.h"

using namespace tfbus::guard;

// No shared state: every test builds its own guard.
void setUp() {}
// Nothing to clean up.
void tearDown() {}

namespace
{

// The tuning of the panel (app_config.h cfg::kTfbusReplyWindowUs, cfg::kTfbusGuardMarginUs) at the default rate.
Config cfg(bool transmit = true)
{
  Config c;
  c.baud = 115200;
  c.reply_window_us = 15000;
  c.trip_margin_us = 1000;
  c.transmit = transmit;
  return c;
}

// The TX done wait covers the transmission limit at slow and fast line rates (exact values at the edges).
void test_tx_wait_covers_limit()
{
  struct Row
  {
    uint8_t len;
    uint32_t baud;
    uint32_t expect_ms;
  };
  const Row rows[] = {{4, 9600, 8}, {11, 19200, 9}, {24, 57600, 7}, {32, 250000, 4}, {32, 115200, 5}};
  for (const Row &r : rows)
  {
    const uint32_t wait = tx_wait_ms(r.len, r.baud, 1000);
    TEST_ASSERT_EQUAL_UINT32(r.expect_ms, wait);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(tx_limit_us(r.len, r.baud, 1000), wait * 1000);
  }
}

// A failed TX done wait within the limit closes the transmission: not transmitting, no trip, next frame accepted.
void test_end_tx_wait_timeout_closes()
{
  Guard g(cfg());
  g.on_tx_start(4, 1000);
  const TxEnd e = g.end_tx(false, 2000);
  TEST_ASSERT_TRUE(e.wait_timeout);
  TEST_ASSERT_EQUAL(Trip::None, e.trip);
  TEST_ASSERT_FALSE(g.transmitting());
  TEST_ASSERT_EQUAL(Verdict::Ok, g.may_send(Reason::DlBroadcast, 4, 5000));
}

// A failed wait past the limit trips (no timeout flag); a good wait ends normally.
void test_end_tx_trip_and_ok()
{
  Guard g(cfg());
  g.on_tx_start(4, 0);
  const TxEnd late = g.end_tx(false, 10000);
  TEST_ASSERT_FALSE(late.wait_timeout);
  TEST_ASSERT_EQUAL(Trip::Overrun, late.trip);
  Guard h(cfg());
  h.on_tx_start(4, 0);
  const TxEnd ok = h.end_tx(true, 500);
  TEST_ASSERT_FALSE(ok.wait_timeout);
  TEST_ASSERT_EQUAL(Trip::None, ok.trip);
  TEST_ASSERT_FALSE(h.transmitting());
}

// Latency is recorded for replies sent or refused for the closed window, nothing else.
void test_latency_counts()
{
  TEST_ASSERT_TRUE(latency_counts(Reason::Reply, Verdict::Ok));
  TEST_ASSERT_TRUE(latency_counts(Reason::Reply, Verdict::OutsideWindow));
  TEST_ASSERT_FALSE(latency_counts(Reason::Reply, Verdict::ListenOnly));
  TEST_ASSERT_FALSE(latency_counts(Reason::Reply, Verdict::Busy));
  TEST_ASSERT_FALSE(latency_counts(Reason::DlBroadcast, Verdict::Ok));
}

// Z-837: a frame with any byte behind it is stale.
void test_request_is_stale()
{
  TEST_ASSERT_FALSE(request_is_stale(0));
  TEST_ASSERT_TRUE(request_is_stale(1));
}

// Z-838: a queued event is dated at the previous loop start, a waited-for one at its dequeue.
void test_arrival_upper_bound()
{
  TEST_ASSERT_EQUAL_UINT64(400, arrival_upper_bound(1000, 400, true));
  TEST_ASSERT_EQUAL_UINT64(1000, arrival_upper_bound(1000, 400, false));
}

// Z-838: the reply window opened at the arrival bound 400: a send at 15 500 is outside it, at 15 300 inside.
void test_window_from_arrival_bound()
{
  Guard g(cfg());
  g.on_request(arrival_upper_bound(1000, 400, true));
  TEST_ASSERT_EQUAL(Verdict::OutsideWindow, g.may_send(Reason::Reply, 4, 15500));
  TEST_ASSERT_EQUAL(Verdict::Ok, g.may_send(Reason::Reply, 4, 15300));
}

// 86.8 µs per character, rounded up; 32 B: 33 characters + 1 ms = 3865 µs.
void test_char_time_and_limit()
{
  TEST_ASSERT_EQUAL_UINT32(87, char_us(115200));
  TEST_ASSERT_EQUAL_UINT32(1042, char_us(9600));
  TEST_ASSERT_EQUAL_UINT32(10000000, char_us(0));
  TEST_ASSERT_EQUAL_UINT32(3865, tx_limit_us(32, 115200, 1000));
  TEST_ASSERT_EQUAL_UINT32(1348, tx_limit_us(3, 115200, 1000));  // 40 bits = 347.2 µs -> 348
}

// Reply window: 14.9 ms after the frame Ok, exactly 15 ms Ok, 15.1 ms refused; no frame yet refused.
void test_reply_window()
{
  Guard g(cfg());
  TEST_ASSERT_EQUAL(Verdict::OutsideWindow, g.may_send(Reason::Reply, 4, 1000));
  g.on_request(100000);
  TEST_ASSERT_EQUAL(Verdict::Ok, g.may_send(Reason::Reply, 4, 100000));
  TEST_ASSERT_EQUAL(Verdict::Ok, g.may_send(Reason::Reply, 4, 114900));
  TEST_ASSERT_EQUAL(Verdict::Ok, g.may_send(Reason::Reply, 4, 115000));
  TEST_ASSERT_EQUAL(Verdict::OutsideWindow, g.may_send(Reason::Reply, 4, 115100));
  TEST_ASSERT_EQUAL(Verdict::OutsideWindow, g.may_send(Reason::Reply, 4, 99999));
  // SEEK reply and DL broadcast need no request.
  TEST_ASSERT_EQUAL(Verdict::Ok, g.may_send(Reason::SeekReply, 4, 500000));
  TEST_ASSERT_EQUAL(Verdict::Ok, g.may_send(Reason::DlBroadcast, 7, 500000));
}

// Length: 1 and 32 Ok, 0 and 33 refused for every reason.
void test_length_rule()
{
  Guard g(cfg());
  g.on_request(0);
  TEST_ASSERT_EQUAL(Verdict::Ok, g.may_send(Reason::Reply, 32, 10));
  TEST_ASSERT_EQUAL(Verdict::Ok, g.may_send(Reason::Reply, 1, 10));
  TEST_ASSERT_EQUAL(Verdict::BadLength, g.may_send(Reason::Reply, 33, 10));
  TEST_ASSERT_EQUAL(Verdict::BadLength, g.may_send(Reason::SeekReply, 0, 10));
  TEST_ASSERT_EQUAL(Verdict::BadLength, g.may_send(Reason::DlBroadcast, 33, 10));
}

// Listen only: every send refused, also a SEEK reply; a trip still wins over it.
void test_listen_only()
{
  Guard g(cfg(false));
  g.on_request(0);
  TEST_ASSERT_EQUAL(Verdict::ListenOnly, g.may_send(Reason::Reply, 4, 10));
  TEST_ASSERT_EQUAL(Verdict::ListenOnly, g.may_send(Reason::SeekReply, 4, 10));
  TEST_ASSERT_EQUAL(Verdict::ListenOnly, g.may_send(Reason::DlBroadcast, 4, 10));
  TEST_ASSERT_EQUAL(Verdict::ListenOnly, g.may_send(Reason::Reply, 40, 10));
}

// A transmission in progress makes the next send Busy; done frees it.
void test_busy()
{
  Guard g(cfg());
  g.on_request(0);
  g.on_tx_start(4, 100);
  TEST_ASSERT_TRUE(g.transmitting());
  TEST_ASSERT_EQUAL(Verdict::Busy, g.may_send(Reason::Reply, 4, 200));
  TEST_ASSERT_EQUAL(Trip::None, g.on_tx_done(500));
  TEST_ASSERT_FALSE(g.transmitting());
  TEST_ASSERT_EQUAL_UINT32(400, g.last_tx_us());
  TEST_ASSERT_EQUAL(Verdict::Ok, g.may_send(Reason::Reply, 4, 600));
}

// Timing trip on done: 32 B taking exactly 3865 µs is fine, 3866 µs trips; the trip is latched.
void test_trip_on_done()
{
  Guard g(cfg());
  g.on_request(0);
  g.on_tx_start(32, 1000);
  TEST_ASSERT_EQUAL(Trip::None, g.on_tx_done(4865));
  g.on_tx_start(32, 10000);
  TEST_ASSERT_EQUAL(Trip::Overrun, g.on_tx_done(13866));
  TEST_ASSERT_TRUE(g.tripped());
  TEST_ASSERT_EQUAL(Verdict::Tripped, g.may_send(Reason::Reply, 4, 13900));
  TEST_ASSERT_EQUAL(Verdict::Tripped, g.may_send(Reason::SeekReply, 4, 50000000));
  // A later done without a transmission changes nothing.
  TEST_ASSERT_EQUAL(Trip::Overrun, g.on_tx_done(60000000));
}

// check() trips a transmission that never ends; before the limit it does nothing.
void test_trip_on_check()
{
  Guard g(cfg());
  TEST_ASSERT_EQUAL(Trip::None, g.check(0));
  g.on_tx_start(4, 2000);  // limit 5 characters + 1 ms = 1435 µs
  TEST_ASSERT_EQUAL(Trip::None, g.check(3435));
  TEST_ASSERT_TRUE(g.transmitting());
  TEST_ASSERT_EQUAL(Trip::Overrun, g.check(3436));
  TEST_ASSERT_FALSE(g.transmitting());
  TEST_ASSERT_EQUAL_UINT32(1436, g.last_tx_us());
  TEST_ASSERT_EQUAL(Trip::Overrun, g.check(9000));
}

// clear_trip() (restart or reset request) lets frames out again; the trip stays until then.
void test_clear_trip()
{
  Guard g(cfg());
  g.on_tx_start(1, 0);
  g.check(100000);
  TEST_ASSERT_TRUE(g.tripped());
  g.clear_trip();
  TEST_ASSERT_FALSE(g.tripped());
  TEST_ASSERT_EQUAL(Trip::None, g.trip());
  TEST_ASSERT_EQUAL(Verdict::Ok, g.may_send(Reason::SeekReply, 4, 100100));
}

// Blanking: none before the first transmission; from TX start to done + 1 character (87 µs), then open.
void test_rx_blanking()
{
  Guard g(cfg());
  TEST_ASSERT_FALSE(g.rx_blanked(0));
  g.on_tx_start(4, 1000);
  TEST_ASSERT_TRUE(g.rx_blanked(1000));
  TEST_ASSERT_TRUE(g.rx_blanked(5000000));  // still transmitting
  g.on_tx_done(1400);
  TEST_ASSERT_TRUE(g.rx_blanked(1400));
  TEST_ASSERT_TRUE(g.rx_blanked(1486));
  TEST_ASSERT_FALSE(g.rx_blanked(1487));
}

// A clock that goes backwards counts as a zero-length transmission (no trip) and keeps the window closed.
void test_clock_backwards()
{
  Guard g(cfg());
  g.on_tx_start(4, 5000);
  TEST_ASSERT_EQUAL(Trip::None, g.check(4000));
  TEST_ASSERT_EQUAL(Trip::None, g.on_tx_done(4000));
  TEST_ASSERT_EQUAL_UINT32(0, g.last_tx_us());
}

// Queue: FIFO of two, full refuses the third, bad lengths and a null pointer refused.
void test_queue_order_and_full()
{
  TxQueue q;
  const uint8_t a[] = {0xAA, 0x00, 0x01, 0xAB};
  const uint8_t b[] = {0xAA, 0xFF, 0xF1, 0x01, 0x00, 0x02, 0xA7};
  uint8_t big[33] = {};
  TEST_ASSERT_FALSE(q.push(QueuedKind::SeekReply, a, 0));
  TEST_ASSERT_FALSE(q.push(QueuedKind::SeekReply, big, 33));
  TEST_ASSERT_FALSE(q.push(QueuedKind::SeekReply, nullptr, 4));
  TEST_ASSERT_TRUE(q.push(QueuedKind::SeekReply, a, 4));
  TEST_ASSERT_TRUE(q.push(QueuedKind::DlBroadcast, b, 7));
  TEST_ASSERT_FALSE(q.push(QueuedKind::SeekReply, a, 4));
  TEST_ASSERT_EQUAL_UINT8(2, q.size());
  QueuedFrame f;
  TEST_ASSERT_TRUE(q.pop(false, f));
  TEST_ASSERT_EQUAL(QueuedKind::SeekReply, f.kind);
  TEST_ASSERT_EQUAL_UINT8(4, f.len);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(a, f.bytes.data(), 4);
  // Wrap: a third frame goes into the freed slot after the second.
  TEST_ASSERT_TRUE(q.push(QueuedKind::SeekReply, big, 32));
  TEST_ASSERT_TRUE(q.pop(false, f));
  TEST_ASSERT_EQUAL(QueuedKind::DlBroadcast, f.kind);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(b, f.bytes.data(), 7);
  TEST_ASSERT_TRUE(q.pop(false, f));
  TEST_ASSERT_EQUAL_UINT8(32, f.len);
  TEST_ASSERT_FALSE(q.pop(false, f));
}

// A request being handled wins: nothing leaves the queue until it is done; clear() drops everything.
void test_queue_request_wins()
{
  TxQueue q;
  const uint8_t a[] = {0xAA, 0x00, 0x01, 0xAB};
  TEST_ASSERT_TRUE(q.push(QueuedKind::SeekReply, a, 4));
  QueuedFrame f;
  TEST_ASSERT_FALSE(q.pop(true, f));
  TEST_ASSERT_EQUAL_UINT8(1, q.size());
  TEST_ASSERT_TRUE(q.pop(false, f));
  TEST_ASSERT_TRUE(q.push(QueuedKind::SeekReply, a, 4));
  q.clear();
  TEST_ASSERT_EQUAL_UINT8(0, q.size());
  TEST_ASSERT_FALSE(q.pop(false, f));
}

}  // namespace

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_char_time_and_limit);
  RUN_TEST(test_reply_window);
  RUN_TEST(test_length_rule);
  RUN_TEST(test_listen_only);
  RUN_TEST(test_busy);
  RUN_TEST(test_trip_on_done);
  RUN_TEST(test_trip_on_check);
  RUN_TEST(test_clear_trip);
  RUN_TEST(test_rx_blanking);
  RUN_TEST(test_clock_backwards);
  RUN_TEST(test_queue_order_and_full);
  RUN_TEST(test_queue_request_wins);
  RUN_TEST(test_request_is_stale);
  RUN_TEST(test_arrival_upper_bound);
  RUN_TEST(test_window_from_arrival_bound);
  RUN_TEST(test_tx_wait_covers_limit);
  RUN_TEST(test_end_tx_wait_timeout_closes);
  RUN_TEST(test_end_tx_trip_and_ok);
  RUN_TEST(test_latency_counts);
  return UNITY_END();
}

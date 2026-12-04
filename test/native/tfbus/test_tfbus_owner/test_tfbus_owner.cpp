// Native tests of the owner rules (lib/tfbus/tfbus_link tfbus_owner.h) that the tfbus task runs: bytes dropped while
// the model is not running, the restart of model and link on a reset request (link at the model's tick 0; without a
// model at the reset time), the link poll skipped while the model's main loop is blocked (Z-820: no SEEK reply, then
// the due reply at once when the block ends), the model poll and the wait until the next deadline.  With the real
// SmartPanel model (cleaning mode 0x31 sub 0x1E blocks its main loop) and with a test model whose block is a flag;
// a frame completed while more received bytes wait is dropped unapplied and unanswered (Z-837).
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_owner
#include <unity.h>

#include <memory>

#include "../../support/sp_rig.h"
#include "tfbus_listen_module.h"
#include "tfbus_owner.h"

using namespace sprig;

void setUp() {}
void tearDown() {}

namespace
{

// A type model whose timers are fields: running from `origin`, blocked by a flag, its next deadline fixed; it
// answers nothing (as the listen module) and counts resets and polls.
struct FlagModel final : tl::TypeModel
{
  bool blocked = false;
  uint32_t origin = 0;
  uint32_t next_ms = 1000;
  int resets = 0;
  int polls = 0;
  uint32_t reset_at = 0;

  // No STATUS reply.
  bool on_status(bool, tl::Frame &) noexcept override { return false; }
  // No records.
  tl::RecordResult on_record(const tl::Record &) noexcept override { return tl::RecordResult::Unknown; }
  // No type-only requests.
  bool on_request(uint8_t, const uint8_t *, uint8_t, uint32_t, tl::Frame &) noexcept override { return false; }
  // FORCEASK, DL events, receive activity: nothing.
  void on_forceask() noexcept override {}
  void on_dl_event(uint16_t, uint8_t) noexcept override {}
  bool hub() const noexcept override { return false; }
  void on_rx_activity() noexcept override {}
  // Never a restart on contact.
  bool on_contact(uint32_t) noexcept override { return false; }
  // Restart: tick 0 five ms later, counted.
  void reset(uint32_t now_ms) noexcept override
  {
    ++resets;
    reset_at = now_ms;
    origin = now_ms + 5;
  }
  // Running from the origin on.
  bool running(uint32_t now_ms) const noexcept override { return static_cast<int32_t>(now_ms - origin) >= 0; }
  // The origin.
  uint32_t tick_origin() const noexcept override { return origin; }
  // Counts the polls.
  void poll(uint32_t, tl::ReplySink &) noexcept override { ++polls; }
  // The fixed deadline.
  uint32_t ms_to_next_poll(uint32_t) const noexcept override { return next_ms; }
  // The flag.
  bool main_loop_blocked() const noexcept override { return blocked; }
  // The owner's clock at each byte (kept to check it reaches the model before the link).
  void set_time(uint32_t now_ms) noexcept override
  {
    time_at = now_ms;
    ++times;
  }
  uint32_t time_at = 0;
  int times = 0;
};

// What one fed frame caused: the frames sent and whether a reset request came.
struct Fed
{
  std::vector<Bytes> sent;
  bool reset = false;
};

// Feeds a frame through the owner at `at`.
Fed feed(tl::Owner &owner, Sink &sink, const Bytes &frame, uint32_t at)
{
  sink.sent.clear();
  Fed f;
  for (const uint8_t b : frame)
  {
    f.reset = owner.on_byte(b, at).reset_request || f.reset;
  }
  f.sent = sink.sent;
  sink.sent.clear();
  return f;
}

// The SEEK broadcast and RESET broadcast.
Bytes seek() { return with_xor({0xAA, 0xFF, 0x08}); }
Bytes reset_frame() { return with_xor({0xAA, 0xFF, 0x07}); }

// Before tick 0 no byte reaches the link (no reply, empty Outcome); from tick 0 on the PING is answered.
void test_bytes_dropped_before_tick0()
{
  Sink sink;
  FlagModel m;
  m.origin = 100;
  tl::Link link(kSn, tl::kIdentitySmartPanel, m, sink, m.origin);
  tl::Owner owner(link, &m);
  const Bytes ping = with_xor({0xAA, 0xFF, 0x01});
  const tl::Outcome o = owner.on_byte(0xAA, 99);
  TEST_ASSERT_FALSE(o.frame);
  TEST_ASSERT_EQUAL_UINT32(0, feed(owner, sink, ping, 99).sent.size());
  TEST_ASSERT_EQUAL_UINT32(1, feed(owner, sink, ping, 100).sent.size());
}

// Every byte the link gets brings the owner's clock to the model first (TypeModel::set_time); a byte dropped before
// tick 0 does not.
void test_model_gets_time_of_each_byte()
{
  Sink sink;
  FlagModel m;
  m.origin = 100;
  tl::Link link(kSn, tl::kIdentitySmartPanel, m, sink, m.origin);
  tl::Owner owner(link, &m);
  owner.on_byte(0xAA, 99);
  TEST_ASSERT_EQUAL_INT(0, m.times);
  owner.on_byte(0xAA, 150);
  TEST_ASSERT_EQUAL_INT(1, m.times);
  TEST_ASSERT_EQUAL_UINT32(150, m.time_at);
  owner.on_byte(0xFF, 151);
  TEST_ASSERT_EQUAL_INT(2, m.times);
  TEST_ASSERT_EQUAL_UINT32(151, m.time_at);
}

// A reset request restarts the model at the frame time and the link at the model's new tick 0: silent for 5 ms,
// then unaddressed.
void test_reset_restarts_model_and_link()
{
  Sink sink;
  FlagModel m;
  tl::Link link(kSn, tl::kIdentitySmartPanel, m, sink, 0);
  tl::Owner owner(link, &m);
  feed(owner, sink, setlocaddr(), 10);
  TEST_ASSERT_EQUAL_UINT8(kAddr, link.address());
  const Fed f = feed(owner, sink, reset_frame(), 1000);
  TEST_ASSERT_TRUE(f.reset);
  TEST_ASSERT_EQUAL_INT(1, m.resets);
  TEST_ASSERT_EQUAL_UINT32(1000, m.reset_at);
  TEST_ASSERT_EQUAL_UINT8(tl::kUnassigned, link.address());
  TEST_ASSERT_EQUAL_UINT32(0, feed(owner, sink, setlocaddr(), 1004).sent.size());
  TEST_ASSERT_EQUAL_UINT32(1, feed(owner, sink, setlocaddr(), 1005).sent.size());
}

// Without a type model a reset restarts the link alone at the reset time; bytes are never dropped; the link is
// always polled and its deadline is the wait.
void test_listen_only_owner()
{
  Sink sink;
  tl::ListenModule listen;
  tl::Link link(kSn, tl::kIdentityMini, listen, sink, 0);
  tl::Owner owner(link, nullptr);
  const Fed f = feed(owner, sink, reset_frame(), 500);
  TEST_ASSERT_TRUE(f.reset);
  TEST_ASSERT_TRUE(owner.poll_link(600));
  owner.poll_model(600, sink);
  TEST_ASSERT_EQUAL_UINT32(link.ms_to_next_poll(600), owner.ms_to_next_poll(600));
}

// Z-820: a due SEEK reply is not sent while the main loop is blocked (poll_link false, the link's deadline left out
// of the wait); when the block ends the next poll sends it at once.
void test_seek_waits_for_blocked_main_loop()
{
  Sink sink;
  FlagModel m;
  m.next_ms = 100;
  tl::Link link(kSn, tl::kIdentitySmartPanel, m, sink, 0);
  tl::Owner owner(link, &m);
  feed(owner, sink, seek(), 1000);
  m.blocked = true;
  for (uint32_t t = 1000; t <= 3000; ++t)
  {
    TEST_ASSERT_FALSE(owner.poll_link(t));
  }
  TEST_ASSERT_EQUAL_UINT32(0, sink.sent.size());
  TEST_ASSERT_EQUAL_UINT32(0, link.ms_to_next_poll(3000));
  TEST_ASSERT_EQUAL_UINT32(100, owner.ms_to_next_poll(3000));
  m.blocked = false;
  TEST_ASSERT_EQUAL_UINT32(0, owner.ms_to_next_poll(3000));
  TEST_ASSERT_TRUE(owner.poll_link(3000));
  TEST_ASSERT_EQUAL_UINT32(1, sink.sent.size());
  TEST_ASSERT_EQUAL_HEX8(0x08, sink.sent[0][2]);
}

// The wait: the smaller of link and model while unblocked; the model's alone while blocked.
void test_wait_is_min_unless_blocked()
{
  Sink sink;
  FlagModel m;
  tl::Link link(kSn, tl::kIdentitySmartPanel, m, sink, 0);
  tl::Owner owner(link, &m);
  const uint32_t l = link.ms_to_next_poll(10);
  m.next_ms = l + 7;
  TEST_ASSERT_EQUAL_UINT32(l, owner.ms_to_next_poll(10));
  m.next_ms = l > 0 ? l - 1 : 0;
  TEST_ASSERT_EQUAL_UINT32(m.next_ms, owner.ms_to_next_poll(10));
  m.next_ms = l + 7;
  m.blocked = true;
  TEST_ASSERT_EQUAL_UINT32(l + 7, owner.ms_to_next_poll(10));
}

// poll_model runs the model's timers, also while its main loop is blocked (the model runs its own cleaning loop).
void test_model_polled_while_blocked()
{
  Sink sink;
  FlagModel m;
  tl::Link link(kSn, tl::kIdentitySmartPanel, m, sink, 0);
  tl::Owner owner(link, &m);
  m.blocked = true;
  owner.poll_model(50, sink);
  owner.poll_model(60, sink);
  TEST_ASSERT_EQUAL_INT(2, m.polls);
}

// The real SmartPanel model: the cleaning mode (0x31 sub 0x1E, 1 s) blocks its main loop, so the owner skips the
// link poll until the counter ran out; the reply to the 0x1E request itself still goes out (the UART side runs).
void test_smartpanel_cleaning_blocks_link_poll()
{
  Sink sink;
  auto model = std::make_unique<sp::Model>(nullptr, kBootAt);
  tl::Link link(kSn, tl::kIdentitySmartPanel, *model, sink, model->tick_origin());
  tl::Owner owner(link, model.get());
  feed(owner, sink, setlocaddr(), 5);
  TEST_ASSERT_TRUE(owner.poll_link(100));
  const Fed f = feed(owner, sink, cmd31({0x1E, 1}), 3100);
  TEST_ASSERT_EQUAL_UINT32(1, f.sent.size());
  TEST_ASSERT_TRUE(model->main_loop_blocked());
  TEST_ASSERT_FALSE(owner.poll_link(3100));
  uint32_t t = 3100;
  while (model->main_loop_blocked() && t < 6000)
  {
    owner.poll_model(t, sink);
    t += owner.ms_to_next_poll(t) == 0 ? 1 : owner.ms_to_next_poll(t);
  }
  TEST_ASSERT_FALSE(model->main_loop_blocked());
  TEST_ASSERT_TRUE(owner.poll_link(t));
}

// Feeds one received chunk at `at` as the tfbus task does: every byte but the last has more bytes waiting behind it
// (Z-837).  Returns the frames sent and counts the stale frames into `stale`.
std::vector<Bytes> feed_chunk(tl::Owner &owner, Sink &sink, const Bytes &chunk, uint32_t at, int &stale)
{
  sink.sent.clear();
  for (std::size_t i = 0; i < chunk.size(); ++i)
  {
    stale += owner.on_byte(chunk[i], at, i + 1 < chunk.size()).stale ? 1 : 0;
  }
  std::vector<Bytes> sent = sink.sent;
  sink.sent.clear();
  return sent;
}

// A SmartPanel model addressed at 5, behind a link and the owner rules.
struct SpOwner
{
  Sink sink;
  std::unique_ptr<sp::Model> model = std::make_unique<sp::Model>(nullptr, kBootAt);
  tl::Link link{kSn, tl::kIdentitySmartPanel, *model, sink, model->tick_origin()};
  tl::Owner owner{link, model.get()};

  // Addressed at t 5.
  SpOwner() { feed(owner, sink, setlocaddr(), 5); }
};

// Z-837: two STATUS requests in one chunk (the CLU's replay): only the second is answered, with the same block a
// single STATUS gets (the first is dropped unapplied, so block A is neither lost nor sent twice).
void test_stale_status_replay_answered_once()
{
  SpOwner ref;
  const std::vector<Bytes> expected = feed(ref.owner, ref.sink, request(0x04), 3100).sent;
  TEST_ASSERT_EQUAL_UINT32(1, expected.size());
  SpOwner r;
  int stale = 0;
  Bytes chunk = request(0x04);
  const Bytes again = request(0x04);
  chunk.insert(chunk.end(), again.begin(), again.end());
  const std::vector<Bytes> sent = feed_chunk(r.owner, r.sink, chunk, 3100, stale);
  TEST_ASSERT_EQUAL_INT(1, stale);
  TEST_ASSERT_EQUAL_UINT32(1, sent.size());
  TEST_ASSERT_TRUE(expected[0] == sent[0]);
}

// Z-837: our STATUS followed by a frame for another module: nothing sent; the next single STATUS gets the block a
// fresh STATUS gets (not lost).
void test_stale_status_then_other_module()
{
  SpOwner ref;
  const std::vector<Bytes> expected = feed(ref.owner, ref.sink, request(0x04), 3100).sent;
  SpOwner r;
  int stale = 0;
  Bytes chunk = request(0x04);
  const Bytes other = with_xor({0xAA, 0x07, 0x04});
  chunk.insert(chunk.end(), other.begin(), other.end());
  TEST_ASSERT_EQUAL_UINT32(0, feed_chunk(r.owner, r.sink, chunk, 3100, stale).size());
  TEST_ASSERT_EQUAL_INT(1, stale);
  const std::vector<Bytes> sent = feed(r.owner, r.sink, request(0x04), 3110).sent;
  TEST_ASSERT_EQUAL_UINT32(1, sent.size());
  TEST_ASSERT_TRUE(expected[0] == sent[0]);
}

// A single frame with nothing behind it is handled as before (one reply, not stale).
void test_single_frame_not_stale()
{
  SpOwner r;
  int stale = 0;
  TEST_ASSERT_EQUAL_UINT32(1, feed_chunk(r.owner, r.sink, request(0x04), 3100, stale).size());
  TEST_ASSERT_EQUAL_INT(0, stale);
}

// Z-837: a SETLOCADDR for our SN followed by another SETLOCADDR in the same chunk: the first is not applied (address
// stays 0xFF), the second, last in the chunk, is.  With a further byte behind both, neither is applied, no reply.
void test_stale_setlocaddr_not_applied()
{
  Sink sink;
  auto model = std::make_unique<sp::Model>(nullptr, kBootAt);
  tl::Link link(kSn, tl::kIdentitySmartPanel, *model, sink, model->tick_origin());
  tl::Owner owner(link, model.get());
  int stale = 0;
  Bytes chunk = setlocaddr();
  const Bytes second = setlocaddr();
  chunk.insert(chunk.end(), second.begin(), second.end());
  chunk.push_back(0xAA);
  TEST_ASSERT_EQUAL_UINT32(0, feed_chunk(owner, sink, chunk, 5, stale).size());
  TEST_ASSERT_EQUAL_INT(2, stale);
  TEST_ASSERT_EQUAL_UINT8(tl::kUnassigned, link.address());
}

}  // namespace

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_bytes_dropped_before_tick0);
  RUN_TEST(test_reset_restarts_model_and_link);
  RUN_TEST(test_listen_only_owner);
  RUN_TEST(test_seek_waits_for_blocked_main_loop);
  RUN_TEST(test_wait_is_min_unless_blocked);
  RUN_TEST(test_model_polled_while_blocked);
  RUN_TEST(test_smartpanel_cleaning_blocks_link_poll);
  RUN_TEST(test_stale_status_replay_answered_once);
  RUN_TEST(test_stale_status_then_other_module);
  RUN_TEST(test_single_frame_not_stale);
  RUN_TEST(test_stale_setlocaddr_not_applied);
  RUN_TEST(test_model_gets_time_of_each_byte);
  return UNITY_END();
}

// Purpose: host tests of the press gestures of an MQTT binary input (lib/plugins/mqtt_model mqtt_gesture.h, the
// BinaryGesture target of mqtt_payload.h, gesture_target and delivery_mark of mqtt_runtime.h), run on the PC:
// bash .claude/skills/openclu-coding/test.sh test_mqtt_gesture.  Covers every accepted payload and the malformed
// ones, every transition of the gesture state machine with exact edge times on a fake clock, the queue and its
// overflow, the level cancel and the abort (pause, disconnect, settings and Lua reload).
#include <unity.h>

#include <cstring>
#include <string>

#include "mqtt_config.h"
#include "mqtt_gesture.h"
#include "mqtt_payload.h"
#include "mqtt_runtime.h"

using namespace mqtt_model;

namespace
{

// Times of the firmware (cfg::kMqttGesture*), repeated here as test inputs.
constexpr GestureTimes kTimes{200, 1200, 2600};
constexpr uint16_t kHoldMax = 600;
constexpr uint8_t kDepth = 2;
constexpr std::size_t kMax = 256;

GestureRun s_run;

// Decodes the NUL-terminated `text` for a bound binary input; `field` "" = bare payload.
DecodeError decode(const char *text, Decoded &out, const char *field = "")
{
  return decode_payload(text, std::strlen(text), field, Target::BinaryGesture, Range{0, kHoldMax}, kMax, nullptr,
                        out);
}

// Checks that `text` decodes as gesture `kind` with `hold_s` seconds.
void expect_gesture(const char *text, GestureKind kind, uint16_t hold_s, const char *field = "")
{
  Decoded d;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::Ok), static_cast<int>(decode(text, d, field)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(kind), static_cast<int>(d.gesture));
  TEST_ASSERT_EQUAL_UINT16(hold_s, d.hold_s);
}

// Checks that `text` is rejected as not binary and leaves the decoded value unchanged.
void expect_rejected(const char *text)
{
  Decoded d;
  d.hold_s = 77;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::NotBinary), static_cast<int>(decode(text, d)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureKind::None), static_cast<int>(d.gesture));
  TEST_ASSERT_EQUAL_UINT16(77, d.hold_s);
}

// Edge of the run at `now`.
GestureEdge edge(uint32_t now)
{
  return gesture_edge(s_run, now);
}

} // namespace

// Fresh run before every test.
void setUp()
{
  s_run = GestureRun{};
}

// Nothing to clean up.
void tearDown()
{
}

// click, short and long decode as their gestures (bare payload).
void test_fixed_words_accepted()
{
  expect_gesture("click", GestureKind::Click, 0);
  expect_gesture("short", GestureKind::Short, 0);
  expect_gesture("long", GestureKind::Long, 0);
}

// hold:<s> at 1, a middle value and the limit 600.
void test_hold_accepted_at_limits()
{
  expect_gesture("hold:1", GestureKind::Hold, 1);
  expect_gesture("hold:42", GestureKind::Hold, 42);
  expect_gesture("hold:600", GestureKind::Hold, 600);
}

// A JSON string and a field of a JSON object carry the gesture too; a bare one may end with a line end.
void test_json_string_and_field()
{
  expect_gesture("\"click\"", GestureKind::Click, 0, "");
  expect_gesture("{\"btn\":{\"g\":\"hold:5\"}}", GestureKind::Hold, 5, "btn.g");
  expect_gesture("long\n", GestureKind::Long, 0);
  expect_gesture("\"hold:5\"", GestureKind::Hold, 5);
}

// The level forms stay levels with no gesture.
void test_levels_unchanged()
{
  Decoded d;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::Ok), static_cast<int>(decode("1", d)));
  TEST_ASSERT_TRUE(d.binary);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureKind::None), static_cast<int>(d.gesture));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::Ok), static_cast<int>(decode("false", d)));
  TEST_ASSERT_FALSE(d.binary);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::Ok), static_cast<int>(decode("{\"v\":true}", d, "v")));
  TEST_ASSERT_TRUE(d.binary);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureKind::None), static_cast<int>(d.gesture));
}

// A level after a gesture clears the gesture of the decoded value.
void test_level_clears_previous_gesture()
{
  Decoded d;
  decode("click", d);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::Ok), static_cast<int>(decode("0", d)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureKind::None), static_cast<int>(d.gesture));
}

// Malformed gestures: zero, above the limit, no seconds, wrong case, trailing letter, leading zero, sign, space.
void test_malformed_rejected()
{
  expect_rejected("hold:0");
  expect_rejected("hold:601");
  expect_rejected("hold:");
  expect_rejected("Click");
  expect_rejected("hold:5x");
  expect_rejected("hold:05");
  expect_rejected("hold:+5");
  expect_rejected("hold:123456");
  expect_rejected("clicks");
  expect_rejected("hold");
  expect_rejected(" click");
  expect_rejected("2");
  expect_rejected("\"Click\"");
  expect_rejected("\"\"");
  expect_rejected("\"click");
}

// A JSON number or bool in a field is never a gesture; a non-gesture string in a field is NotBinary.
void test_field_non_gesture()
{
  Decoded d;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::NotBinary),
                        static_cast<int>(decode("{\"v\":\"Click\"}", d, "v")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::NotBinary), static_cast<int>(decode("{\"v\":5}", d, "v")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::NotBinary), static_cast<int>(decode("{\"v\":[1]}", d, "v")));
}

// A payload above the limit is TooLong; an empty one Empty.
void test_too_long_and_empty()
{
  const std::string big(kMax + 1, 'c');
  Decoded d;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::TooLong),
                        static_cast<int>(decode_payload(big.c_str(), big.size(), "", Target::BinaryGesture,
                                                        Range{0, kHoldMax}, kMax, nullptr, d)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::Empty), static_cast<int>(decode("", d)));
}

// The plain Binary target (unbound or no gesture) still refuses gesture words.
void test_binary_target_refuses_gestures()
{
  Decoded d;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::NotBinary),
                        static_cast<int>(decode_payload("click", 5, "", Target::Binary, Range{}, kMax, nullptr, d)));
}

// A hold limit given as range.max is clamped: 0 refuses every hold, a huge one takes the 5-digit maximum.
void test_hold_limit_from_range()
{
  Decoded d;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::NotBinary),
                        static_cast<int>(decode_payload("hold:1", 6, "", Target::BinaryGesture, Range{0, 0}, kMax,
                                                        nullptr, d)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::Ok),
                        static_cast<int>(decode_payload("hold:65535", 10, "", Target::BinaryGesture,
                                                        Range{0, 1e9}, kMax, nullptr, d)));
  TEST_ASSERT_EQUAL_UINT16(65535, d.hold_s);
}

// parse_gesture with a null text refuses.
void test_parse_null()
{
  GestureKind k = GestureKind::Long;
  uint16_t s = 3;
  TEST_ASSERT_FALSE(parse_gesture(nullptr, 0, kHoldMax, k, s));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureKind::Long), static_cast<int>(k));
  TEST_ASSERT_EQUAL_UINT16(3, s);
}

// gesture_busy has its API name.
void test_busy_error_name()
{
  TEST_ASSERT_EQUAL_STRING("gesture_busy", decode_error_name(DecodeError::GestureBusy));
}

// Press times per kind.
void test_press_times()
{
  TEST_ASSERT_EQUAL_UINT32(200, gesture_press_ms(GestureKind::Click, 0, kTimes));
  TEST_ASSERT_EQUAL_UINT32(1200, gesture_press_ms(GestureKind::Short, 0, kTimes));
  TEST_ASSERT_EQUAL_UINT32(2600, gesture_press_ms(GestureKind::Long, 0, kTimes));
  TEST_ASSERT_EQUAL_UINT32(600000, gesture_press_ms(GestureKind::Hold, 600, kTimes));
  TEST_ASSERT_EQUAL_UINT32(0, gesture_press_ms(GestureKind::None, 5, kTimes));
}

// Page text of each gesture; None and a zero-size buffer.
void test_format_gesture()
{
  char buf[16];
  format_gesture(GestureKind::Click, 0, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("click", buf);
  format_gesture(GestureKind::Short, 0, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("short", buf);
  format_gesture(GestureKind::Long, 0, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("long", buf);
  format_gesture(GestureKind::Hold, 600, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("hold:600", buf);
  format_gesture(GestureKind::None, 0, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("", buf);
  buf[0] = 'x';
  format_gesture(GestureKind::Click, 0, buf, 0);
  TEST_ASSERT_EQUAL_CHAR('x', buf[0]);
  format_gesture(GestureKind::Click, 0, nullptr, 4);
}

// Idle -> PressDue -> Pressed -> release exactly at press + 200 ms -> Idle.
void test_click_edges_exact()
{
  TEST_ASSERT_FALSE(gesture_active(s_run));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::None), static_cast<int>(edge(1000)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureOffer::Started), static_cast<int>(gesture_offer(s_run, 200, kDepth)));
  TEST_ASSERT_TRUE(gesture_active(s_run));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::Press), static_cast<int>(edge(1000)));
  gesture_posted(s_run, 1000);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GesturePhase::Pressed), static_cast<int>(s_run.phase));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::None), static_cast<int>(edge(1199)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::Release), static_cast<int>(edge(1200)));
  gesture_posted(s_run, 1200);
  TEST_ASSERT_FALSE(gesture_active(s_run));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::None), static_cast<int>(edge(5000)));
}

// The press time counts from the posted press: a refused press (not posted) delays the whole gesture.
void test_press_time_from_posted_press()
{
  gesture_offer(s_run, 1200, kDepth);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::Press), static_cast<int>(edge(100)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::Press), static_cast<int>(edge(150)));
  gesture_posted(s_run, 150);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::None), static_cast<int>(edge(1349)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::Release), static_cast<int>(edge(1350)));
}

// The release is due across the clock wrap.
void test_release_across_wrap()
{
  gesture_offer(s_run, 2600, kDepth);
  gesture_posted(s_run, 0xFFFFFF00u);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::None), static_cast<int>(edge(0x00000100u)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::Release), static_cast<int>(edge(0xFFFFFF00u + 2600u)));
}

// gesture_posted with no due edge changes nothing (Idle and Pressed before its time).
void test_posted_without_edge()
{
  gesture_posted(s_run, 10);
  TEST_ASSERT_FALSE(gesture_active(s_run));
  gesture_offer(s_run, 200, kDepth);
  gesture_posted(s_run, 0);
  gesture_posted(s_run, 100);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GesturePhase::Pressed), static_cast<int>(s_run.phase));
  TEST_ASSERT_EQUAL_UINT32(200, s_run.release_at_ms);
}

// Two gestures queue behind a running one and play in order; the third waiting one overflows unchanged.
void test_queue_and_overflow()
{
  gesture_offer(s_run, 200, kDepth);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureOffer::Queued), static_cast<int>(gesture_offer(s_run, 1200, kDepth)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureOffer::Queued), static_cast<int>(gesture_offer(s_run, 2600, kDepth)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureOffer::Overflow),
                        static_cast<int>(gesture_offer(s_run, 5000, kDepth)));
  TEST_ASSERT_EQUAL_UINT8(2, s_run.queued);
  gesture_posted(s_run, 0);
  gesture_posted(s_run, 200);
  // The first queued gesture is next: press now, release after 1200 ms.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::Press), static_cast<int>(edge(200)));
  TEST_ASSERT_EQUAL_UINT32(1200, s_run.press_ms);
  TEST_ASSERT_EQUAL_UINT8(1, s_run.queued);
  gesture_posted(s_run, 210);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::Release), static_cast<int>(edge(1410)));
  gesture_posted(s_run, 1410);
  TEST_ASSERT_EQUAL_UINT32(2600, s_run.press_ms);
  TEST_ASSERT_EQUAL_UINT8(0, s_run.queued);
  gesture_posted(s_run, 1420);
  gesture_posted(s_run, 4020);
  TEST_ASSERT_FALSE(gesture_active(s_run));
}

// A queued slot frees up after a gesture ends, so a new one is taken again.
void test_queue_room_after_release()
{
  gesture_offer(s_run, 200, kDepth);
  gesture_offer(s_run, 200, kDepth);
  gesture_offer(s_run, 200, kDepth);
  gesture_posted(s_run, 0);
  gesture_posted(s_run, 200);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureOffer::Queued), static_cast<int>(gesture_offer(s_run, 300, kDepth)));
}

// A depth above the capacity is clamped to kGestureQueueCap; depth 0 refuses every waiting gesture.
void test_queue_depth_limits()
{
  gesture_offer(s_run, 200, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureOffer::Overflow), static_cast<int>(gesture_offer(s_run, 200, 0)));
  s_run = GestureRun{};
  gesture_offer(s_run, 200, 200);
  for (std::size_t i = 0; i < kGestureQueueCap; ++i)
  {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureOffer::Queued), static_cast<int>(gesture_offer(s_run, 200, 200)));
  }
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureOffer::Overflow), static_cast<int>(gesture_offer(s_run, 200, 200)));
}

// A level message cancels the running gesture and the queue with no edge.
void test_level_cancel()
{
  gesture_offer(s_run, 200, kDepth);
  gesture_offer(s_run, 200, kDepth);
  gesture_posted(s_run, 0);
  gesture_cancel(s_run);
  TEST_ASSERT_FALSE(gesture_active(s_run));
  TEST_ASSERT_EQUAL_UINT8(0, s_run.queued);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::None), static_cast<int>(edge(1000)));
}

// Abort of a pressed gesture (pause, disconnect, reload): release due at once, queue dropped, then Idle.
void test_abort_pressed_releases_at_once()
{
  gesture_offer(s_run, 600000, kDepth);
  gesture_offer(s_run, 200, kDepth);
  gesture_posted(s_run, 0);
  gesture_abort(s_run);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::Release), static_cast<int>(edge(1)));
  TEST_ASSERT_EQUAL_UINT8(0, s_run.queued);
  TEST_ASSERT_TRUE(gesture_active(s_run));
  gesture_posted(s_run, 1);
  TEST_ASSERT_FALSE(gesture_active(s_run));
}

// A second abort keeps the release due (a refused release is posted later); abort of ReleaseDue stays ReleaseDue.
void test_abort_twice()
{
  gesture_offer(s_run, 200, kDepth);
  gesture_posted(s_run, 0);
  gesture_abort(s_run);
  gesture_abort(s_run);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GesturePhase::ReleaseDue), static_cast<int>(s_run.phase));
}

// Abort before the press was posted drops it with no edge; abort while Idle stays Idle.
void test_abort_unposted_press()
{
  gesture_abort(s_run);
  TEST_ASSERT_FALSE(gesture_active(s_run));
  gesture_offer(s_run, 200, kDepth);
  gesture_offer(s_run, 200, kDepth);
  gesture_abort(s_run);
  TEST_ASSERT_FALSE(gesture_active(s_run));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::None), static_cast<int>(edge(0)));
}

// Gestures only for a bound binary input; other inputs keep input_target.
void test_gesture_target()
{
  Channel bin;
  bin.dir = Dir::In;
  bin.type = ChanType::Binary;
  TEST_ASSERT_TRUE(gesture_target(bin, true, true) == Target::BinaryGesture);
  TEST_ASSERT_TRUE(gesture_target(bin, false, false) == Target::Binary);
  TEST_ASSERT_TRUE(gesture_target(bin, true, false) == Target::Number);
  TEST_ASSERT_TRUE(gesture_target(bin, false, true) == Target::Binary);
}

// delivery_mark records a posted edge: a same level is then not due, a different one is.
void test_delivery_mark()
{
  Delivery d;
  delivery_offer(d, 1.0);
  delivery_mark(d, 1.0);
  TEST_ASSERT_FALSE(d.pending);
  TEST_ASSERT_TRUE(d.has_last);
  delivery_offer(d, 1.0);
  TEST_ASSERT_FALSE(delivery_due(d, true));
  delivery_mark(d, 0.0);
  TEST_ASSERT_FALSE(d.pending);
  delivery_offer(d, 1.0);
  TEST_ASSERT_TRUE(delivery_due(d, true));
}

namespace
{

// Fake port input queue: refuses the first `s_refuse` posts, records the taken ones.
int s_refuse = 0;
uint32_t s_taken_sn[8];
uint8_t s_taken_port[8];
int s_taken = 0;

// ReleasePost of the tests.
bool fake_post(uint32_t sn, uint8_t port)
{
  if (s_refuse > 0)
  {
    --s_refuse;
    return false;
  }
  s_taken_sn[s_taken] = sn;
  s_taken_port[s_taken] = port;
  ++s_taken;
  return true;
}

// ReleaseKeep of the tests: module 2 is gone.
bool keep_not_2(uint32_t sn)
{
  return sn != 2;
}

// Resets the fake queue.
void reset_fake(int refuse)
{
  s_refuse = refuse;
  s_taken = 0;
}

} // namespace

// An owed release refused by the queue stays owed and is posted by a later flush; then nothing is owed.
void test_release_retried_until_taken()
{
  ReleaseList l;
  reset_fake(1);
  TEST_ASSERT_TRUE(release_add(l, 100, 3));
  TEST_ASSERT_TRUE(release_owed(l, 100, 3));
  TEST_ASSERT_EQUAL_UINT8(0, release_flush(l, fake_post));
  TEST_ASSERT_TRUE(release_owed(l, 100, 3));
  TEST_ASSERT_EQUAL_INT(0, s_taken);
  TEST_ASSERT_EQUAL_UINT8(1, release_flush(l, fake_post));
  TEST_ASSERT_EQUAL_INT(1, s_taken);
  TEST_ASSERT_EQUAL_UINT32(100, s_taken_sn[0]);
  TEST_ASSERT_EQUAL_UINT8(3, s_taken_port[0]);
  TEST_ASSERT_FALSE(release_owed(l, 100, 3));
  TEST_ASSERT_EQUAL_UINT8(0, release_flush(l, fake_post));
  TEST_ASSERT_EQUAL_INT(1, s_taken);
}

// Refused entries keep their order; a port is owed once; another port of the same module is a separate entry.
void test_release_order_and_dedupe()
{
  ReleaseList l;
  release_add(l, 1, 0);
  release_add(l, 1, 0);
  release_add(l, 1, 1);
  release_add(l, 2, 0);
  TEST_ASSERT_EQUAL_UINT8(3, l.count);
  reset_fake(2);
  TEST_ASSERT_EQUAL_UINT8(1, release_flush(l, fake_post));
  TEST_ASSERT_EQUAL_UINT32(2, s_taken_sn[0]);
  TEST_ASSERT_EQUAL_UINT8(2, l.count);
  TEST_ASSERT_EQUAL_UINT32(1, l.sn[0]);
  TEST_ASSERT_EQUAL_UINT8(0, l.port[0]);
  TEST_ASSERT_EQUAL_UINT8(1, l.port[1]);
  TEST_ASSERT_EQUAL_UINT8(2, release_flush(l, fake_post));
  TEST_ASSERT_EQUAL_UINT8(0, l.count);
}

// The list holds kReleaseCap ports; one more is refused; a null post keeps everything owed.
void test_release_capacity_and_null_post()
{
  ReleaseList l;
  for (std::size_t i = 0; i < kReleaseCap; ++i)
  {
    TEST_ASSERT_TRUE(release_add(l, static_cast<uint32_t>(i), 0));
  }
  TEST_ASSERT_FALSE(release_add(l, 999, 0));
  TEST_ASSERT_TRUE(release_add(l, 0, 0));
  TEST_ASSERT_EQUAL_UINT8(0, release_flush(l, nullptr));
  TEST_ASSERT_EQUAL_UINT8(kReleaseCap, l.count);
}

// A held gesture owes its release always; a plain level 1 only when its channel is rebuilt or removed.
void test_owes_release_table()
{
  TEST_ASSERT_TRUE(owes_release(true, false, true));
  TEST_ASSERT_TRUE(owes_release(true, true, false));
  TEST_ASSERT_TRUE(owes_release(false, true, false));
  TEST_ASSERT_FALSE(owes_release(false, true, true));
  TEST_ASSERT_FALSE(owes_release(false, false, false));
  TEST_ASSERT_FALSE(owes_release(false, false, true));
}

// A plain level-1 port of a removed channel: its owed release is refused once, then taken.
void test_level_release_retried()
{
  ReleaseList l;
  reset_fake(1);
  if (owes_release(false, true, false))
  {
    release_add(l, 200, 5);
  }
  TEST_ASSERT_EQUAL_UINT8(0, release_flush(l, fake_post));
  TEST_ASSERT_TRUE(release_owed(l, 200, 5));
  TEST_ASSERT_EQUAL_UINT8(1, release_flush(l, fake_post));
  TEST_ASSERT_EQUAL_UINT32(200, s_taken_sn[0]);
  TEST_ASSERT_EQUAL_UINT8(5, s_taken_port[0]);
  TEST_ASSERT_FALSE(release_owed(l, 200, 5));
}

// A Lua reload drops every owed release: a refusing queue then gets nothing more.
void test_release_clear_on_lua_reload()
{
  ReleaseList l;
  release_add(l, 1, 0);
  release_add(l, 2, 1);
  reset_fake(2);
  release_flush(l, fake_post);
  TEST_ASSERT_EQUAL_UINT8(2, l.count);
  release_clear(l);
  TEST_ASSERT_EQUAL_UINT8(0, l.count);
  TEST_ASSERT_EQUAL_UINT8(0, release_flush(l, fake_post));
  TEST_ASSERT_EQUAL_INT(0, s_taken);
}

// Pruning drops the releases of a gone module and keeps the order of the rest; a null keep drops none.
void test_release_prune_missing_module()
{
  ReleaseList l;
  release_add(l, 1, 0);
  release_add(l, 2, 0);
  release_add(l, 3, 4);
  release_add(l, 2, 5);
  TEST_ASSERT_EQUAL_UINT8(0, release_prune(l, nullptr));
  TEST_ASSERT_EQUAL_UINT8(2, release_prune(l, keep_not_2));
  TEST_ASSERT_EQUAL_UINT8(2, l.count);
  TEST_ASSERT_EQUAL_UINT32(1, l.sn[0]);
  TEST_ASSERT_EQUAL_UINT32(3, l.sn[1]);
  TEST_ASSERT_EQUAL_UINT8(4, l.port[1]);
  TEST_ASSERT_FALSE(release_owed(l, 2, 0));
}

// Unity runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_fixed_words_accepted);
  RUN_TEST(test_hold_accepted_at_limits);
  RUN_TEST(test_json_string_and_field);
  RUN_TEST(test_levels_unchanged);
  RUN_TEST(test_level_clears_previous_gesture);
  RUN_TEST(test_malformed_rejected);
  RUN_TEST(test_field_non_gesture);
  RUN_TEST(test_too_long_and_empty);
  RUN_TEST(test_binary_target_refuses_gestures);
  RUN_TEST(test_hold_limit_from_range);
  RUN_TEST(test_parse_null);
  RUN_TEST(test_busy_error_name);
  RUN_TEST(test_press_times);
  RUN_TEST(test_format_gesture);
  RUN_TEST(test_click_edges_exact);
  RUN_TEST(test_press_time_from_posted_press);
  RUN_TEST(test_release_across_wrap);
  RUN_TEST(test_posted_without_edge);
  RUN_TEST(test_queue_and_overflow);
  RUN_TEST(test_queue_room_after_release);
  RUN_TEST(test_queue_depth_limits);
  RUN_TEST(test_level_cancel);
  RUN_TEST(test_abort_pressed_releases_at_once);
  RUN_TEST(test_abort_twice);
  RUN_TEST(test_abort_unposted_press);
  RUN_TEST(test_gesture_target);
  RUN_TEST(test_delivery_mark);
  RUN_TEST(test_release_retried_until_taken);
  RUN_TEST(test_release_order_and_dedupe);
  RUN_TEST(test_release_capacity_and_null_post);
  RUN_TEST(test_owes_release_table);
  RUN_TEST(test_level_release_retried);
  RUN_TEST(test_release_clear_on_lua_reload);
  RUN_TEST(test_release_prune_missing_module);
  return UNITY_END();
}

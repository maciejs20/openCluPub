// Purpose: host tests of the per-loop port decisions of lib/plugins/mqtt_model mqtt_port_step.h (message take, post
// order, owed releases on a binding change), run on the PC:
// bash .claude/skills/openclu-coding/test.sh test_mqtt_port_step.
#include <unity.h>

#include "mqtt_port_step.h"

using namespace mqtt_model;

namespace
{

constexpr GestureTimes kTimes{200, 1200, 2600};
constexpr uint8_t kDepth = 2;

GestureRun s_run;

// Decoded gesture of `kind`.
Decoded gesture(GestureKind kind)
{
  Decoded d;
  d.gesture = kind;
  return d;
}

// Takes `d` with error `err` for a driving channel of `target`; returns the take and leaves the error in `err`.
MessageTake take(const Decoded &d, DecodeError &err, Target target = Target::BinaryGesture, bool drives = true)
{
  InputMessage m{d, err, target, drives};
  const MessageTake t = take_message(m, s_run, GestureConfig{kTimes, kDepth});
  err = m.err;
  return t;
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

// A decode error is Rejected and leaves the run alone.
void test_take_rejected_on_error()
{
  DecodeError err = DecodeError::NotBinary;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(MessageTake::Rejected),
                        static_cast<int>(take(gesture(GestureKind::Click), err)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::NotBinary), static_cast<int>(err));
  TEST_ASSERT_FALSE(gesture_active(s_run));
}

// A gesture of a driving channel starts the run with its press time.
void test_take_gesture_starts()
{
  DecodeError err = DecodeError::Ok;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(MessageTake::Gesture),
                        static_cast<int>(take(gesture(GestureKind::Short), err)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GesturePhase::PressDue), static_cast<int>(s_run.phase));
  TEST_ASSERT_EQUAL_UINT32(1200, s_run.press_ms);
}

// A hold uses its seconds.
void test_take_hold_seconds()
{
  Decoded d = gesture(GestureKind::Hold);
  d.hold_s = 7;
  DecodeError err = DecodeError::Ok;
  take(d, err);
  TEST_ASSERT_EQUAL_UINT32(7000, s_run.press_ms);
}

// The third waiting gesture overflows: Rejected with GestureBusy, the run unchanged.
void test_take_overflow_busy()
{
  DecodeError err = DecodeError::Ok;
  take(gesture(GestureKind::Click), err);
  take(gesture(GestureKind::Click), err);
  take(gesture(GestureKind::Click), err);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::Ok), static_cast<int>(err));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(MessageTake::Rejected),
                        static_cast<int>(take(gesture(GestureKind::Click), err)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeError::GestureBusy), static_cast<int>(err));
  TEST_ASSERT_EQUAL_UINT8(2, s_run.queued);
}

// A gesture of a channel that does not drive its port is only shown: the run stays idle.
void test_take_gesture_not_driving()
{
  DecodeError err = DecodeError::Ok;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(MessageTake::Gesture),
                        static_cast<int>(take(gesture(GestureKind::Click), err, Target::BinaryGesture, false)));
  TEST_ASSERT_FALSE(gesture_active(s_run));
}

// A binary level cancels the running gesture and its queue.
void test_take_level_cancels()
{
  DecodeError err = DecodeError::Ok;
  take(gesture(GestureKind::Long), err);
  take(gesture(GestureKind::Click), err);
  Decoded level;
  level.binary = true;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(MessageTake::Level), static_cast<int>(take(level, err)));
  TEST_ASSERT_FALSE(gesture_active(s_run));
  TEST_ASSERT_EQUAL_UINT8(0, s_run.queued);
}

// A plain Binary target level is a Level too.
void test_take_binary_target_level()
{
  DecodeError err = DecodeError::Ok;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(MessageTake::Level), static_cast<int>(take(Decoded{}, err, Target::Binary)));
}

// A number is a Number and leaves the run alone.
void test_take_number_keeps_run()
{
  DecodeError err = DecodeError::Ok;
  take(gesture(GestureKind::Click), err);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(MessageTake::Number), static_cast<int>(take(Decoded{}, err, Target::Number)));
  TEST_ASSERT_TRUE(gesture_active(s_run));
}

// Post order table: an owed release blocks a binary port; a running gesture holds back the level.
void test_post_order_table()
{
  TEST_ASSERT_TRUE(gesture_turn(true, false));
  TEST_ASSERT_FALSE(gesture_turn(true, true));
  TEST_ASSERT_FALSE(gesture_turn(false, false));
  TEST_ASSERT_TRUE(level_turn(true, false, false));
  TEST_ASSERT_FALSE(level_turn(true, true, false));
  TEST_ASSERT_FALSE(level_turn(true, false, true));
  TEST_ASSERT_FALSE(level_turn(true, true, true));
  TEST_ASSERT_TRUE(level_turn(false, true, false));
  TEST_ASSERT_TRUE(level_turn(false, false, false));
}

// held_press only for a posted, unreleased press.
void test_held_press_phases()
{
  TEST_ASSERT_FALSE(held_press(s_run));
  gesture_offer(s_run, 200, kDepth);
  TEST_ASSERT_FALSE(held_press(s_run));
  gesture_posted(s_run, 0);
  TEST_ASSERT_TRUE(held_press(s_run));
  gesture_abort(s_run);
  TEST_ASSERT_TRUE(held_press(s_run));
  gesture_posted(s_run, 1);
  TEST_ASSERT_FALSE(held_press(s_run));
}

// level_high: only a posted 1.
void test_level_high()
{
  Delivery d;
  TEST_ASSERT_FALSE(level_high(d));
  delivery_mark(d, 1.0);
  TEST_ASSERT_TRUE(level_high(d));
  delivery_mark(d, 0.0);
  TEST_ASSERT_FALSE(level_high(d));
}

// Binding change table: unbound, other module, other input owe the old port its release when it sits at 1.
void test_rebind_owes_release_table()
{
  const BinaryPort a{true, 100, 1};
  TEST_ASSERT_TRUE(rebind_owes_release(a, BinaryPort{}, true, false));
  TEST_ASSERT_TRUE(rebind_owes_release(a, BinaryPort{true, 101, 1}, false, true));
  TEST_ASSERT_TRUE(rebind_owes_release(a, BinaryPort{true, 100, 2}, true, true));
  TEST_ASSERT_FALSE(rebind_owes_release(a, a, true, true));
  TEST_ASSERT_FALSE(rebind_owes_release(a, BinaryPort{}, false, false));
  TEST_ASSERT_FALSE(rebind_owes_release(BinaryPort{}, a, true, true));
}

// port_left: unbound or another port after a binding; never for a port that was not bound.
void test_port_left_table()
{
  const BinaryPort a{true, 100, 1};
  TEST_ASSERT_TRUE(port_left(a, BinaryPort{}));
  TEST_ASSERT_TRUE(port_left(a, BinaryPort{true, 101, 1}));
  TEST_ASSERT_TRUE(port_left(a, BinaryPort{true, 100, 2}));
  TEST_ASSERT_FALSE(port_left(a, a));
  TEST_ASSERT_FALSE(port_left(BinaryPort{}, a));
  TEST_ASSERT_FALSE(port_left(BinaryPort{}, BinaryPort{}));
}

// Lua reload with a held press: no release edge, the delivery starts clean (nothing to replay).
void test_lua_reload_held_press()
{
  Delivery d;
  delivery_mark(d, 1.0);
  gesture_offer(s_run, 200, kDepth);
  gesture_offer(s_run, 200, kDepth);
  gesture_posted(s_run, 0);
  gesture_lua_reload(s_run, d);
  TEST_ASSERT_FALSE(gesture_active(s_run));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureEdge::None), static_cast<int>(gesture_edge(s_run, 1000)));
  TEST_ASSERT_FALSE(d.has_last);
  delivery_replay(d);
  TEST_ASSERT_FALSE(d.pending);
}

// Lua reload without a held press: the run goes, the delivery stays (its last level is replayed as for any input).
void test_lua_reload_unposted_press()
{
  Delivery d;
  delivery_mark(d, 0.0);
  gesture_offer(s_run, 200, kDepth);
  gesture_lua_reload(s_run, d);
  TEST_ASSERT_FALSE(gesture_active(s_run));
  TEST_ASSERT_TRUE(d.has_last);
}

// Unity runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_take_rejected_on_error);
  RUN_TEST(test_take_gesture_starts);
  RUN_TEST(test_take_hold_seconds);
  RUN_TEST(test_take_overflow_busy);
  RUN_TEST(test_take_gesture_not_driving);
  RUN_TEST(test_take_level_cancels);
  RUN_TEST(test_take_binary_target_level);
  RUN_TEST(test_take_number_keeps_run);
  RUN_TEST(test_post_order_table);
  RUN_TEST(test_held_press_phases);
  RUN_TEST(test_level_high);
  RUN_TEST(test_rebind_owes_release_table);
  RUN_TEST(test_port_left_table);
  RUN_TEST(test_lua_reload_held_press);
  RUN_TEST(test_lua_reload_unposted_press);
  return UNITY_END();
}

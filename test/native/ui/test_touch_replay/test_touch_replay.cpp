// Tests of the web preview touch trace (lib/ui/touch_replay): validation of the request body with every
// limit at, below and above its boundary, the Polish refusal texts, the interpolated finger position,
// the real-time replay (press always reported, hold kept for the whole trace) and the merge with the real
// touch (a real finger wins and aborts the replay).
// Run: bash .claude/skills/openclu-coding/test.sh test_touch_replay

#include "touch_replay.h"

#include <ArduinoJson.h>
#include <unity.h>

using touch_replay::Input;
using touch_replay::Limits;
using touch_replay::Merged;
using touch_replay::Point;
using touch_replay::Replay;
using touch_replay::Sample;
using touch_replay::TraceError;
using touch_replay::merge;
using touch_replay::parse_trace;
using touch_replay::sample_at;
using touch_replay::trace_error_text;

namespace
{

constexpr uint16_t kCap = 8;

// Limits of the tests: the 800 x 480 panel, 4 points, 1000 ms.
Limits limits()
{
  Limits l;
  l.width = 800;
  l.height = 480;
  l.max_points = 4;
  l.max_ms = 1000;
  return l;
}

// Parses the JSON body `json` and runs parse_trace() on its "points" with limits() into `out`.
TraceError parse(const char *json, Point *out, uint16_t &count)
{
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, json) == DeserializationError::Ok);
  return parse_trace(doc["points"], limits(), out, kCap, count);
}

// Asserts the result of parsing `json` and that a refusal leaves count 0.
void expect_error(const char *json, TraceError expected)
{
  Point out[kCap];
  uint16_t count = 99;
  TEST_ASSERT_EQUAL(static_cast<int>(expected), static_cast<int>(parse(json, out, count)));
  if (expected != TraceError::Ok)
  {
    TEST_ASSERT_EQUAL_UINT16(0, count);
  }
}

// Asserts a sample.
void expect_sample(const Sample &s, bool pressed, uint16_t x, uint16_t y)
{
  TEST_ASSERT_EQUAL(pressed, s.pressed);
  TEST_ASSERT_EQUAL_UINT16(x, s.x);
  TEST_ASSERT_EQUAL_UINT16(y, s.y);
}

// Swipe of the tests: press at (100, 200), (300, 200) at 100 ms, release at (300, 400) at 300 ms.
const Point kSwipe[] = {{100, 200, 0}, {300, 200, 100}, {300, 400, 300}};

} // namespace

// Unity hook before each test (nothing shared).
void setUp() {}
// Unity hook after each test (nothing shared).
void tearDown() {}

// A valid trace is copied point by point.
void test_parse_valid_copies_points()
{
  Point out[kCap];
  uint16_t count = 0;
  const char *json = R"({"points":[{"x":0,"y":0,"t":0},{"x":799,"y":479,"t":20},{"x":5,"y":6,"t":20}]})";
  TEST_ASSERT_EQUAL(static_cast<int>(TraceError::Ok), static_cast<int>(parse(json, out, count)));
  TEST_ASSERT_EQUAL_UINT16(3, count);
  TEST_ASSERT_EQUAL_UINT16(799, out[1].x);
  TEST_ASSERT_EQUAL_UINT16(479, out[1].y);
  TEST_ASSERT_EQUAL_UINT16(20, out[1].t);
  TEST_ASSERT_EQUAL_UINT16(5, out[2].x);
  TEST_ASSERT_EQUAL_UINT16(6, out[2].y);
}

// Missing or non-array "points" is NotList.
void test_parse_not_list()
{
  expect_error(R"({})", TraceError::NotList);
  expect_error(R"({"points":{"x":1}})", TraceError::NotList);
  expect_error(R"({"points":3})", TraceError::NotList);
}

// 0 and 1 points are too few; 2 is the minimum.
void test_parse_min_points()
{
  expect_error(R"({"points":[]})", TraceError::TooFew);
  expect_error(R"({"points":[{"x":1,"y":1,"t":0}]})", TraceError::TooFew);
  expect_error(R"({"points":[{"x":1,"y":1,"t":0},{"x":1,"y":1,"t":0}]})", TraceError::Ok);
}

// max_points (4) is accepted, 5 is refused.
void test_parse_max_points_boundary()
{
  expect_error(R"({"points":[{"x":1,"y":1,"t":0},{"x":1,"y":1,"t":1},{"x":1,"y":1,"t":2},{"x":1,"y":1,"t":3}]})",
               TraceError::Ok);
  expect_error(R"({"points":[{"x":1,"y":1,"t":0},{"x":1,"y":1,"t":1},{"x":1,"y":1,"t":2},{"x":1,"y":1,"t":3},)"
               R"({"x":1,"y":1,"t":4}]})",
               TraceError::TooMany);
}

// The output buffer limits the count too, even when max_points is larger.
void test_parse_cap_limits_points()
{
  JsonDocument doc;
  const char *json = R"({"points":[{"x":1,"y":1,"t":0},{"x":1,"y":1,"t":1},{"x":1,"y":1,"t":2}]})";
  TEST_ASSERT_TRUE(deserializeJson(doc, json) == DeserializationError::Ok);
  Point out[2];
  uint16_t count = 7;
  TEST_ASSERT_EQUAL(static_cast<int>(TraceError::TooMany),
                    static_cast<int>(parse_trace(doc["points"], limits(), out, 2, count)));
  TEST_ASSERT_EQUAL_UINT16(0, count);
}

// Missing, negative, fractional or text fields and non-object points are BadPoint.
void test_parse_bad_point()
{
  expect_error(R"({"points":[{"x":1,"y":1,"t":0},{"x":1,"t":5}]})", TraceError::BadPoint);
  expect_error(R"({"points":[{"x":-1,"y":1,"t":0},{"x":1,"y":1,"t":5}]})", TraceError::BadPoint);
  expect_error(R"({"points":[{"x":1.5,"y":1,"t":0},{"x":1,"y":1,"t":5}]})", TraceError::BadPoint);
  expect_error(R"({"points":[{"x":"1","y":1,"t":0},{"x":1,"y":1,"t":5}]})", TraceError::BadPoint);
  expect_error(R"({"points":[{"x":1,"y":1,"t":0},[1,1,5]]})", TraceError::BadPoint);
}

// x = 799 / y = 479 are inside, 800 / 480 outside.
void test_parse_screen_boundary()
{
  expect_error(R"({"points":[{"x":799,"y":479,"t":0},{"x":1,"y":1,"t":5}]})", TraceError::Ok);
  expect_error(R"({"points":[{"x":800,"y":1,"t":0},{"x":1,"y":1,"t":5}]})", TraceError::OffScreen);
  expect_error(R"({"points":[{"x":1,"y":1,"t":0},{"x":1,"y":480,"t":5}]})", TraceError::OffScreen);
}

// The press must have t = 0.
void test_parse_first_time_zero()
{
  expect_error(R"({"points":[{"x":1,"y":1,"t":1},{"x":1,"y":1,"t":5}]})", TraceError::FirstNotZero);
}

// Equal times are accepted; a time going back is refused.
void test_parse_time_back()
{
  expect_error(R"({"points":[{"x":1,"y":1,"t":0},{"x":1,"y":1,"t":9},{"x":1,"y":1,"t":9}]})", TraceError::Ok);
  expect_error(R"({"points":[{"x":1,"y":1,"t":0},{"x":1,"y":1,"t":9},{"x":1,"y":1,"t":8}]})", TraceError::TimeBack);
}

// Release at max_ms (1000) is accepted, 1001 is refused; a huge time does not wrap into range.
void test_parse_duration_boundary()
{
  expect_error(R"({"points":[{"x":1,"y":1,"t":0},{"x":1,"y":1,"t":1000}]})", TraceError::Ok);
  expect_error(R"({"points":[{"x":1,"y":1,"t":0},{"x":1,"y":1,"t":1001}]})", TraceError::TooLong);
  expect_error(R"({"points":[{"x":1,"y":1,"t":0},{"x":1,"y":1,"t":65536}]})", TraceError::TooLong);
}

// Every refusal has its exact Polish text; Ok has none.
void test_error_texts()
{
  TEST_ASSERT_NULL(trace_error_text(TraceError::Ok));
  TEST_ASSERT_EQUAL_STRING("brak listy punktów dotyku", trace_error_text(TraceError::NotList));
  TEST_ASSERT_EQUAL_STRING("dotyk musi mieć co najmniej punkt naciśnięcia i puszczenia",
                           trace_error_text(TraceError::TooFew));
  TEST_ASSERT_EQUAL_STRING("za dużo punktów dotyku", trace_error_text(TraceError::TooMany));
  TEST_ASSERT_EQUAL_STRING("punkt dotyku musi mieć liczby całkowite x, y i t",
                           trace_error_text(TraceError::BadPoint));
  TEST_ASSERT_EQUAL_STRING("punkt dotyku poza ekranem", trace_error_text(TraceError::OffScreen));
  TEST_ASSERT_EQUAL_STRING("pierwszy punkt dotyku musi mieć czas 0", trace_error_text(TraceError::FirstNotZero));
  TEST_ASSERT_EQUAL_STRING("czasy punktów dotyku nie mogą się cofać", trace_error_text(TraceError::TimeBack));
  TEST_ASSERT_EQUAL_STRING("dotyk trwa za długo", trace_error_text(TraceError::TooLong));
  TEST_ASSERT_EQUAL_STRING("nieprawidłowy dotyk", trace_error_text(static_cast<TraceError>(200)));
}

// Position is interpolated within each segment, exact at the points.
void test_sample_interpolates()
{
  expect_sample(sample_at(kSwipe, 3, 0), true, 100, 200);
  expect_sample(sample_at(kSwipe, 3, 50), true, 200, 200);
  expect_sample(sample_at(kSwipe, 3, 99), true, 298, 200);
  expect_sample(sample_at(kSwipe, 3, 100), true, 300, 200);
  expect_sample(sample_at(kSwipe, 3, 200), true, 300, 300);
  expect_sample(sample_at(kSwipe, 3, 299), true, 300, 399);
}

// Moving back towards the origin rounds the same way as moving forward.
void test_sample_interpolates_backwards()
{
  const Point back[] = {{300, 400, 0}, {100, 200, 100}, {100, 200, 101}};
  expect_sample(sample_at(back, 3, 1), true, 298, 398);
  expect_sample(sample_at(back, 3, 50), true, 200, 300);
}

// Released at the last point at and after its time; empty trace released at 0, 0.
void test_sample_released_at_end()
{
  expect_sample(sample_at(kSwipe, 3, 300), false, 300, 400);
  expect_sample(sample_at(kSwipe, 3, 100000), false, 300, 400);
  expect_sample(sample_at(nullptr, 0, 0), false, 0, 0);
}

// Equal times (a zero-length segment) are skipped, not divided by.
void test_sample_equal_times()
{
  const Point pts[] = {{10, 10, 0}, {20, 10, 50}, {40, 10, 50}, {40, 30, 150}};
  expect_sample(sample_at(pts, 4, 49), true, 20, 10);
  expect_sample(sample_at(pts, 4, 50), true, 40, 10);
  expect_sample(sample_at(pts, 4, 100), true, 40, 20);
}

// The first next() is the press and starts the clock; the hold lasts until the last time.
void test_replay_holds_for_trace_time()
{
  const Point hold[] = {{400, 240, 0}, {400, 240, 900}};
  Replay r;
  r.start(hold, 2);
  TEST_ASSERT_TRUE(r.active());
  expect_sample(r.next(5000), true, 400, 240);
  expect_sample(r.next(5899), true, 400, 240);
  TEST_ASSERT_TRUE(r.active());
  expect_sample(r.next(5900), false, 400, 240);
  TEST_ASSERT_FALSE(r.active());
  expect_sample(r.next(6000), false, 0, 0);
}

// A trace whose release has t = 0 still gives one pressed reading before the release.
void test_replay_zero_length_tap_pressed_once()
{
  const Point tap[] = {{10, 20, 0}, {10, 20, 0}};
  Replay r;
  r.start(tap, 2);
  expect_sample(r.next(100), true, 10, 20);
  expect_sample(r.next(100), false, 10, 20);
  TEST_ASSERT_FALSE(r.active());
}

// The replay clock wraps with the millisecond counter.
void test_replay_clock_wraps()
{
  Replay r;
  r.start(kSwipe, 3);
  expect_sample(r.next(0xFFFFFFF0u), true, 100, 200);
  expect_sample(r.next(0xFFFFFFF0u + 50u), true, 200, 200);
  expect_sample(r.next(0xFFFFFFF0u + 300u), false, 300, 400);
}

// Restarting after a finished replay plays the new trace from its press.
void test_replay_restart()
{
  Replay r;
  r.start(kSwipe, 3);
  r.next(0);
  r.next(400);
  TEST_ASSERT_FALSE(r.active());
  const Point other[] = {{1, 2, 0}, {3, 4, 10}};
  r.start(other, 2);
  expect_sample(r.next(1000), true, 1, 2);
  expect_sample(r.next(1010), false, 3, 4);
}

// Without a replay the real reading passes through unchanged (also a failed read).
void test_merge_real_only()
{
  Replay r;
  Input real;
  real.ok = true;
  real.down = true;
  real.x = 7;
  real.y = 8;
  Merged m = merge(real, r, 0);
  TEST_ASSERT_TRUE(m.ok && m.down && !m.aborted && !m.finished);
  TEST_ASSERT_EQUAL_UINT16(7, m.x);
  TEST_ASSERT_EQUAL_UINT16(8, m.y);
  real.ok = false;
  real.down = false;
  m = merge(real, r, 0);
  TEST_ASSERT_FALSE(m.ok);
  TEST_ASSERT_FALSE(m.down);
}

// A running replay gives the state while the real touch is idle or its read failed; the release reading
// is marked finished.
void test_merge_replay_when_no_finger()
{
  Replay r;
  r.start(kSwipe, 3);
  Input idle;
  idle.ok = true;
  Merged m = merge(idle, r, 1000);
  TEST_ASSERT_TRUE(m.ok && m.down && !m.finished);
  TEST_ASSERT_EQUAL_UINT16(100, m.x);
  Input failed;
  m = merge(failed, r, 1050);
  TEST_ASSERT_TRUE(m.ok && m.down);
  TEST_ASSERT_EQUAL_UINT16(200, m.x);
  m = merge(idle, r, 1300);
  TEST_ASSERT_TRUE(m.ok && !m.down && m.finished);
  TEST_ASSERT_EQUAL_UINT16(300, m.x);
  TEST_ASSERT_EQUAL_UINT16(400, m.y);
  m = merge(idle, r, 1400);
  TEST_ASSERT_FALSE(m.finished);
}

// A real finger wins: the replay is aborted once and the real point is reported.
void test_merge_real_finger_aborts_replay()
{
  Replay r;
  r.start(kSwipe, 3);
  Input idle;
  idle.ok = true;
  merge(idle, r, 0);
  Input finger;
  finger.ok = true;
  finger.down = true;
  finger.x = 500;
  finger.y = 50;
  Merged m = merge(finger, r, 10);
  TEST_ASSERT_TRUE(m.ok && m.down && m.aborted && !m.finished);
  TEST_ASSERT_EQUAL_UINT16(500, m.x);
  TEST_ASSERT_EQUAL_UINT16(50, m.y);
  TEST_ASSERT_FALSE(r.active());
  m = merge(finger, r, 20);
  TEST_ASSERT_FALSE(m.aborted);
}

// Filter limits as in app_config.h: release after 5 errors, back off after 3, poll once per 1000 ms.
constexpr touch_replay::FilterLimits kFilter{5, 3, 1000};

// A held finger and one failed read: still pressed at the same place.
void test_filter_error_keeps_press()
{
  touch_replay::TouchFilter f(kFilter);
  f.update(touch_replay::ReadOutcome::Frame, true, 10, 20, 0);
  const touch_replay::Input in = f.update(touch_replay::ReadOutcome::Error, false, 0, 0, 10);
  TEST_ASSERT_TRUE(in.ok);
  TEST_ASSERT_TRUE(in.down);
  TEST_ASSERT_EQUAL_UINT16(10, in.x);
  TEST_ASSERT_EQUAL_UINT16(20, in.y);
}

// A not-ready read keeps a held finger pressed and never counts as a release.
void test_filter_not_ready_keeps_press()
{
  touch_replay::TouchFilter f(kFilter);
  f.update(touch_replay::ReadOutcome::Frame, true, 10, 20, 0);
  touch_replay::Input in;
  for (uint32_t i = 1; i <= 50; ++i)
  {
    in = f.update(touch_replay::ReadOutcome::NotReady, false, 0, 0, i);
  }
  TEST_ASSERT_TRUE(in.ok);
  TEST_ASSERT_TRUE(in.down);
}

// Held + 4 errors: still pressed; the 5th error releases with an unknown state (ok false).
void test_filter_five_errors_release()
{
  touch_replay::TouchFilter f(kFilter);
  f.update(touch_replay::ReadOutcome::Frame, true, 10, 20, 0);
  touch_replay::Input in;
  for (uint32_t i = 1; i <= 4; ++i)
  {
    in = f.update(touch_replay::ReadOutcome::Error, false, 0, 0, i);
  }
  TEST_ASSERT_TRUE(in.down);
  in = f.update(touch_replay::ReadOutcome::Error, false, 0, 0, 5);
  TEST_ASSERT_FALSE(in.ok);
  TEST_ASSERT_FALSE(in.down);
  // A not-ready answer after it is no real release either.
  in = f.update(touch_replay::ReadOutcome::NotReady, false, 0, 0, 6);
  TEST_ASSERT_FALSE(in.ok);
}

// A ready frame with 0 points is a real release (ok and not down).
void test_filter_ready_zero_releases()
{
  touch_replay::TouchFilter f(kFilter);
  f.update(touch_replay::ReadOutcome::Frame, true, 10, 20, 0);
  const touch_replay::Input in = f.update(touch_replay::ReadOutcome::Frame, false, 0, 0, 1);
  TEST_ASSERT_TRUE(in.ok);
  TEST_ASSERT_FALSE(in.down);
}

// Back-off: 2 errors keep polling, the 3rd backs off; the next poll is due exactly 1000 ms after the last read.
void test_filter_backoff_counts_and_interval()
{
  touch_replay::TouchFilter f(kFilter);
  f.update(touch_replay::ReadOutcome::Error, false, 0, 0, 100);
  f.update(touch_replay::ReadOutcome::Error, false, 0, 0, 110);
  TEST_ASSERT_TRUE(f.poll_due(111));
  TEST_ASSERT_FALSE(f.failed());
  f.update(touch_replay::ReadOutcome::Error, false, 0, 0, 120);
  TEST_ASSERT_TRUE(f.failed());
  TEST_ASSERT_FALSE(f.poll_due(121));
  TEST_ASSERT_FALSE(f.poll_due(1119));
  TEST_ASSERT_TRUE(f.poll_due(1120));
  TEST_ASSERT_FALSE(f.state().down);
}

// The first successful read after a back-off restores polling at once and clears the failure.
void test_filter_backoff_restore()
{
  touch_replay::TouchFilter f(kFilter);
  for (uint32_t i = 0; i < 6; ++i)
  {
    f.update(touch_replay::ReadOutcome::Error, false, 0, 0, i);
  }
  TEST_ASSERT_TRUE(f.failed());
  const touch_replay::Input in = f.update(touch_replay::ReadOutcome::Frame, false, 0, 0, 1005);
  TEST_ASSERT_TRUE(in.ok);
  TEST_ASSERT_FALSE(f.failed());
  TEST_ASSERT_TRUE(f.poll_due(1006));
}

// Unity entry point.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_parse_valid_copies_points);
  RUN_TEST(test_parse_not_list);
  RUN_TEST(test_parse_min_points);
  RUN_TEST(test_parse_max_points_boundary);
  RUN_TEST(test_parse_cap_limits_points);
  RUN_TEST(test_parse_bad_point);
  RUN_TEST(test_parse_screen_boundary);
  RUN_TEST(test_parse_first_time_zero);
  RUN_TEST(test_parse_time_back);
  RUN_TEST(test_parse_duration_boundary);
  RUN_TEST(test_error_texts);
  RUN_TEST(test_sample_interpolates);
  RUN_TEST(test_sample_interpolates_backwards);
  RUN_TEST(test_sample_released_at_end);
  RUN_TEST(test_sample_equal_times);
  RUN_TEST(test_replay_holds_for_trace_time);
  RUN_TEST(test_replay_zero_length_tap_pressed_once);
  RUN_TEST(test_replay_clock_wraps);
  RUN_TEST(test_replay_restart);
  RUN_TEST(test_merge_real_only);
  RUN_TEST(test_merge_replay_when_no_finger);
  RUN_TEST(test_merge_real_finger_aborts_replay);
  RUN_TEST(test_filter_error_keeps_press);
  RUN_TEST(test_filter_not_ready_keeps_press);
  RUN_TEST(test_filter_five_errors_release);
  RUN_TEST(test_filter_ready_zero_releases);
  RUN_TEST(test_filter_backoff_counts_and_interval);
  RUN_TEST(test_filter_backoff_restore);
  return UNITY_END();
}

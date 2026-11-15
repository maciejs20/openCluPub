// Native tests of the LVGL frame statistics (lib/ui/frame_stats, Z-200).
// Run: bash .claude/skills/openclu-coding/test.sh test_frame_stats
#include <unity.h>

#include "frame_stats.h"

using frame_stats::Area;
using frame_stats::Meter;

namespace
{

constexpr uint16_t kW = 800;
constexpr uint16_t kH = 480;

// Builds an area from inclusive corners.
Area box(int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
  Area a;
  a.x1 = x1;
  a.y1 = y1;
  a.x2 = x2;
  a.y2 = y2;
  return a;
}

} // namespace

// Unity hooks: no shared state.
void setUp() {}
void tearDown() {}

// Inclusive corners: a 10 x 20 box counts 200 px, one pixel counts 1.
void test_area_px_counts_inclusive_corners()
{
  TEST_ASSERT_EQUAL_UINT32(200, frame_stats::area_px(box(5, 5, 14, 24), kW, kH));
  TEST_ASSERT_EQUAL_UINT32(1, frame_stats::area_px(box(799, 479, 799, 479), kW, kH));
  TEST_ASSERT_EQUAL_UINT32(384000, frame_stats::area_px(box(0, 0, 799, 479), kW, kH));
}

// Parts outside the screen are cut off; a box fully outside or inverted counts 0.
void test_area_px_clips_and_rejects_empty()
{
  TEST_ASSERT_EQUAL_UINT32(384000, frame_stats::area_px(box(-10, -10, 900, 500), kW, kH));
  TEST_ASSERT_EQUAL_UINT32(10, frame_stats::area_px(box(790, 0, 805, 0), kW, kH));
  TEST_ASSERT_EQUAL_UINT32(0, frame_stats::area_px(box(800, 0, 810, 10), kW, kH));
  TEST_ASSERT_EQUAL_UINT32(0, frame_stats::area_px(box(10, 10, 9, 20), kW, kH));
  TEST_ASSERT_EQUAL_UINT32(0, frame_stats::area_px(Area{}, kW, kH));
}

// A fresh meter reports zeros everywhere.
void test_meter_starts_at_zero()
{
  const Meter m(kW, kH);
  const frame_stats::Stats &s = m.stats();
  TEST_ASSERT_EQUAL_UINT32(0, s.frames);
  TEST_ASSERT_EQUAL_UINT32(0, s.full_frames);
  TEST_ASSERT_EQUAL_UINT32(0, s.switch_late);
  TEST_ASSERT_EQUAL_UINT32(0, s.render_us_last);
  TEST_ASSERT_EQUAL_UINT32(0, s.render_us_max);
  TEST_ASSERT_EQUAL_UINT32(0, s.area_px_last);
  TEST_ASSERT_EQUAL_UINT32(0, s.area_px_max);
}

// One frame of two areas: render time from begin to end, area = sum, not a full frame.
void test_meter_frame_sums_areas_and_time()
{
  Meter m(kW, kH);
  m.begin(1000);
  m.add_area(box(0, 0, 9, 9));
  m.add_area(box(100, 100, 119, 109));
  m.end(4500);
  const frame_stats::Stats &s = m.stats();
  TEST_ASSERT_EQUAL_UINT32(1, s.frames);
  TEST_ASSERT_EQUAL_UINT32(3500, s.render_us_last);
  TEST_ASSERT_EQUAL_UINT32(3500, s.render_us_max);
  TEST_ASSERT_EQUAL_UINT32(300, s.area_px_last);
  TEST_ASSERT_EQUAL_UINT32(300, s.area_px_max);
  TEST_ASSERT_EQUAL_UINT32(0, s.full_frames);
}

// "last" follows the newest frame, "max" keeps the largest one.
void test_meter_last_follows_max_keeps()
{
  Meter m(kW, kH);
  m.begin(0);
  m.add_area(box(0, 0, 99, 99));
  m.end(20000);
  m.begin(30000);
  m.add_area(box(0, 0, 9, 0));
  m.end(30500);
  const frame_stats::Stats &s = m.stats();
  TEST_ASSERT_EQUAL_UINT32(2, s.frames);
  TEST_ASSERT_EQUAL_UINT32(500, s.render_us_last);
  TEST_ASSERT_EQUAL_UINT32(20000, s.render_us_max);
  TEST_ASSERT_EQUAL_UINT32(10, s.area_px_last);
  TEST_ASSERT_EQUAL_UINT32(10000, s.area_px_max);
}

// Full frame at exactly the screen size, also when several areas add up to it; one pixel less is not.
void test_meter_full_frame_boundary()
{
  Meter m(kW, kH);
  m.begin(0);
  m.add_area(box(0, 0, 799, 479));
  m.end(1);
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().full_frames);
  m.begin(2);
  m.add_area(box(0, 0, 799, 239));
  m.add_area(box(0, 240, 799, 479));
  m.end(3);
  TEST_ASSERT_EQUAL_UINT32(2, m.stats().full_frames);
  m.begin(4);
  m.add_area(box(0, 0, 799, 478));
  m.add_area(box(0, 479, 798, 479));
  m.end(5);
  TEST_ASSERT_EQUAL_UINT32(383999, m.stats().area_px_last);
  TEST_ASSERT_EQUAL_UINT32(2, m.stats().full_frames);
}

// The render time is right across a wrap of the 32-bit microsecond clock.
void test_meter_render_time_across_clock_wrap()
{
  Meter m(kW, kH);
  m.begin(UINT32_MAX - 99);
  m.end(400);
  TEST_ASSERT_EQUAL_UINT32(500, m.stats().render_us_last);
}

// end() without begin() counts the frame with render time 0; the next frame needs a new begin().
void test_meter_end_without_begin_has_zero_time()
{
  Meter m(kW, kH);
  m.end(5000);
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().frames);
  TEST_ASSERT_EQUAL_UINT32(0, m.stats().render_us_last);
  m.begin(100);
  m.end(300);
  m.end(9000);
  TEST_ASSERT_EQUAL_UINT32(3, m.stats().frames);
  TEST_ASSERT_EQUAL_UINT32(0, m.stats().render_us_last);
  TEST_ASSERT_EQUAL_UINT32(200, m.stats().render_us_max);
}

// A second begin() drops the areas of the unfinished frame and restarts its time.
void test_meter_begin_drops_unfinished_frame()
{
  Meter m(kW, kH);
  m.begin(0);
  m.add_area(box(0, 0, 99, 99));
  m.begin(1000);
  m.add_area(box(0, 0, 0, 0));
  m.end(1300);
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().frames);
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().area_px_last);
  TEST_ASSERT_EQUAL_UINT32(300, m.stats().render_us_last);
}

// Only unconfirmed switches are counted.
void test_meter_counts_unconfirmed_switches()
{
  Meter m(kW, kH);
  m.note_switch(true);
  TEST_ASSERT_EQUAL_UINT32(0, m.stats().switch_late);
  m.note_switch(false);
  m.note_switch(true);
  m.note_switch(false);
  TEST_ASSERT_EQUAL_UINT32(2, m.stats().switch_late);
}

// Overlapping areas may add up to more than the screen; the sum saturates instead of wrapping.
void test_meter_area_sum_saturates()
{
  Meter m(UINT16_MAX, UINT16_MAX);
  m.begin(0);
  for (int i = 0; i < 3; ++i)
  {
    m.add_area(box(0, 0, UINT16_MAX - 1, UINT16_MAX - 1)); // 65535^2 = 4294836225 px each
  }
  m.end(1);
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, m.stats().area_px_last);
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().full_frames);
}

// A PARTIAL full refresh flushes 20 chunks of 24 lines: one frame, full screen, no switch counted.
void test_meter_partial_chunks_make_one_full_frame()
{
  Meter m(kW, kH);
  m.begin(1000);
  for (int32_t y = 0; y < kH; y += 24)
  {
    m.add_area(box(0, y, kW - 1, y + 23));
  }
  m.end(31000);
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().frames);
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().full_frames);
  TEST_ASSERT_EQUAL_UINT32(384000, m.stats().area_px_last);
  TEST_ASSERT_EQUAL_UINT32(30000, m.stats().render_us_last);
  TEST_ASSERT_EQUAL_UINT32(0, m.stats().switch_late);
}

// Runs the tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_area_px_counts_inclusive_corners);
  RUN_TEST(test_area_px_clips_and_rejects_empty);
  RUN_TEST(test_meter_starts_at_zero);
  RUN_TEST(test_meter_frame_sums_areas_and_time);
  RUN_TEST(test_meter_last_follows_max_keeps);
  RUN_TEST(test_meter_full_frame_boundary);
  RUN_TEST(test_meter_render_time_across_clock_wrap);
  RUN_TEST(test_meter_end_without_begin_has_zero_time);
  RUN_TEST(test_meter_begin_drops_unfinished_frame);
  RUN_TEST(test_meter_counts_unconfirmed_switches);
  RUN_TEST(test_meter_area_sum_saturates);
  RUN_TEST(test_meter_partial_chunks_make_one_full_frame);
  return UNITY_END();
}

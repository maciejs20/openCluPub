#pragma once

// Frame statistics of the LVGL screen (Z-200): what one render cost and whether the frame switch at the
// panel frame boundary was confirmed in time.  Pure logic, no LVGL or ESP-IDF; tested natively
// (test/native/ui/test_frame_stats).
//
// One frame = one LVGL refresh that drew something: begin() at the refresh start, add_area() for every
// flushed chunk, end() at the last flush.  Render time covers the layout, the drawing and copying the areas
// into the panel frame.
//
// Render (0.2.5, Z-200; the only path since 0.2.17): PARTIAL draws areas into two small buffers and copies each
// into the single shown panel frame at once (no frame switch, so tearing inside changed areas is possible by
// design).  note_switch() and switch_late belong to the DIRECT variant removed in 0.2.17: nothing calls
// note_switch() any more, so switch_late stays 0 (the field is still read by /api/status and the dashboard).
//
// Threads: one writer (the ui task); the owner publishes a copy of stats() to other tasks.
// Invariants: the "last" values belong to the last ended frame; "max" values never decrease; counters
// count from the start (no reset) and wrap modulo 2^32.

#include <cstdint>

namespace frame_stats
{

// Rectangle with inclusive corners (as lv_area_t).
struct Area
{
  int32_t x1 = 0;
  int32_t y1 = 0;
  int32_t x2 = -1;
  int32_t y2 = -1;
};

// Statistics since the start.
struct Stats
{
  uint32_t frames = 0;         // ended frames (renders)
  uint32_t full_frames = 0;    // frames whose rendered area reached the whole screen
  uint32_t switch_late = 0;    // frame switches not confirmed within the wait
  uint32_t render_us_last = 0; // render time of the last frame [us]
  uint32_t render_us_max = 0;
  uint32_t area_px_last = 0;   // rendered pixels of the last frame (sum of its areas, clipped to the screen)
  uint32_t area_px_max = 0;
};

// Pixels of `a` inside a `width` x `height` screen; 0 for an empty or inverted rectangle.
uint32_t area_px(const Area &a, uint16_t width, uint16_t height);

// Collects the statistics of consecutive frames.
class Meter
{
public:
  // `width` x `height` = screen size in pixels.
  Meter(uint16_t width, uint16_t height);

  // Refresh start at `now_us` (wrapping microsecond clock); drops the areas of an unfinished frame.
  void begin(uint32_t now_us);
  // Adds a flushed area of the current frame.
  void add_area(const Area &a);
  // Ends the current frame at `now_us`: render time (0 without begin()), area and full-frame count.
  void end(uint32_t now_us);
  // Result of the frame switch that followed end(): false counts a switch not confirmed in time.
  void note_switch(bool confirmed);

  // Statistics so far.
  const Stats &stats() const { return stats_; }

private:
  uint16_t width_;
  uint16_t height_;
  bool started_ = false;
  uint32_t start_us_ = 0;
  uint32_t area_px_ = 0;
  Stats stats_;
};

} // namespace frame_stats

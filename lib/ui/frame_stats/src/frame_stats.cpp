// Frame statistics of the LVGL screen: implementation of frame_stats.h (pure logic, Z-200).

#include "frame_stats.h"

#include <algorithm>

namespace frame_stats
{

// Pixels of `a` clipped to the screen; 0 when nothing of it is on the screen.
uint32_t area_px(const Area &a, uint16_t width, uint16_t height)
{
  const int32_t x1 = std::max<int32_t>(a.x1, 0);
  const int32_t y1 = std::max<int32_t>(a.y1, 0);
  const int32_t x2 = std::min<int32_t>(a.x2, static_cast<int32_t>(width) - 1);
  const int32_t y2 = std::min<int32_t>(a.y2, static_cast<int32_t>(height) - 1);
  if (x2 < x1 || y2 < y1)
  {
    return 0;
  }
  return static_cast<uint32_t>(x2 - x1 + 1) * static_cast<uint32_t>(y2 - y1 + 1);
}

// Stores the screen size; all statistics start at 0.
Meter::Meter(uint16_t width, uint16_t height) : width_(width), height_(height) {}

// Opens a frame: remembers the start time and clears the area of a frame that never ended.
void Meter::begin(uint32_t now_us)
{
  started_ = true;
  start_us_ = now_us;
  area_px_ = 0;
}

// Sums the clipped area; saturates instead of wrapping (overlapping areas can exceed the screen).
void Meter::add_area(const Area &a)
{
  const uint32_t px = area_px(a, width_, height_);
  area_px_ = (px > UINT32_MAX - area_px_) ? UINT32_MAX : area_px_ + px;
}

// Closes the frame: last/max render time and area, full-frame count; the next frame needs a new begin().
void Meter::end(uint32_t now_us)
{
  // Unsigned difference: correct across a wrap of the microsecond clock.
  const uint32_t took = started_ ? now_us - start_us_ : 0;
  const uint32_t screen_px = static_cast<uint32_t>(width_) * height_;
  ++stats_.frames;
  stats_.render_us_last = took;
  stats_.render_us_max = std::max(stats_.render_us_max, took);
  stats_.area_px_last = area_px_;
  stats_.area_px_max = std::max(stats_.area_px_max, area_px_);
  if (screen_px > 0 && area_px_ >= screen_px)
  {
    ++stats_.full_frames;
  }
  started_ = false;
  area_px_ = 0;
}

// Counts an unconfirmed frame switch.
void Meter::note_switch(bool confirmed)
{
  if (!confirmed)
  {
    ++stats_.switch_late;
  }
}

} // namespace frame_stats

// Reference copies of the unclipped HiResCanvas box/line loops as they were before Z-867 (A6-03).
// Used only by test_smartpanel_oled to show that the clipped production loops write a byte-identical buffer.
// Pure C++, no state; buffers are kHiResW × kHiResH bytes.
#pragma once

#include <cmath>
#include <cstdint>

#include "oled_canvas.h"

namespace oled_ref
{

using smartpanel_oled::kHiResH;
using smartpanel_oled::kHiResW;

// Adds or subtracts alpha15 (0..15) of full intensity at one hi-res pixel; off-buffer pixels are ignored.
inline void blend(std::uint8_t *buf, int hx, int hy, int alpha15, int colour)
{
  if (hx < 0 || hx >= kHiResW || hy < 0 || hy >= kHiResH) { return; }
  std::uint8_t &px = buf[hy * kHiResW + hx];
  const int delta = (alpha15 * 255 + 7) / 15;
  const int v = colour != 0 ? static_cast<int>(px) + delta : static_cast<int>(px) - delta;
  px = static_cast<std::uint8_t>(v > 255 ? 255 : (v < 0 ? 0 : v));
}

// Unclipped box: visits every hi-res pixel of [3*x0, 3*x1+2] × [3*y0, 3*y1+2] (white or black only).
inline void box(std::uint8_t *buf, int x0, int y0, int x1, int y1, int colour)
{
  if (x0 > x1) { const int t = x0; x0 = x1; x1 = t; }
  if (y0 > y1) { const int t = y0; y0 = y1; y1 = t; }
  const std::uint8_t val = colour != 0 ? 255u : 0u;
  for (int hy = y0 * 3; hy <= y1 * 3 + 2; ++hy)
  {
    if (hy < 0 || hy >= kHiResH) { continue; }
    for (int hx = x0 * 3; hx <= x1 * 3 + 2; ++hx)
    {
      if (hx < 0 || hx >= kHiResW) { continue; }
      buf[hy * kHiResW + hx] = val;
    }
  }
}

// Unclipped antialiased line with a square root per pixel (white or black only).
inline void line(std::uint8_t *buf, int x0, int y0, int x1, int y1, int colour)
{
  const float hx0 = static_cast<float>(x0 * 3 + 1);
  const float hy0 = static_cast<float>(y0 * 3 + 1);
  const float hx1 = static_cast<float>(x1 * 3 + 1);
  const float hy1 = static_cast<float>(y1 * 3 + 1);
  const float dx = hx1 - hx0;
  const float dy = hy1 - hy0;
  const float len2 = dx * dx + dy * dy;
  const std::uint8_t full_val = colour != 0 ? 255u : 0u;
  for (int hy = static_cast<int>(std::fmin(hy0, hy1)) - 3; hy <= static_cast<int>(std::fmax(hy0, hy1)) + 3; ++hy)
  {
    if (hy < 0 || hy >= kHiResH) { continue; }
    for (int hx = static_cast<int>(std::fmin(hx0, hx1)) - 3; hx <= static_cast<int>(std::fmax(hx0, hx1)) + 3; ++hx)
    {
      if (hx < 0 || hx >= kHiResW) { continue; }
      float dist;
      if (len2 < 0.25f)
      {
        const float ex = static_cast<float>(hx) - hx0;
        const float ey = static_cast<float>(hy) - hy0;
        dist = std::sqrt(ex * ex + ey * ey);
      }
      else
      {
        dist = std::fabs(dx * (static_cast<float>(hy) - hy0) - dy * (static_cast<float>(hx) - hx0)) / std::sqrt(len2);
      }
      if (dist >= 2.5f) { continue; }
      if (dist <= 1.5f)
      {
        buf[hy * kHiResW + hx] = full_val;
      }
      else
      {
        blend(buf, hx, hy, static_cast<int>((2.5f - dist) * 15.0f + 0.5f), colour);
      }
    }
  }
}

} // namespace oled_ref

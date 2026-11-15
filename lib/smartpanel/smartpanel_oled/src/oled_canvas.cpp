// Canvas backends for the SmartPanel OLED renderer.
// Implements MonoCanvas (1-bit, 128×64) and HiResCanvas (8-bit intensity, 384×192).
//
// MonoCanvas is a thin wrapper around Framebuffer128x64: every logical operation maps
// directly to a 1-bit framebuffer operation with the same result as the original
// primitives.  All existing OLED tests that use Framebuffer128x64 pass unchanged.
//
// HiResCanvas maps logical coordinates to a 384×192 8-bit intensity buffer:
//   - point / box: 3×3 block of 255 (white) or 0 (black)
//   - line: 3-px-wide with antialiased fringe (coverage by perpendicular distance)
//   - text: 4-bit alpha from oled_fonts_hires.h; logical advance × 3 = hi-res advance; a size whose
//     hi-res bitmaps are not loaded (asset image, D-47) is drawn with the 1-bit font as 3×3 blocks
//   - icon: Scale3x (EPX) edge-smoothing upscale of the 1-bit source bitmap
//
// Black drawing (colour == 0) writes 0 (dark) instead of 255 (white) for all primitives,
// providing erase semantics consistent with MonoCanvas behaviour.
//
// No hardware or OS dependencies; callable from any context.

#include "oled_canvas.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cmath>

#include "oled_fonts.h"
#include "oled_utf8.h"
#include "oled_fonts_hires.h"

namespace smartpanel_oled
{

// ---------------------------------------------------------------------------
// MonoCanvas – thin wrapper around Framebuffer128x64

// Clears the framebuffer to all-black.
void MonoCanvas::clear()
{
  fb_.clear();
}

// Sets one pixel: white for colour 1, black for 0, inverted for kColourXor.
void MonoCanvas::point(int x, int y, int colour)
{
  fb_.set_pixel(x, y, colour == kColourXor ? !fb_.get_pixel(x, y) : colour != 0);
}

// Draws a line using Bresenham's algorithm (mirrors oled_renderer.cpp draw_line).
void MonoCanvas::line(int x0, int y0, int x1, int y1, int colour)
{
  int dx = x1 - x0;
  int dy = y1 - y0;
  const int adx = dx < 0 ? -dx : dx;
  const int ady = dy < 0 ? -dy : dy;
  const int sx  = dx >= 0 ? 1 : -1;
  const int sy  = dy >= 0 ? 1 : -1;
  int err = adx - ady;
  int x = x0, y = y0;
  const int limit = adx > ady ? adx + 1 : ady + 1;
  for (int i = 0; i <= limit; ++i)
  {
    point(x, y, colour);
    if (x == x1 && y == y1) { break; }
    const int e2 = 2 * err;
    if (e2 > -ady) { err -= ady; x += sx; }
    if (e2 <  adx) { err += adx; y += sy; }
  }
}

// Fills a rectangle (mirrors oled_renderer.cpp draw_box); only its part on the canvas is visited.
void MonoCanvas::box(int x0, int y0, int x1, int y1, int colour)
{
  if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
  if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
  if (!clip_span(x0, x1, Framebuffer128x64::kWidth) || !clip_span(y0, y1, Framebuffer128x64::kHeight)) { return; }
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x)
      point(x, y, colour);
}

// Draws a UTF-8 string (mirrors oled_renderer.cpp draw_text).
// Returns the logical pen x after the last glyph.
int MonoCanvas::text(int x, int y, const char *str, int font_size,
                     bool clip_x, int colour)
{
  if (str == nullptr || *str == '\0') { return x; }
  const bool white = (colour != 0);
  const char *p = str;
  while (*p != '\0')
  {
    const std::uint32_t cp = utf8_next(&p);
    if (cp == 0) { continue; }
    GlyphInfo g;
    if (!find_glyph(font_size, cp, g)) { continue; }
    if (clip_x && x >= Framebuffer128x64::kWidth) { break; }
    for (int row = 0; row < static_cast<int>(g.height); ++row)
    {
      const int fy = y + g.y_off + row;
      if (fy < 0 || fy >= Framebuffer128x64::kHeight) { continue; }
      for (int col = 0; col < static_cast<int>(g.width); ++col)
      {
        const int fx = x + g.x_off + col;
        if (clip_x && (fx < 0 || fx >= Framebuffer128x64::kWidth)) { continue; }
        const int  byte_idx = row * g.bpr + col / 8;
        const int  bit      = 7 - (col % 8);
        const bool lit      = (g.data[byte_idx] >> bit) & 1u;
        if (lit) { fb_.set_pixel(fx, fy, white); }
      }
    }
    x += static_cast<int>(g.advance);
  }
  return x;
}

// Draws an icon bitmap (mirrors oled_renderer.cpp draw_icon).
void MonoCanvas::icon(int x, int y, const IconBitmap &bm, bool invert)
{
  for (int row = 0; row < static_cast<int>(bm.height); ++row)
  {
    for (int col = 0; col < static_cast<int>(bm.width); ++col)
    {
      const int  byte_idx = row * bm.bpr + col / 8;
      const int  bit      = 7 - (col % 8);
      bool       lit      = (bm.data[byte_idx] >> bit) & 1u;
      if (invert) { lit = !lit; }
      if (lit) { fb_.set_pixel(x + col, y + row, true); }
    }
  }
}

// Clamps both ends of a non-empty span to the canvas; false when the span lies wholly outside it.
bool clip_span(int &lo, int &hi, int size)
{
  if (hi < 0 || lo >= size) { return false; }
  if (lo < 0) { lo = 0; }
  if (hi >= size) { hi = size - 1; }
  return true;
}

// ---------------------------------------------------------------------------
// HiResCanvas helpers

namespace
{

// Sets a single hi-res pixel to `val`, clamped to the buffer bounds.
inline void hires_set(std::uint8_t *buf, int hx, int hy, std::uint8_t val)
{
  if (hx < 0 || hx >= kHiResW || hy < 0 || hy >= kHiResH) { return; }
  buf[hy * kHiResW + hx] = val;
}

// Reads a single hi-res pixel; returns 0 when out of bounds.
inline std::uint8_t hires_get(const std::uint8_t *buf, int hx, int hy)
{
  if (hx < 0 || hx >= kHiResW || hy < 0 || hy >= kHiResH) { return 0; }
  return buf[hy * kHiResW + hx];
}

// Blends a hi-res pixel with alpha (0–15).
// White (colour != 0): adds alpha/15 * 255; clamps to 255.
// Black (colour == 0): subtracts alpha/15 * 255; clamps to 0.
inline void hires_blend(std::uint8_t *buf, int hx, int hy, int alpha15, int colour)
{
  if (hx < 0 || hx >= kHiResW || hy < 0 || hy >= kHiResH) { return; }
  std::uint8_t &px = buf[hy * kHiResW + hx];
  // alpha15 is in [0, 15]; delta = alpha15 * 17 ≈ alpha15 * 255 / 15
  const int delta = (alpha15 * 255 + 7) / 15;
  if (colour != 0)
  {
    const int v = static_cast<int>(px) + delta;
    px = static_cast<std::uint8_t>(v > 255 ? 255 : v);
  }
  else
  {
    const int v = static_cast<int>(px) - delta;
    px = static_cast<std::uint8_t>(v < 0 ? 0 : v);
  }
}

// Fills a 3×3 hi-res block at (3*lx, 3*ly) with `val`.
inline void hires_block3x3(std::uint8_t *buf, int lx, int ly, std::uint8_t val)
{
  const int hx0 = lx * 3;
  const int hy0 = ly * 3;
  for (int dy = 0; dy < 3; ++dy)
  {
    const int hy = hy0 + dy;
    if (hy < 0 || hy >= kHiResH) { continue; }
    for (int dx = 0; dx < 3; ++dx)
    {
      const int hx = hx0 + dx;
      if (hx < 0 || hx >= kHiResW) { continue; }
      buf[hy * kHiResW + hx] = val;
    }
  }
}

// Inverts the 3×3 hi-res block at (3*lx, 3*ly) (XOR draw colour).
inline void hires_invert3x3(std::uint8_t *buf, int lx, int ly)
{
  for (int dy = 0; dy < 3; ++dy)
  {
    const int hy = ly * 3 + dy;
    if (hy < 0 || hy >= kHiResH) { continue; }
    for (int dx = 0; dx < 3; ++dx)
    {
      const int hx = lx * 3 + dx;
      if (hx < 0 || hx >= kHiResW) { continue; }
      buf[hy * kHiResW + hx] = static_cast<std::uint8_t>(255u - buf[hy * kHiResW + hx]);
    }
  }
}

// Logical canvas width (the hi-res buffer is 3x).
constexpr int kLogicalW = kHiResW / 3;

// Draws `str` with the 1-bit low-res font, every lit pixel as a 3x3 hi-res block (the text of a size whose
// hi-res bitmaps are not loaded, D-47: same glyph positions as MonoCanvas, no antialiasing).  Returns the
// logical pen x after the last glyph.
int lowres_text(std::uint8_t *buf, int x, int y, const char *str, int font_size, bool clip_x, int colour)
{
  const std::uint8_t val = (colour != 0) ? 255u : 0u;
  const char *p = str;
  while (*p != '\0')
  {
    const std::uint32_t cp = utf8_next(&p);
    if (cp == 0) { continue; }
    GlyphInfo g;
    if (!find_glyph(font_size, cp, g)) { continue; }
    if (clip_x && x >= kLogicalW) { break; }
    for (int row = 0; row < static_cast<int>(g.height); ++row)
    {
      for (int col = 0; col < static_cast<int>(g.width); ++col)
      {
        const int fx = x + g.x_off + col;
        if (clip_x && (fx < 0 || fx >= kLogicalW)) { continue; }
        const int byte_idx = row * g.bpr + col / 8;
        const int bit = 7 - (col % 8);
        if (((g.data[byte_idx] >> bit) & 1u) != 0) { hires_block3x3(buf, fx, y + g.y_off + row, val); }
      }
    }
    x += static_cast<int>(g.advance);
  }
  return x;
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// HiResCanvas

// Clears the buffer to all-black (0).
void HiResCanvas::clear()
{
  std::memset(buf_, 0, static_cast<std::size_t>(kHiResBufBytes));
}

// Reads intensity at hi-res pixel (hx, hy).
std::uint8_t HiResCanvas::get_pixel(int hx, int hy) const
{
  return hires_get(buf_, hx, hy);
}

// XOR line: the logical Bresenham pixels inverted once each (no antialiased fringe, which an inversion cannot blend).
void HiResCanvas::xor_line(int x0, int y0, int x1, int y1)
{
  const int adx = x1 > x0 ? x1 - x0 : x0 - x1;
  const int ady = y1 > y0 ? y1 - y0 : y0 - y1;
  const int sx  = x1 >= x0 ? 1 : -1;
  const int sy  = y1 >= y0 ? 1 : -1;
  int err = adx - ady;
  int x = x0;
  int y = y0;
  for (;;)
  {
    hires_invert3x3(buf_, x, y);
    if (x == x1 && y == y1) { break; }
    const int e2 = 2 * err;
    if (e2 > -ady) { err -= ady; x += sx; }
    if (e2 <  adx) { err += adx; y += sy; }
  }
}

// Draws a 3×3 hi-res block for logical pixel (x, y).
void HiResCanvas::point(int x, int y, int colour)
{
  if (colour == kColourXor)
  {
    hires_invert3x3(buf_, x, y);
    return;
  }
  const std::uint8_t val = (colour != 0) ? 255u : 0u;
  hires_block3x3(buf_, x, y, val);
}

// Fills a hi-res rectangle covering the 3×3 blocks for each logical pixel in [x0,x1]×[y0,y1].
// End coordinates are inclusive in logical space; the hi-res region is [3*x0, 3*x1+2]×[3*y0, 3*y1+2].
void HiResCanvas::box(int x0, int y0, int x1, int y1, int colour)
{
  if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
  if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
  if (colour == kColourXor)
  {
    // XOR: every logical pixel of the box inverted once; logical pixels off the canvas change nothing.
    if (!clip_span(x0, x1, kHiResW / 3) || !clip_span(y0, y1, kHiResH / 3)) { return; }
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x)
        hires_invert3x3(buf_, x, y);
    return;
  }
  const std::uint8_t val = (colour != 0) ? 255u : 0u;
  int hx0 = x0 * 3;
  int hy0 = y0 * 3;
  int hx1 = x1 * 3 + 2;
  int hy1 = y1 * 3 + 2;
  if (!clip_span(hx0, hx1, kHiResW) || !clip_span(hy0, hy1, kHiResH)) { return; }
  for (int hy = hy0; hy <= hy1; ++hy)
  {
    std::memset(buf_ + hy * kHiResW + hx0, val, static_cast<std::size_t>(hx1 - hx0 + 1));
  }
}

// Draws a 3-px-wide antialiased line in hi-res space.
// Strategy: the hi-res segment is from (3*x0+1, 3*y0+1) to (3*x1+1, 3*y1+1) (centre of
// the 3×3 blocks).  Coverage by perpendicular distance:
//   dist <= 1.5 px → full intensity (solid 3-px-wide core)
//   1.5 < dist < 2.5 px → linear taper (antialiased fringe)
//   dist >= 2.5 px → transparent
// For horizontal or vertical single-pixel lines this gives a solid 3-px bar.
void HiResCanvas::line(int x0, int y0, int x1, int y1, int colour)
{
  if (colour == kColourXor)
  {
    xor_line(x0, y0, x1, y1);
    return;
  }
  // Map logical pixel centres to hi-res (use centre of 3×3 block = offset 1).
  const float hx0 = static_cast<float>(x0 * 3 + 1);
  const float hy0 = static_cast<float>(y0 * 3 + 1);
  const float hx1 = static_cast<float>(x1 * 3 + 1);
  const float hy1 = static_cast<float>(y1 * 3 + 1);

  const float dx = hx1 - hx0;
  const float dy = hy1 - hy0;
  const float len2 = dx * dx + dy * dy;

  // Bounding box of touched hi-res pixels (±3 px from both endpoints for fringe), clipped to the buffer (A6-03).
  int box_x0 = static_cast<int>(std::fmin(hx0, hx1)) - 3;
  int box_y0 = static_cast<int>(std::fmin(hy0, hy1)) - 3;
  int box_x1 = static_cast<int>(std::fmax(hx0, hx1)) + 3;
  int box_y1 = static_cast<int>(std::fmax(hy0, hy1)) + 3;
  if (!clip_span(box_x0, box_x1, kHiResW) || !clip_span(box_y0, box_y1, kHiResH)) { return; }

  const std::uint8_t full_val = (colour != 0) ? 255u : 0u;
  if (len2 < 0.25f)
  {
    point_line(box_x0, box_y0, box_x1, box_y1, hx0, hy0, full_val, colour);
    return;
  }
  // Segment length, computed once: the per-pixel division by it gives the same float as before.
  const float len = std::sqrt(len2);
  // Walk the major axis; across it the distance grows by |major delta| / len (≥ 1/√2) per pixel, so every pixel
  // closer than 2.5 lies within 2.5 · len / |major delta| of the line centre.  One pixel of margin keeps float
  // rounding at the edge on the inside; the coverage formula is unchanged, so the output is the same as a scan of
  // the whole bounding box.
  const bool x_major = std::fabs(dx) >= std::fabs(dy);
  const float d_major = x_major ? dx : dy;
  const float d_minor = x_major ? dy : dx;
  const float half = 2.5f * len / std::fabs(d_major) + 1.0f;
  const int maj_lo = x_major ? box_x0 : box_y0;
  const int maj_hi = x_major ? box_x1 : box_y1;
  const int min_lo = x_major ? box_y0 : box_x0;
  const int min_hi = x_major ? box_y1 : box_x1;
  const float maj0 = x_major ? hx0 : hy0;
  const float min0 = x_major ? hy0 : hx0;
  for (int m = maj_lo; m <= maj_hi; ++m)
  {
    const float centre = min0 + (static_cast<float>(m) - maj0) * d_minor / d_major;
    const int lo = std::max(min_lo, static_cast<int>(std::floor(centre - half)));
    const int hi = std::min(min_hi, static_cast<int>(std::ceil(centre + half)));
    for (int n = lo; n <= hi; ++n)
    {
      const int hx = x_major ? m : n;
      const int hy = x_major ? n : m;
      // Perpendicular distance from the pixel centre to the infinite line.
      const float dist = std::fabs(dx * (static_cast<float>(hy) - hy0)
                                 - dy * (static_cast<float>(hx) - hx0)) / len;
      cover_pixel(hx, hy, dist, full_val, colour);
    }
  }
}

// Degenerate line (single point) of line(): every pixel of the clipped box by its distance to the endpoint.  sqrt
// is correctly rounded and monotonic, so comparing the square with 2.5² and 1.5² (exact in float) decides like the
// root; the root is taken only in the fringe.
void HiResCanvas::point_line(int box_x0, int box_y0, int box_x1, int box_y1, float hx0, float hy0,
                             std::uint8_t full_val, int colour)
{
  for (int hy = box_y0; hy <= box_y1; ++hy)
  {
    for (int hx = box_x0; hx <= box_x1; ++hx)
    {
      const float ex = static_cast<float>(hx) - hx0;
      const float ey = static_cast<float>(hy) - hy0;
      const float d2 = ex * ex + ey * ey;
      if (d2 < 6.25f)
      {
        cover_pixel(hx, hy, d2 <= 2.25f ? 0.0f : std::sqrt(d2), full_val, colour);
      }
    }
  }
}

// Writes one line pixel by its distance from the line: full (solid) within 1.5 px (3-px-wide core), linear taper
// to 0 at 2.5 px, nothing beyond.  Called only by line() with a pixel inside the buffer.
void HiResCanvas::cover_pixel(int hx, int hy, float dist, std::uint8_t full_val, int colour)
{
  if (dist >= 2.5f) { return; }
  if (dist <= 1.5f)
  {
    buf_[hy * kHiResW + hx] = full_val;
    return;
  }
  // Fringe taper: alpha proportional to (2.5 - dist) / 1.0
  const int alpha15 = static_cast<int>((2.5f - dist) * 15.0f + 0.5f);
  hires_blend(buf_, hx, hy, alpha15, colour);
}

// Draws a UTF-8 string using 4-bit-per-pixel hi-res fonts.
// The hi-res pen starts at (3*x, 3*y); each glyph advances 3× the logical advance.
// Returns the logical pen x after the last glyph.
int HiResCanvas::text(int x, int y, const char *str, int font_size,
                      bool clip_x, int colour)
{
  if (str == nullptr || *str == '\0') { return x; }
  // Without the hi-res bitmaps of this size (asset image missing or refused) the text stays readable.
  if (!hires_font_ready(font_size)) { return lowres_text(buf_, x, y, str, font_size, clip_x, colour); }
  // Hi-res pen position (top-left of cap height in hi-res pixels).
  int hpen_x = x * 3;
  const int hpen_y = y * 3;
  const char *p = str;
  while (*p != '\0')
  {
    const std::uint32_t cp = utf8_next(&p);
    if (cp == 0) { continue; }
    HiResGlyphInfo g;
    if (!find_hires_glyph(font_size, cp, g)) { continue; }
    // Clip right edge in logical coordinates.
    if (clip_x && hpen_x >= kHiResW) { break; }
    const int gx0 = hpen_x + g.x_off;
    const int gy0 = hpen_y + g.y_off;
    for (int row = 0; row < static_cast<int>(g.height); ++row)
    {
      const int hy = gy0 + row;
      if (hy < 0 || hy >= kHiResH) { continue; }
      for (int col = 0; col < static_cast<int>(g.width); ++col)
      {
        const int hx = gx0 + col;
        if (clip_x && (hx < 0 || hx >= kHiResW)) { continue; }
        // 4-bit alpha: high nibble = even columns, low nibble = odd columns.
        const int  byte_idx = row * static_cast<int>(g.bpr) + col / 2;
        const int  shift    = (col % 2 == 0) ? 4 : 0;
        const int  alpha15  = (g.data[byte_idx] >> shift) & 0x0Fu;
        if (alpha15 > 0)
        {
          hires_blend(buf_, hx, hy, alpha15, colour);
        }
      }
    }
    hpen_x += static_cast<int>(g.advance);
  }
  // Convert hi-res pen back to logical pen (round down to nearest logical pixel).
  return hpen_x / 3;
}

// ---------------------------------------------------------------------------
// Scale3x (EPX) helper

namespace
{

// Returns the 1-bit value of source pixel (sx, sy) in a 1-bit icon bitmap.
// Returns 0 (black) for out-of-bounds positions.
inline int icon_px(const IconBitmap &bm, int sx, int sy)
{
  if (sx < 0 || sx >= static_cast<int>(bm.width) ||
      sy < 0 || sy >= static_cast<int>(bm.height)) { return 0; }
  const int byte_idx = sy * static_cast<int>(bm.bpr) + sx / 8;
  const int bit      = 7 - (sx % 8);
  return (bm.data[byte_idx] >> bit) & 1;
}

// Returns true when EPX edge-smoothing applies to the F pixel: both D-A and B-A edges agree.
// Caller ensures A != C and D != B (EPX condition already checked).
static inline bool epx_f(int P, int A, int B, int D)
{
  return (D == A && P != B) || (B == A && P != D);
}

// Returns true when EPX edge-smoothing applies to the H pixel: left edge from above or below.
static inline bool epx_h(int P, int A, int C, int D)
{
  return (A == D && P != C) || (C == D && P != A);
}

// Returns true when EPX edge-smoothing applies to the J pixel: right edge from above or below.
static inline bool epx_j(int P, int A, int B, int C)
{
  return (A == B && P != C) || (C == B && P != A);
}

// Returns true when EPX edge-smoothing applies to the L pixel: both D-C and B-C edges agree.
static inline bool epx_l(int P, int B, int C, int D)
{
  return (D == C && P != B) || (B == C && P != D);
}

// Fills the EPX branch of the 3×3 output block (called only when A != C and D != B).
// Each pixel is either the smoothing neighbour (vA/vB/vC/vD) or vP unchanged.
static void scale3x_epx_branch(int P, int A, int B, int C, int D,
                                std::uint8_t out[3][3])
{
  const std::uint8_t vA = static_cast<std::uint8_t>(A) * 255u;
  const std::uint8_t vB = static_cast<std::uint8_t>(B) * 255u;
  const std::uint8_t vC = static_cast<std::uint8_t>(C) * 255u;
  const std::uint8_t vD = static_cast<std::uint8_t>(D) * 255u;
  const std::uint8_t vP = static_cast<std::uint8_t>(P) * 255u;
  out[0][0] = (D == A) ? vA : vP;
  out[0][1] = epx_f(P, A, B, D) ? vA : vP;
  out[0][2] = (B == A) ? vA : vP;
  out[1][0] = epx_h(P, A, C, D) ? vD : vP;
  out[1][1] = vP;
  out[1][2] = epx_j(P, A, B, C) ? vB : vP;
  out[2][0] = (D == C) ? vC : vP;
  out[2][1] = epx_l(P, B, C, D) ? vC : vP;
  out[2][2] = (B == C) ? vC : vP;
}

// Computes the Scale3x (AdvMAME3x) output for one source pixel and its 4 neighbours.
// P, A, B, C, D ∈ {0,1}: P=centre, A=above, B=right, C=below, D=left.
// Fills out[3][3] (row-major: top-left first) with intensity values 0 or 255.
static void scale3x_compute(int P, int A, int B, int C, int D,
                             std::uint8_t out[3][3])
{
  if (A != C && D != B)
  {
    // EPX edge detected: apply smoothing.
    scale3x_epx_branch(P, A, B, C, D, out);
  }
  else
  {
    // No diagonal edge: all 9 output pixels equal P.
    const std::uint8_t vP = static_cast<std::uint8_t>(P) * 255u;
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 3; ++c)
        out[r][c] = vP;
  }
}

// Writes a Scale3x 3× upscaled block for source pixel (sx, sy) into the hi-res buffer.
// `invert` swaps 1↔0 in the source (icon inversion).  Clips writes to the buffer bounds.
void scale3x_block(std::uint8_t *buf, int hx0, int hy0,
                   const IconBitmap &bm, int sx, int sy, bool invert)
{
  auto px = [&](int x, int y) -> int
  {
    int v = icon_px(bm, x, y);
    if (invert) { v = 1 - v; }
    return v;
  };
  std::uint8_t out[3][3];
  scale3x_compute(px(sx, sy), px(sx, sy - 1), px(sx + 1, sy),
                  px(sx, sy + 1), px(sx - 1, sy), out);
  for (int dr = 0; dr < 3; ++dr)
  {
    const int hy = hy0 + dr;
    if (hy < 0 || hy >= kHiResH) { continue; }
    for (int dc = 0; dc < 3; ++dc)
    {
      const int hx = hx0 + dc;
      if (hx < 0 || hx >= kHiResW) { continue; }
      buf[hy * kHiResW + hx] = out[dr][dc];
    }
  }
}

} // anonymous namespace

// Draws an icon upscaled 3× with Scale3x (EPX) into the hi-res buffer.
// Logical origin (x, y) maps to hi-res (3*x, 3*y).
void HiResCanvas::icon(int lx, int ly, const IconBitmap &bm, bool invert)
{
  const int hx_orig = lx * 3;
  const int hy_orig = ly * 3;
  for (int sy = 0; sy < static_cast<int>(bm.height); ++sy)
  {
    for (int sx = 0; sx < static_cast<int>(bm.width); ++sx)
    {
      const int hx0 = hx_orig + sx * 3;
      const int hy0 = hy_orig + sy * 3;
      scale3x_block(buf_, hx0, hy0, bm, sx, sy, invert);
    }
  }
}

namespace
{

// Grey RGB565 value for an intensity 0..255 (r = g = b, rounded to 5/6/5 bits).
constexpr std::uint16_t grey565(int i)
{
  return static_cast<std::uint16_t>((((i * 31 + 127) / 255) << 11) | (((i * 63 + 127) / 255) << 5) |
                                    ((i * 31 + 127) / 255));
}

// Intensity → RGB565 lookup table, built at compile time so it sits in Flash (a mutable static table
// filled on first use took 512 B of SRAM).
constexpr std::array<std::uint16_t, 256> make_grey565_lut()
{
  std::array<std::uint16_t, 256> lut{};
  for (int i = 0; i < 256; ++i)
  {
    lut[static_cast<std::size_t>(i)] = grey565(i);
  }
  return lut;
}
constexpr std::array<std::uint16_t, 256> kGrey565Lut = make_grey565_lut();

} // namespace

// Converts the intensity buffer to RGB565: intensity 255 → 0xFFFF (white), 0 → 0x0000 (black).
void HiResCanvas::to_rgb565(std::uint16_t *dest, int dest_stride) const
{
  if (dest == nullptr) { return; }
  for (int hy = 0; hy < kHiResH; ++hy)
  {
    const std::uint8_t *src_row = buf_ + hy * kHiResW;
    std::uint16_t *dst_row = dest + hy * dest_stride;
    for (int hx = 0; hx < kHiResW; ++hx)
    {
      dst_row[hx] = kGrey565Lut[src_row[hx]];
    }
  }
}

} // namespace smartpanel_oled

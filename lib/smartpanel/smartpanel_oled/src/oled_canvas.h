#pragma once

// Canvas abstraction for the SmartPanel OLED renderer.
// All drawing commands use logical OLED coordinates (128×64 space).
//
// Two concrete backends:
//   MonoCanvas   – writes into a Framebuffer128x64 (1-bit, 128×64).
//                  Produces the same output as the pre-stage-13 renderer; all existing
//                  OLED native tests use this backend via the unchanged render() API.
//   HiResCanvas  – writes into a 384×192 8-bit intensity buffer (white=255, black=0).
//                  Each logical pixel maps to a 3×3 block of hi-res pixels.
//                  Lines are 3 px wide with antialiased edges (coverage by distance to
//                  the segment centre-line).  Text uses the 4-bit alpha fonts from
//                  oled_fonts_hires.h.  Icons are upscaled 3× with Scale3x (EPX).
//                  Colour 0 (black) lowers intensity by the same amount as white raises
//                  it, so drawing black on a white area erases it.
//
// Canvas::text() returns the logical pen x after the last glyph.  All other
// coordinates are logical.  Backends translate to their native resolution internally.
//
// Thread safety: not thread-safe; called only from the ui task.
// No hardware or OS dependencies; callable from any context (tests included).

#include <cstdint>
#include <cstddef>

#include "oled_renderer.h"   // Framebuffer128x64
#include "icon_table.h"      // IconBitmap, IconTable

namespace smartpanel_oled
{

// Draw colour that inverts the pixels (u8g2 colour 2, XOR).
constexpr int kColourXor = 2;


// ---------------------------------------------------------------------------
// Abstract Canvas

// Drawing canvas in logical OLED coordinates (128 wide × 64 tall).
// White = colour 1 (lit), black = colour 0 (dark), colour kColourXor (2) inverts the pixels (u8g2 XOR draw colour of
// the SmartPanel FreeDraw, docs/smartpanel-firmware/reference/screens.md).
class Canvas
{
public:
  // Clears the canvas (all black / zero intensity).
  virtual void clear() = 0;

  // Draws one pixel at logical (x, y); white when colour is 1, black for 0, inverted for kColourXor.
  virtual void point(int x, int y, int colour) = 0;

  // Draws a line from (x0,y0) to (x1,y1); colours as point().
  virtual void line(int x0, int y0, int x1, int y1, int colour) = 0;

  // Fills a rectangle from (x0,y0) to (x1,y1) inclusive; colours as point().
  virtual void box(int x0, int y0, int x1, int y1, int colour) = 0;

  // Draws UTF-8 string `text` at logical pen (x, y) with font_size (1/2/3).
  // Clip right edge at x = 128 when clip_x is true.
  // Returns the logical x after the last glyph (for chaining).
  // White when colour != 0; black-draw dims intensity.
  virtual int text(int x, int y, const char *str, int font_size,
                   bool clip_x = true, int colour = 1) = 0;

  // Draws icon bitmap at logical (x, y).  Inverts all pixels when invert is true.
  // Clipped at the logical canvas edges.
  virtual void icon(int x, int y, const IconBitmap &bm, bool invert) = 0;

  virtual ~Canvas() = default;
};

// ---------------------------------------------------------------------------
// MonoCanvas – wraps Framebuffer128x64

// Mono (1-bit) canvas that writes directly into a Framebuffer128x64.
// Produces identical output to the pre-stage-13 primitives.
// Called only from native tests and the monochrome render() wrapper.
class MonoCanvas final : public Canvas
{
public:
  // Constructs a MonoCanvas over `fb`.  The framebuffer must outlive the canvas.
  explicit MonoCanvas(Framebuffer128x64 &fb) : fb_(fb) {}

  // Clears the framebuffer.
  void clear() override;

  // Sets one pixel.
  void point(int x, int y, int colour) override;

  // Draws a line with Bresenham's algorithm.
  void line(int x0, int y0, int x1, int y1, int colour) override;

  // Fills a rectangle.
  void box(int x0, int y0, int x1, int y1, int colour) override;

  // Draws UTF-8 string.
  int text(int x, int y, const char *str, int font_size,
           bool clip_x = true, int colour = 1) override;

  // Draws icon bitmap.
  void icon(int x, int y, const IconBitmap &bm, bool invert) override;

private:
  Framebuffer128x64 &fb_;
};

// ---------------------------------------------------------------------------
// HiResIntensityBuffer – 384×192 8-bit intensity buffer

// Dimensions of the hi-res intensity buffer (3× the 128×64 logical canvas).
static constexpr int kHiResW = 384;
static constexpr int kHiResH = 192;

// Size in bytes of the hi-res intensity buffer.
static constexpr int kHiResBufBytes = kHiResW * kHiResH; // 73 728

// Clips the inclusive span [lo, hi] (lo <= hi) to [0, size - 1] in place.  Returns false when nothing of the span is
// inside (the caller draws nothing).  Bounds drawing loops by the canvas, not by script input (any byte 0..255, A6-03).
bool clip_span(int &lo, int &hi, int size);

// ---------------------------------------------------------------------------
// HiResCanvas – writes into a 384×192 8-bit intensity buffer

// Hi-res (8-bit intensity) canvas that writes into an externally-owned
// 384×192 uint8_t buffer in PSRAM.  The buffer must outlive this canvas.
//
// Coordinate mapping: logical (lx, ly) → hi-res (3*lx, 3*ly).
// point / box:  3×3 block of 255 (white) or 0 (black).
// line:         3 px wide (centre + ±1 px coverage) with antialiased edges by
//               perpendicular distance to the segment.
// text:         4-bit alpha from hi-res fonts; pen stepped by 3× logical advance.
// icon:         Scale3x (EPX) upscaling of the 1-bit source.
//
// Black drawing (colour == 0) writes 0 into the 3×3 block / coverage region,
// providing the same "erase" semantics as MonoCanvas.
class HiResCanvas final : public Canvas
{
public:
  // Constructs a HiResCanvas over `buf` (kHiResBufBytes bytes, caller-owned).
  explicit HiResCanvas(std::uint8_t *buf) : buf_(buf) {}

  // Clears the buffer (all 0 = black).
  void clear() override;

  // Draws a 3×3 block at (3*x, 3*y).
  void point(int x, int y, int colour) override;

  // Draws a 3-px-wide antialiased line.
  void line(int x0, int y0, int x1, int y1, int colour) override;

  // Fills a hi-res rectangle (3*x0, 3*y0) to (3*x1+2, 3*y1+2).
  void box(int x0, int y0, int x1, int y1, int colour) override;

  // Draws UTF-8 string using the 4-bit-per-pixel hi-res fonts; a size without its hi-res bitmaps
  // (hires_font_ready() false) with the 1-bit font upscaled 3×.
  // Returns the logical pen x after the last glyph.
  int text(int x, int y, const char *str, int font_size,
           bool clip_x = true, int colour = 1) override;

  // Draws an icon upscaled 3× with Scale3x (EPX).
  void icon(int x, int y, const IconBitmap &bm, bool invert) override;

  // Returns the intensity at hi-res pixel (hx, hy), or 0 when out of bounds.
  // Used by tests.
  std::uint8_t get_pixel(int hx, int hy) const;

  // Converts the intensity buffer to RGB565 in `dest` (dest_stride pixels wide).
  // lit_threshold > 0: pixel is white when intensity >= lit_threshold, else black (1-bit mode).
  // Passing lit_threshold == 0 uses a smooth gradient (intensity directly → RGB565 grey).
  // The screen always passes lit_threshold == 0 for the smooth OLED look.
  void to_rgb565(std::uint16_t *dest, int dest_stride) const;

private:
  // Writes one antialiased line pixel at in-buffer (hx, hy) by its distance from the line.
  void cover_pixel(int hx, int hy, float dist, std::uint8_t full_val, int colour);

  // Draws the single-point case of line() over the clipped hi-res box around (hx0, hy0).
  void point_line(int box_x0, int box_y0, int box_x1, int box_y1, float hx0, float hy0, std::uint8_t full_val,
                  int colour);

  // Inverts the logical Bresenham pixels of a line (XOR colour).
  void xor_line(int x0, int y0, int x1, int y1);

  std::uint8_t *buf_; // 384×192 row-major, owned externally (PSRAM)


};

} // namespace smartpanel_oled

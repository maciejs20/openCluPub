#pragma once

// IconTable interface for the SmartPanel OLED renderer.
// Maps icon names to 1-bit monochrome bitmaps.
//
// The production table is PanelIconTable (panel_icons.h); the small in-memory table of the native tests is in
// test/native/support/test_icon_table.h.
//
// Bitmap encoding: same as oled_fonts.h – 1 bit per pixel, MSB = leftmost
// pixel, white = 1, rows top-to-bottom, bytes_per_row = ceil(width / 8).
//
// Thread safety: implementations may be read-only after construction; callable
// from any context that the renderer runs in.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace smartpanel_oled
{

// Descriptor of one icon bitmap.
struct IconBitmap
{
  const std::uint8_t *data;  // packed 1-bit rows, row-major, MSB=left
  std::uint8_t        width; // width in pixels
  std::uint8_t        height;// height in pixels
  std::uint8_t        bpr;   // bytes per row = ceil(width / 8)
};

// Abstract icon look-up interface.
// All implementations must be non-allocating on the lookup path.
class IconTable
{
public:
  // Returns true when the icon named `name` is found and fills `out`.
  // `name` is a NUL-terminated string (may have a leading '~' for inversion;
  // the renderer strips the '~' before calling find()).
  // Returns false when the icon is not in the table; the renderer then skips
  // the icon or falls back to the label text (buttons layout).
  virtual bool find(const char *name, IconBitmap &out) const = 0;

  virtual ~IconTable() = default;
};

} // namespace smartpanel_oled

// Antialiased 4-bit-per-pixel font look-up for the SmartPanel hi-res OLED renderer.
// Implements oled_fonts_hires.h: the bitmap blobs handed in from the asset image (D-47) and find_hires_glyph().
//
// The glyph descriptors (kHiResFontNGlyphs) come from the generated header oled_fonts_hires_gen.h, produced by
// scripts/gen/smartpanel_oled_fonts.py together with the blobs, so a descriptor offset is valid for a blob of the
// generated size (checked by set_hires_font_data()).
//
// Glyph look-up is a linear scan over the small descriptor table (114 entries).
//
// No hardware or OS dependencies; callable from any context.

#include "oled_fonts_hires.h"

#include <atomic>
#include <cstdint>
#include <cstddef>

namespace smartpanel_oled
{
namespace
{

// Number of hi-res sizes (font_size 1..3).
constexpr int kSizes = 3;

// Bitmap blob of each size (index font_size - 1); nullptr while not set.  Static, so in internal RAM on the
// board; only load/store are used.
std::atomic<const std::uint8_t *> s_data[kSizes] = {};

// Searches the descriptor table `glyphs` of `count` entries for `cp`; nullptr when absent.
template <typename Desc> const Desc *find_desc(const Desc *glyphs, int count, std::uint32_t cp)
{
  for (int i = 0; i < count; ++i)
  {
    if (glyphs[i].cp == cp) { return &glyphs[i]; }
  }
  return nullptr;
}

// Fills `out` from the descriptor of `cp` (or of '?') in `glyphs` over the blob `data`; false when neither is
// in the table.
template <typename Desc>
bool fill_glyph(const Desc *glyphs, int count, const std::uint8_t *data, std::uint32_t cp,
                HiResGlyphInfo &out)
{
  const Desc *d = find_desc(glyphs, count, cp);
  if (d == nullptr) { d = find_desc(glyphs, count, 0x3Fu); }
  if (d == nullptr) { return false; }
  out.data    = data + d->offset;
  out.width   = d->width;
  out.height  = d->height;
  out.bpr     = d->bpr;
  out.advance = d->advance;
  out.x_off   = d->x_off;
  out.y_off   = d->y_off;
  return true;
}

// True for font_size 1..3.
bool known_size(int font_size)
{
  return font_size >= 1 && font_size <= kSizes;
}

} // namespace

// Generated blob size per size.
std::uint32_t hires_font_data_size(int font_size)
{
  switch (font_size)
  {
    case 1: return kHiResFont1DataSize;
    case 2: return kHiResFont2DataSize;
    case 3: return kHiResFont3DataSize;
    default: return 0;
  }
}

// Generated asset entry name per size.
const char *hires_font_asset(int font_size)
{
  switch (font_size)
  {
    case 1: return kHiResFont1Asset;
    case 2: return kHiResFont2Asset;
    case 3: return kHiResFont3Asset;
    default: return nullptr;
  }
}

// Stores the blob only when its size matches the descriptors (a blob of another generator run would give
// offsets outside it or wrong glyphs).
bool set_hires_font_data(int font_size, const std::uint8_t *data, std::size_t bytes)
{
  if (!known_size(font_size))
  {
    return false;
  }
  if (data != nullptr && bytes != hires_font_data_size(font_size))
  {
    return false;
  }
  s_data[font_size - 1].store(data, std::memory_order_release);
  return true;
}

// Set state of one size.
bool hires_font_ready(int font_size)
{
  return known_size(font_size) && s_data[font_size - 1].load(std::memory_order_acquire) != nullptr;
}

// Finds a hi-res glyph for `cp` in the font table identified by `font_size` (1, 2, or 3).
// Falls back to '?' (0x3F) when `cp` is not in the table.
// Fills `out` and returns true on success; false for an invalid font_size or a size without its bitmaps.
bool find_hires_glyph(int font_size, std::uint32_t cp, HiResGlyphInfo &out)
{
  if (!known_size(font_size))
  {
    return false;
  }
  const std::uint8_t *data = s_data[font_size - 1].load(std::memory_order_acquire);
  if (data == nullptr)
  {
    return false;
  }
  switch (font_size)
  {
    case 1: return fill_glyph(kHiResFont1Glyphs, kHiResFont1GlyphCount, data, cp, out);
    case 2: return fill_glyph(kHiResFont2Glyphs, kHiResFont2GlyphCount, data, cp, out);
    default: return fill_glyph(kHiResFont3Glyphs, kHiResFont3GlyphCount, data, cp, out);
  }
}

} // namespace smartpanel_oled

// Monochrome bitmap font look-up for the SmartPanel OLED renderer.
// Implements find_glyph() declared in oled_fonts.h.
//
// The font data (kFontNData, kFontNGlyphs) comes from the generated header
// oled_fonts_gen.h, produced by scripts/gen/smartpanel_oled_fonts.py.
//
// Glyph look-up is a linear scan over the small descriptor table (114 entries).
// Binary search would be faster but the table is short and this path is not hot.
//
// No hardware or OS dependencies; callable from any context.

#include "oled_fonts.h"

#include <cstdint>
#include <cstddef>

namespace smartpanel_oled
{

// Searches `table[0..count)` for `cp`; returns the descriptor or nullptr. The three generated
// descriptor types (Font1/2/3GlyphDesc) are distinct but share their fields.
template <class Desc> static const Desc *find_desc(const Desc *table, int count, std::uint32_t cp)
{
  for (int i = 0; i < count; ++i)
  {
    if (table[i].cp == cp) { return &table[i]; }
  }
  return nullptr;
}

// Fills `out` with the glyph of `cp` from one font, falling back to '?' (0x3F); returns false
// when neither is in the table.
template <class Desc>
static bool fill_glyph(const Desc *table, int count, const std::uint8_t *data, std::uint32_t cp,
                       GlyphInfo &out)
{
  const Desc *d = find_desc(table, count, cp);
  if (d == nullptr) { d = find_desc(table, count, 0x3Fu); }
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

// Finds a glyph for `cp` in the font table identified by `font_size` (1, 2, or 3).
// Falls back to '?' (0x3F) when `cp` is not in the table.
// Fills `out` and returns true on success; returns false only for invalid font_size.
bool find_glyph(int font_size, std::uint32_t cp, GlyphInfo &out)
{
  switch (font_size)
  {
    case 1:
      return fill_glyph(kFont1Glyphs, kFont1GlyphCount, kFont1Data, cp, out);
    case 2:
      return fill_glyph(kFont2Glyphs, kFont2GlyphCount, kFont2Data, cp, out);
    case 3:
      return fill_glyph(kFont3Glyphs, kFont3GlyphCount, kFont3Data, cp, out);
    default:
      return false;
  }
}

} // namespace smartpanel_oled

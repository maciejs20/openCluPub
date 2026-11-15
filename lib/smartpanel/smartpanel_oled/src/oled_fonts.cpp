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

// Searches kFont1Glyphs for `cp`; returns descriptor pointer or nullptr.
static const Font1GlyphDesc *find1(std::uint32_t cp)
{
  for (int i = 0; i < kFont1GlyphCount; ++i)
  {
    if (kFont1Glyphs[i].cp == cp) { return &kFont1Glyphs[i]; }
  }
  return nullptr;
}

// Searches kFont2Glyphs for `cp`; returns descriptor pointer or nullptr.
static const Font2GlyphDesc *find2(std::uint32_t cp)
{
  for (int i = 0; i < kFont2GlyphCount; ++i)
  {
    if (kFont2Glyphs[i].cp == cp) { return &kFont2Glyphs[i]; }
  }
  return nullptr;
}

// Searches kFont3Glyphs for `cp`; returns descriptor pointer or nullptr.
static const Font3GlyphDesc *find3(std::uint32_t cp)
{
  for (int i = 0; i < kFont3GlyphCount; ++i)
  {
    if (kFont3Glyphs[i].cp == cp) { return &kFont3Glyphs[i]; }
  }
  return nullptr;
}

// Finds a glyph for `cp` in the font table identified by `font_size` (1, 2, or 3).
// Falls back to '?' (0x3F) when `cp` is not in the table.
// Fills `out` and returns true on success; returns false only for invalid font_size.
bool find_glyph(int font_size, std::uint32_t cp, GlyphInfo &out)
{
  switch (font_size)
  {
    case 1:
    {
      const Font1GlyphDesc *d = find1(cp);
      if (d == nullptr) { d = find1(0x3Fu); }
      if (d == nullptr) { return false; }
      out.data    = kFont1Data + d->offset;
      out.width   = d->width;
      out.height  = d->height;
      out.bpr     = d->bpr;
      out.advance = d->advance;
      out.x_off   = d->x_off;
      out.y_off   = d->y_off;
      return true;
    }
    case 2:
    {
      const Font2GlyphDesc *d = find2(cp);
      if (d == nullptr) { d = find2(0x3Fu); }
      if (d == nullptr) { return false; }
      out.data    = kFont2Data + d->offset;
      out.width   = d->width;
      out.height  = d->height;
      out.bpr     = d->bpr;
      out.advance = d->advance;
      out.x_off   = d->x_off;
      out.y_off   = d->y_off;
      return true;
    }
    case 3:
    {
      const Font3GlyphDesc *d = find3(cp);
      if (d == nullptr) { d = find3(0x3Fu); }
      if (d == nullptr) { return false; }
      out.data    = kFont3Data + d->offset;
      out.width   = d->width;
      out.height  = d->height;
      out.bpr     = d->bpr;
      out.advance = d->advance;
      out.x_off   = d->x_off;
      out.y_off   = d->y_off;
      return true;
    }
    default:
      return false;
  }
}

} // namespace smartpanel_oled

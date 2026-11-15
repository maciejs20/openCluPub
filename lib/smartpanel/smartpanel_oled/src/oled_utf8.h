#pragma once

// UTF-8 decoding shared by the SmartPanel OLED renderer and its canvases (one copy for oled_renderer.cpp and
// oled_canvas.cpp).  Pure inline function, no state; callable from any thread.

#include <cstdint>

namespace smartpanel_oled
{

// Decodes one UTF-8 codepoint from `*pp`, advances `*pp` past the decoded bytes.
// Returns the codepoint, or 0 and advances by 1 on an invalid/unsupported byte.
// Handles 1-, 2- and 3-byte sequences only (sufficient for the font glyphs in use).
inline std::uint32_t utf8_next(const char **pp)
{
  const char *p = *pp;
  std::uint8_t b0 = static_cast<std::uint8_t>(*p);
  std::uint32_t cp = 0;
  if ((b0 & 0x80u) == 0)
  {
    cp   = b0;
    *pp += 1;
  }
  else if ((b0 & 0xe0u) == 0xc0u && (p[1] & 0xc0u) == 0x80u)
  {
    cp   = (static_cast<std::uint32_t>(b0 & 0x1fu) << 6) | static_cast<std::uint32_t>(p[1] & 0x3fu);
    *pp += 2;
  }
  else if ((b0 & 0xf0u) == 0xe0u && (p[1] & 0xc0u) == 0x80u && (p[2] & 0xc0u) == 0x80u)
  {
    cp   = (static_cast<std::uint32_t>(b0 & 0x0fu) << 12)
         | (static_cast<std::uint32_t>(p[1] & 0x3fu) << 6)
         |  static_cast<std::uint32_t>(p[2] & 0x3fu);
    *pp += 3;
  }
  else
  {
    // Invalid / unsupported byte: skip one byte, signal with cp = 0.
    *pp += 1;
    cp   = 0;
  }
  return cp;
}

} // namespace smartpanel_oled

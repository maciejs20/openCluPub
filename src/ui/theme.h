#pragma once

// Shared colours, fonts and layout numbers of the service UI - the one place of look decisions.
// Fonts with Polish glyphs: src/ui/fonts (scripts/gen/ui_fonts.py).  LVGL types only; used by the ui task.

#include <lvgl.h>

namespace ui::theme
{

// Font of small labels (14 px, Polish glyphs).
inline const lv_font_t *font_small()
{
  return &font_pl_14;
}
// Font of normal text (20 px).
inline const lv_font_t *font_normal()
{
  return &font_pl_20;
}
// Font of titles (28 px).
inline const lv_font_t *font_title()
{
  return &font_pl_28;
}
// Font of the clock (72 px).
inline const lv_font_t *font_clock()
{
  return &font_clock_72;
}

// Screen background colour.
inline lv_color_t bg()
{
  return lv_color_hex(0x101418);
}
// Card surface colour.
inline lv_color_t surface()
{
  return lv_color_hex(0x1C2229);
}
// Colour of secondary text.
inline lv_color_t text_muted()
{
  return lv_color_hex(0x9AA4B2);
}
// Accent colour (active elements).
inline lv_color_t accent()
{
  return lv_color_hex(0x4C9EF0);
}
// Colour of a good state.
inline lv_color_t ok()
{
  return lv_color_hex(0x3FB950);
}
// Colour of a warning.
inline lv_color_t warn()
{
  return lv_color_hex(0xD29922);
}
// Colour of an error.
inline lv_color_t error()
{
  return lv_color_hex(0xF85149);
}

// Dim layer behind an overlay (full-screen, mostly opaque).
inline lv_color_t overlay_dim()
{
  return lv_color_black();
}
// Text on a dark surface.
inline lv_color_t text_on_dark()
{
  return lv_color_white();
}
// Text on a light surface (the light plates of the colour test).
inline lv_color_t text_on_light()
{
  return lv_color_black();
}

// General spacing: padding, corner radius, the bar heights.
constexpr int32_t kPad = 12;
constexpr int32_t kRadius = 10;
constexpr int32_t kTopBarHeight = 44;
constexpr int32_t kTabBarHeight = 52;

// OTA overlay: card size, gap between its rows, progress bar size.
constexpr int32_t kOtaCardWidth = 520;
constexpr int32_t kOtaCardHeight = 220;
constexpr int32_t kOtaRowGap = 18;
constexpr int32_t kOtaBarWidth = 440;
constexpr int32_t kOtaBarHeight = 24;

// Test overlays: inset of the caption, hint and close button from the screen edge, touch marker size, button size.
constexpr int32_t kTestEdgeInset = 16;
constexpr int32_t kTestMarkerSize = 44;
constexpr int32_t kTestButtonWidth = 160;
constexpr int32_t kTestButtonHeight = 56;
// Colour test plates (RGB888): the primaries, white and black.
constexpr uint32_t kTestRed = 0xFF0000;
constexpr uint32_t kTestGreen = 0x00FF00;
constexpr uint32_t kTestBlue = 0x0000FF;
constexpr uint32_t kTestWhite = 0xFFFFFF;
constexpr uint32_t kTestBlack = 0x000000;

// Main screen: gap between card rows, between the status icons, between the signal bars; width of a side column.
constexpr int32_t kCardRowGap = 6;
constexpr int32_t kStatusIconGap = 8;
constexpr int32_t kSignalBarGap = 2;
constexpr int32_t kSideColumnWidth = 260;

// SmartPanel screen: OLED frame colour while a beep is shown (RGB888, white).
constexpr uint32_t kSmartPanelBeepFrame = 0xFFFFFF;

} // namespace ui::theme

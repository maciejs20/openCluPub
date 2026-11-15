#pragma once

// SmartPanel OLED renderer: converts a SmartPanelSnapshot + IconTable into
// a framebuffer or hi-res canvas.
//
// Entry points:
//   render(snap, icons, fb)      – renders into a 128×64 1-bit Framebuffer128x64.
//   render(snap, icons, canvas)  – renders into any Canvas (MonoCanvas or HiResCanvas).
//
// snap  – the current SmartPanelSnap (page, display_mode, draw_list, etc.)
// icons – look-up table for icon bitmaps (IconTable interface)
// fb    – output 128×64 framebuffer (1024 bytes, 1 bit per pixel)
//
// Framebuffer layout: row-major, 16 bytes per row × 64 rows = 1024 bytes.
//   Byte 0 = top-left 8 pixels (bit 7 = pixel x=0, bit 0 = pixel x=7).
//   White pixel (lit) = 1; black pixel (background) = 0.
//
// Two display modes:
//   display_mode == 0 (Buttons): draws the 4 button areas from the current
//     PANEL_PAGE snapshot.  Each button area is 64×32 pixels (2×2 grid):
//       Object_1 = top-left    (x: 0..63,  y: 0..31)
//       Object_2 = top-right   (x: 64..127, y: 0..31)
//       Object_3 = bottom-left (x: 0..63,  y: 32..63)
//       Object_4 = bottom-right(x: 64..127, y: 32..63)
//     Source: manual sect. 5.10 (merging / layout description), bitmap photo.
//   display_mode == 1 (FreeDraw): executes the draw_list commands.
//
// Page-change hint (panel.hint_kind in the snapshot):
//   The renderer draws the page name/icon (mode 1) or the gesture icon, else the gesture word ("UP" ...) in
//   font 1 at y 25 (mode 2), instead of the normal content (SmartPanel module 7.0.6).  The PANEL object manages
//   the hint timer; the renderer just reads the snapshot fields.
//
// No CLU (snap.no_clu_sign, module 7.0.6): a buttons page shows the small blinking crossed "CLU" over its content,
// the thermostat page its own sign at the top left, a FreeDraw page the timeout screen with "! NO CLU ! " once its
// OnDraw window ended with the link lost (freedraw_no_clu_screen); a page hint is drawn as with the CLU.
// Text centred by the module uses its u8g2_GetStrWidth with this renderer's font metrics (module_str_width).
//
// Colour convention (module firmware 7.0.6, Z-192): color 0 = black, 1 = white, 2 = XOR (invert), above 2 = white.
//   The CLU only copies the uint8 into the TF-Bus frame (smartpanel.c TFBus_SendReqItem_panel_cmd_gui_draw_line).
//
// No LVGL, no OS, no hardware dependencies.  Callable from any context.

#include <cstdint>
#include <cstddef>

#include "icon_table.h"
#include "smartpanel_snap.h"

namespace smartpanel_oled
{

// View kinds that the SmartPanel OLED renderer displays.
enum class DisplayView : std::uint8_t
{
  PageHint    = 1, // Page-change / gesture hint overlay active
  Buttons     = 2, // 4-button layout (PageType 1 or PageType 0 display_mode 0)
  Thermostats = 3, // Thermostat controller layout (PageType 2)
  FreeDraw    = 4, // FreeDraw commands or TIMEOUT message (PageType 3 or PageType 0 display_mode 1)
};

// Pure view selection function.
// Evaluates active view from snapshot state with strict priority:
//   hint_kind → PageType (3=FreeDraw, 1=Buttons, 2=Thermostats, 0=display_mode).  no_clu_sign does not change
//   the view; render() draws each view's own no-CLU mark.
// Hypothesis Z-147: PageType 0 (Inactive) uses display_mode for backward compatibility (manual l. 80).
DisplayView select_display_view(const smartpanel::SmartPanelSnap &snap);

// ---------------------------------------------------------------------------
// Framebuffer128x64

// 128×64 1-bit framebuffer: 16 bytes per row, 64 rows.
// Row `y` starts at byte `y * kFbBytesPerRow`.
// Bit 7 of each byte = leftmost pixel of the group of 8.
struct Framebuffer128x64
{
  static constexpr int kWidth       = 128;
  static constexpr int kHeight      = 64;
  static constexpr int kBytesPerRow = 16;   // ceil(128 / 8)
  static constexpr int kTotalBytes  = 1024; // 16 * 64

  std::uint8_t pixels[kTotalBytes] = {};

  // Sets a single pixel.  x in [0, 127], y in [0, 63].
  // Clipped silently when out of range (caller is responsible but
  // the renderer always clips before calling).
  void set_pixel(int x, int y, bool white)
  {
    if (x < 0 || x >= kWidth || y < 0 || y >= kHeight)
    {
      return;
    }
    const int byte_idx = y * kBytesPerRow + x / 8;
    const int bit      = 7 - (x % 8);
    if (white)
    {
      pixels[byte_idx] |= static_cast<std::uint8_t>(1u << bit);
    }
    else
    {
      pixels[byte_idx] &= static_cast<std::uint8_t>(~(1u << bit));
    }
  }

  // Reads a single pixel; returns true when white.
  bool get_pixel(int x, int y) const
  {
    if (x < 0 || x >= kWidth || y < 0 || y >= kHeight)
    {
      return false;
    }
    const int byte_idx = y * kBytesPerRow + x / 8;
    const int bit      = 7 - (x % 8);
    return (pixels[byte_idx] >> bit) & 1u;
  }

  // Clears the framebuffer (all black).
  void clear() { for (auto &b : pixels) { b = 0; } }
};

// Forward declaration: Canvas is defined in oled_canvas.h.
class Canvas;

// ---------------------------------------------------------------------------
// Public render API

// Renders one frame into `fb` (1-bit MonoCanvas path, backward-compatible).
// - snap: the current SmartPanel snapshot.
// - icons: icon bitmap look-up table.
// - fb: the output framebuffer; cleared before drawing.
void render(const smartpanel::SmartPanelSnap &snap,
            const IconTable              &icons,
            Framebuffer128x64            &fb);

// Renders one frame into `canvas` (any backend: MonoCanvas or HiResCanvas).
// All view functions (buttons, thermostat, hint, no-CLU sign, FreeDraw) use Canvas.
void render(const smartpanel::SmartPanelSnap &snap,
            const IconTable              &icons,
            Canvas                       &canvas);

// ---------------------------------------------------------------------------
// Public helpers (called by tests and the render entry points)

// Parses an Object_X_Id string (decimal number) into a button_nr.
// Returns 0..255 on success, -1 when empty, non-numeric, or overflow.
// Used by the renderer and by native tests (Z-118).
int parse_button_nr(const char *id_str);

// Measures the pixel width of a UTF-8 string in the given font_size (1, 2, or 3).
// Returns 0 for a null or empty string, or when the font_size is out of range.
// Exposed for native font-width tests (A4, Z-142).
int text_width(const char *text, int font_size);

// Width of `text` as the module's u8g2_GetStrWidth computes it, with this renderer's font metrics: advances of all
// glyphs but the last one counted up to its ink (x offset + last lit column + 1) when it has ink.  0 for null,
// empty or an unknown font_size.  Measured per UTF-8 code point.
int module_str_width(const char *text, int font_size);

// Reference descent of font_size as u8g2 takes it (descent of 'g', <= 0); 0 for an unknown size.  The reference
// ascent is font_height(font_size).
int font_ref_descent(int font_size);

// x of a text the module centres horizontally (disp_draw_text x 0x80): 64 - module_str_width / 2.
int module_centre_x(const char *text, int font_size);

// y of a text the module centres vertically (disp_draw_text y 0x80): 32 - (ascent + descent) / 2.
int module_centre_y(int font_size);

// Gesture feedback word without a gesture icon (module 7.0.6 ui_draw_gesture) for direction `dir` (0 Up, 1 Down,
// 2 Left, 3 Right) and its x in `x`: "UP" 60, "DOWN" 50, "LEFT" 50, "RIGHT" 45 (drawn at y 25, font 1).
// Returns "" (x 0) for any other value.
const char *gesture_hint_text(int dir, int &x);

// Thermostat page (7.0.6 layout): mode text for Mode value `mode` ("Man", "Auto", "Dsyn", ...; "" when the
// value has none).
const char *thermostat_mode_text(std::uint8_t mode);

// Thermostat page: true when the shown thermostat's custom icon is wider than 64 px (big-icon view).
bool thermostat_big_icon(const smartpanel::SmartPanelSnap &snap, const IconTable &icons);

// Thermostat page: width in px of the shown thermostat's custom icon as the page draws it (`g_therm_icon_w` of the
// module), 0 for the default icon (no name, a name starting with a space, or a name not in the table).
int thermostat_custom_icon_width(const smartpanel::SmartPanelSnap &snap, const IconTable &icons);

// Thermostat page: x of the big current temperature, max(custom icon width, 44) (0 = default icon).
int thermostat_temp_x(int custom_icon_w);

// Thermostat page: position and font of the ".d °C" part after an integer part of `int_chars` characters
// drawn at x `xt` (x = xt + 12 n + 13, y 14 font 2; from x 94 on y 18 font 1).
void thermostat_decimals_pos(int xt, int int_chars, int &x, int &y, int &font);

// Finds the PanelButtonSnap whose button_nr matches `nr` in `snap.buttons[]`.
// Returns nullptr when not found or nr < 0.
const smartpanel::PanelButtonSnap *find_button_by_nr(const smartpanel::SmartPanelSnap &snap,
                                                   int nr);

} // namespace smartpanel_oled

// SmartPanel OLED renderer: converts SmartPanelSnap + IconTable → Canvas.
//
// Two display modes driven by snap.panel.display_mode:
//   0 – Buttons/Thermostats: 2×2 grid (Buttons page) or thermostat view (Thermostats page).
//   1 – FreeDraw: executes the draw_list commands in order.
// Within display_mode 0, page_type == 2 selects the Thermostats renderer (render_thermostat);
// all other page_type values use the Buttons renderer (render_buttons).
//
// Page-change hint (snap.panel.hint_kind != None): the renderer shows the hint
// content instead of the normal page content (icon centred; page name centred in font 2; gesture word in font 1
// at the module's x, y 25).
//
// No CLU (snap.no_clu_sign): buttons page + small blinking crossed "CLU" at (53,25), thermostat page its own sign,
// FreeDraw page the module's timeout screen with "! NO CLU ! " once its OnDraw window ended with the link lost, a
// page hint as with the CLU (SmartPanel module 7.0.6 ui_task).
//
// Colour rule (module firmware 7.0.6, Z-192): color 0 = black, 1 = white, 2 = XOR (invert), above 2 = white
// (OledCanvas::set_pixel, kColourXor).
//
// Button layout (Buttons mode, 4 buttons per page, 2×2 grid at 128×64):
//   Object_1 = top-left    x: 0..63,   y: 0..31
//   Object_2 = top-right   x: 64..127, y: 0..31
//   Object_3 = bottom-left x: 0..63,   y: 32..63
//   Object_4 = bottom-right x: 64..127, y: 32..63
// Source: manual ch. XII.5.10 (merging description: Object_1+2 = top, Object_3+4 = bottom,
// Object_1+3 = left, Object_2+4 = right).
//
// Button area binding: each PANEL_PAGE Object_X_Id string is parsed as a decimal number
// and matched against PanelButtonSnap.button_nr (1-based, Z-118).
// An empty or unknown id → empty area (no text/icon drawn).
//
// Icon display in a button area: icon drawn clipped to the area, centred.
// ~name means the icon bits are inverted before drawing.
// Label text: drawn with font_size 1 (10 px) when no icon, centred in the area as the module's
// disp_draw_label_slot (u8g2 string width, font reference ascent/descent).
// Bistable ON: shows IconB instead of IconA.
//
// All functions run without hardware or OS; callable from any task.

#include "oled_renderer.h"
#include "copy_bounded.h"
#include "oled_utf8.h"
#include "oled_canvas.h"

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cstdio>

#include "oled_fonts.h"
#include "therm_icons.h"
#include "therm_page.h"

namespace smartpanel_oled
{

namespace
{

// Width and height of one button area on the OLED.
// Source: 128/2 = 64 px wide, 64/2 = 32 px tall (2×2 grid).
constexpr int kButtonAreaW = 64;
constexpr int kButtonAreaH = 32;

// u8g2 "font position top" of the module (u8g2_font_calc_vref_top 0xA906 = ascent of 'A' + 1): the baseline is
// y + cap height + 1, so the capital letters start one pixel below the y of the draw call.  The module sets it
// before every text it draws (disp_draw_text, disp_draw_label_slot after it, fdraw text commands, the FreeDraw
// timeout screen), so every text of this renderer goes through module_text().
constexpr int kTextTopGap = 1;

// Draws `str` in `font` as the module's u8g2 text call at (x, y) with font position top does (capitals start at
// y + 1); `clip_x` as Canvas::text.  Returns the pen x after the last glyph.
int module_text(Canvas &canvas, int x, int y, const char *str, int font, bool clip_x)
{
  return canvas.text(x, y + kTextTopGap, str, font, clip_x);
}

// No CLU on a buttons page (ui_task 7.0.6 after the page): "CLU" font 1 at (53,25) crossed by (50,25)-(78,36) and
// (50,36)-(78,25), in the "on" phase of its 1000 ms blink.
constexpr int kNoCluTextX  = 53;
constexpr int kNoCluTextY  = 25;
constexpr int kNoCluLeftX  = 50;
constexpr int kNoCluRightX = 78;
constexpr int kNoCluTopY   = 25;
constexpr int kNoCluBotY   = 36;
constexpr int kNoCluFont   = 1;

// Gesture feedback text without an icon (ui_draw_gesture 7.0.6): font 1 (the font the redraw set), y 25.
constexpr int kGestureTextY    = 25;
constexpr int kGestureTextFont = 1;

// FreeDraw timeout screen (ui_task 7.0.6, page state 5), font 1: "page:" (5,5) and the page name (37,5) on a
// page with a type, "free draw" (34,25), "! TIMEOUT !" (32,45) or "! NO CLU ! " (34,45) with the link lost.
constexpr int kTimeoutFont      = 1;
constexpr int kTimeoutPageX     = 5;
constexpr int kTimeoutNameX     = 37;
constexpr int kTimeoutTopY      = 5;
constexpr int kTimeoutFreeX     = 34;
constexpr int kTimeoutFreeY     = 25;
constexpr int kTimeoutMsgY      = 45;
constexpr int kTimeoutMsgX      = 32; // "! TIMEOUT !"
constexpr int kTimeoutNoCluMsgX = 34; // "! NO CLU ! "

// Width of the ink of glyph `g` from its pen x: x offset + last lit column + 1; 0 for a glyph without ink.
int glyph_ink_right(const GlyphInfo &g)
{
  int right = 0;
  for (int row = 0; row < static_cast<int>(g.height); ++row)
  {
    for (int col = static_cast<int>(g.width) - 1; col >= right; --col)
    {
      const int byte_idx = row * g.bpr + col / 8;
      if (((g.data[byte_idx] >> (7 - col % 8)) & 1u) != 0u)
      {
        right = col + 1;
        break;
      }
    }
  }
  return right == 0 ? 0 : static_cast<int>(g.x_off) + right;
}

// Label position in a slot as disp_draw_label_slot: x = slot x + max(w - string width, 0) / 2,
// y = slot y + max(h - ascent + descent, 0) / 2 (font reference ascent and descent, descent negative).
void label_slot_pos(const char *label, int font, int sx, int sy, int sw, int sh, int &x, int &y)
{
  const int free_w = sw - module_str_width(label, font);
  const int free_h = sh - font_height(font) + font_ref_descent(font);
  x = sx + (free_w > 0 ? free_w : 0) / 2;
  y = sy + (free_h > 0 ? free_h : 0) / 2;
}

// Button origin (top-left corner) for each of the four Object_X positions.
// Index 0 = Object_1 (top-left), 1 = Object_2 (top-right),
//       2 = Object_3 (bottom-left), 3 = Object_4 (bottom-right).
struct ButtonOrigin { int x; int y; };
constexpr ButtonOrigin kButtonOrigins[4] = {
  { 0,  0  }, // Object_1: top-left
  { 64, 0  }, // Object_2: top-right
  { 0,  32 }, // Object_3: bottom-left
  { 64, 32 }, // Object_4: bottom-right
};

// ---------------------------------------------------------------------------
// Buttons layout helpers

// Draws one button area via the Canvas API.
// `ox`, `oy` – top-left corner of the 64×32 area in logical coordinates.
// `button`   – the PANEL_BUTTON snapshot for this area.
// `bistable_on` – true when the button is in bistable mode and Value == 1.
void draw_button_area(Canvas &canvas, const IconTable &icons,
                      int ox, int oy,
                      const smartpanel::PanelButtonSnap &button,
                      bool bistable_on)
{
  // Choose which icon name to use: IconB when bistable ON, else IconA.
  const char *icon_name_raw = bistable_on ? button.icon_b : button.icon_a;

  bool     invert    = false;
  char     icon_name[smartpanel::kPanelIconLen] = {};

  if (icon_name_raw != nullptr && icon_name_raw[0] != '\0')
  {
    // Check for '~' prefix (inverted icon).
    if (icon_name_raw[0] == '~')
    {
      invert = true;
      core_text::copy_bounded(icon_name, icon_name_raw + 1, sizeof(icon_name) - 1u);
    }
    else
    {
      core_text::copy_bounded(icon_name, icon_name_raw, sizeof(icon_name) - 1u);
    }
  }

  // Try to draw the icon.
  bool icon_drawn = false;
  if (icon_name[0] != '\0')
  {
    IconBitmap bm;
    if (icons.find(icon_name, bm))
    {
      // Centre the icon in the 64×32 area.
      const int ix = ox + (kButtonAreaW - static_cast<int>(bm.width))  / 2;
      const int iy = oy + (kButtonAreaH - static_cast<int>(bm.height)) / 2;
      canvas.icon(ix, iy, bm, invert);
      icon_drawn = true;
    }
  }

  // Fallback: draw the label text centred in the area when no icon.
  if (!icon_drawn)
  {
    const char *label = button.label;
    if (label != nullptr && label[0] != '\0')
    {
      // Font 1, centred in the slot as disp_draw_label_slot (module 7.0.6).
      constexpr int kLabelFont = 1;
      int tx = 0;
      int ty = 0;
      label_slot_pos(label, kLabelFont, ox, oy, kButtonAreaW, kButtonAreaH, tx, ty);
      module_text(canvas, tx, ty, label, kLabelFont, false /* no clip */);
    }
  }
}

// ---------------------------------------------------------------------------
// FreeDraw command execution

// Executes all commands in `draw_list` via the Canvas API.
void exec_draw_list(Canvas &canvas, const IconTable &icons,
                    const smartpanel::DrawCmdList &list)
{
  using smartpanel::DrawCmdKind;

  // The module keeps the font of u8g2 between the commands (hypothesis: font 2 before the first text, Z-224).
  int font = smartpanel::kFontWithoutArgument;
  for (int i = 0; i < list.count; ++i)
  {
    const auto &cmd = list.cmds[i];

    switch (cmd.kind)
    {
      case DrawCmdKind::DrawPoint:
        canvas.point(cmd.x, cmd.y, cmd.p2);
        break;

      case DrawCmdKind::DrawLine:
        canvas.line(cmd.x, cmd.y, cmd.xe, cmd.ye, cmd.p2);
        break;

      case DrawCmdKind::DrawBox:
        // xe and ye store width (w) and height (h) respectively (DrawCommand comment).
        // Convert to end coordinates: x1 = x + w - 1, y1 = y + h - 1; u8g2_DrawBox draws nothing for w or h 0.
        if (cmd.xe == 0 || cmd.ye == 0)
        {
          break;
        }
        canvas.box(cmd.x, cmd.y,
                   cmd.x + static_cast<int>(cmd.xe) - 1,
                   cmd.y + static_cast<int>(cmd.ye) - 1,
                   cmd.p2);
        break;

      case DrawCmdKind::PrintText:
        // p2 = font of the command, p3 = sent with a font; the module font rule picks the font.
        font = smartpanel::next_draw_font(font, cmd.p3 != 0, cmd.p2);
        module_text(canvas, cmd.x, cmd.y, cmd.text, font, true);
        break;

      case DrawCmdKind::DrawIcon:
      {
        // cmd.text holds the icon name (with possible '~' prefix).
        bool        invert    = false;
        const char *name      = cmd.text;
        char        name_buf[smartpanel::kDrawTextMax + 2u] = {};
        if (name != nullptr && name[0] == '~')
        {
          invert = true;
          core_text::copy_bounded(name_buf, name + 1, sizeof(name_buf) - 1u);
          name = name_buf;
        }
        IconBitmap bm;
        if (name != nullptr && icons.find(name, bm))
        {
          canvas.icon(cmd.x, cmd.y, bm, invert);
        }
        break;
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Page-change hint rendering

// Draws the page hint centred on the canvas.
void draw_page_hint(Canvas &canvas, const IconTable &icons,
                    const smartpanel::PanelSnap &panel)
{
  if (panel.hint_kind == smartpanel::PageHintKind::None)
  {
    return;
  }

  if (panel.hint_kind == smartpanel::PageHintKind::GestureIcon)
  {
    // Show the gesture icon for hint_gesture_dir.
    const int dir = panel.hint_gesture_dir;
    if (dir >= 0 && dir < 4 && panel.gesture_icon[dir][0] != '\0')
    {
      IconBitmap bm;
      if (icons.find(panel.gesture_icon[dir], bm))
      {
        const int ix = (Framebuffer128x64::kWidth  - static_cast<int>(bm.width))  / 2;
        const int iy = (Framebuffer128x64::kHeight - static_cast<int>(bm.height)) / 2;
        canvas.icon(ix, iy, bm, false);
        return;
      }
    }
    // No gesture icon configured or not found: the direction word in font 1 at (x, 25) (ui_draw_gesture).
    int tx = 0;
    const char *word = gesture_hint_text(dir, tx);
    if (word[0] != '\0')
    {
      module_text(canvas, tx, kGestureTextY, word, kGestureTextFont, false);
    }
    return;
  }

  // IconOrName: the bmp named like the page centred, else the name as text centred in font 2 (ui_task 7.0.6,
  // disp_draw_text(0x80, 0x80, name, 2)).
  if (panel.hint_text[0] != '\0')
  {
    IconBitmap bm;
    if (icons.find(panel.hint_text, bm))
    {
      const int ix = (Framebuffer128x64::kWidth  - static_cast<int>(bm.width))  / 2;
      const int iy = (Framebuffer128x64::kHeight - static_cast<int>(bm.height)) / 2;
      canvas.icon(ix, iy, bm, false);
    }
    else
    {
      constexpr int kHintFont = 2;
      module_text(canvas, module_centre_x(panel.hint_text, kHintFont), module_centre_y(kHintFont), panel.hint_text,
                  kHintFont, false);
    }
  }
}

// ---------------------------------------------------------------------------
// Buttons mode rendering

// Renders the Buttons display mode via the Canvas API.
// Object_X_Id is parsed as a decimal button_nr (1-based, Z-118).
void render_buttons(Canvas &canvas, const IconTable &icons,
                    const smartpanel::SmartPanelSnap &snap)
{
  const int page_idx = snap.panel.page_nr - 1;
  if (page_idx < 0 || page_idx >= static_cast<int>(smartpanel::kSmartPanelMaxPages))
  {
    return;
  }
  const smartpanel::PanelPageSnap &page = snap.pages[page_idx];

  // Each of the four Object_X positions maps to a screen area.
  for (int obj = 0; obj < 4; ++obj)
  {
    const ButtonOrigin &orig = kButtonOrigins[obj];

    // Resolve Object_X_Id → button_nr → PanelButtonSnap.
    const int nr = parse_button_nr(page.object_id[obj]);
    const smartpanel::PanelButtonSnap *btn = find_button_by_nr(snap, nr);

    smartpanel::PanelButtonSnap empty_btn{};
    if (btn == nullptr)
    {
      draw_button_area(canvas, icons, orig.x, orig.y, empty_btn, false);
      continue;
    }

    const bool bistable_on = (btn->mode == 1) && (btn->value != 0);
    draw_button_area(canvas, icons, orig.x, orig.y, *btn, bistable_on);
  }
}

// ---------------------------------------------------------------------------
// Thermostats page rendering (page_type == 2), SmartPanel module firmware 7.0.6 layout (A-38,
// build/spec-smartpanel-thermostat-page.md 1.2-1.4).  Text y = y of the module draw call; the capitals start
// one pixel lower (module_text).

constexpr int kThermFontSmall   = 1;   // name, mode text, set point, "Off", "mode"
constexpr int kThermFontMid     = 2;   // decimals of the current temperature, ". . ." while data is missing
constexpr int kThermFontBig     = 3;   // integer part of the current temperature
constexpr int kThermBigIconW    = 64;  // a wider custom icon = big-icon view
constexpr int kThermIncompleteDx = 10; // ". . ." at (Xt + 10, 12)
constexpr int kThermIncompleteY = 12;
constexpr int kThermDecY        = 14;  // ".d °C" in font 2
constexpr int kThermDecSmallY   = 18;  // ".d °C" in font 1 when it would start at x >= 94
constexpr int kThermNameY       = 36;
constexpr int kThermBottomY     = 52;  // mode text, heat/cool icon, set point
constexpr int kThermModeTextX   = 20;
constexpr int kThermOutIconX    = 50;
constexpr int kThermSetX        = 68;
constexpr int kThermSetZeroX    = 74;  // ". . ." for a set point of 0.0
constexpr int kThermOffY        = 53;
constexpr int kThermDotY        = 4;   // 2 x 2 dots at y 4..5
constexpr int kThermDot1X       = 115; // dot 1 at x 115..116, then 4 px to the left per dot
constexpr int kThermDotPitch    = 4;
constexpr int kThermNoCluX      = 3;   // no CLU: "CLU" font 1 at (3,0), crossed (0,0)-(28,11) and (0,11)-(28,0)
constexpr int kThermNoCluCrossX = 28;
constexpr int kThermNoCluCrossY = 11;
constexpr const char *kThermIncomplete = ". . .";
using smartpanel::kThermOutCodeCool;
using smartpanel::kThermOutCodeHeat;
using smartpanel::kThermModeUnknown;
using smartpanel::kThermValueHidden;
using smartpanel::kThermValueUnknown;
using smartpanel::therm_value_known;
// Unit after a value: space, degree sign, C.
constexpr const char *kThermUnit = " \xc2\xb0" "C";

// One line of the vector marks (arrow, "-", "+").
struct ThermLine
{
  std::int8_t x0, y0, x1, y1;
};
// Next arrow: shaft and head drawn with lines in the box x 119..127, y 0..10.
constexpr ThermLine kThermArrow[] = {
  {119, 4, 125, 4}, {119, 5, 125, 5}, {122, 0, 127, 5}, {122, 10, 127, 5}, {121, 0, 126, 5}, {121, 10, 126, 5},
};
// "-" bar 12 x 2 at the bottom left.
constexpr ThermLine kThermMinus[] = {{0, 57, 11, 57}, {0, 58, 11, 58}};
// "+" cross 12 x 12 with 2 px strokes at the bottom right.
constexpr ThermLine kThermPlus[] = {{116, 57, 127, 57}, {116, 58, 127, 58}, {121, 52, 121, 63}, {122, 52, 122, 63}};

// Draws a set of lines in white.
template <std::size_t N>
// (template parameter N = number of lines)
void draw_lines(Canvas &canvas, const ThermLine (&lines)[N])
{
  for (const ThermLine &l : lines)
  {
    canvas.line(l.x0, l.y0, l.x1, l.y1, 1);
  }
}

// Text x for centring as the module does it: 64 - u8g2 string width / 2.
int therm_centre_x(const char *text, int font)
{
  return module_centre_x(text, font);
}

// Custom icon of the shown object: set when not empty and not starting with a space, and present in the
// icon table (a name not found falls back to the default icon).
bool therm_custom_icon(const IconTable &icons, const smartpanel::ThermostatSnap &t, IconBitmap &bm)
{
  if (t.custom_icon[0] == '\0' || t.custom_icon[0] == ' ')
  {
    return false;
  }
  return icons.find(t.custom_icon, bm);
}

// Position dots left of the arrow: as many as the Object slot number, only with two or more named objects.
void draw_therm_dots(Canvas &canvas, const smartpanel::ThermostatSnap &t)
{
  if (!t.show_dots)
  {
    return;
  }
  for (int i = 0; i < static_cast<int>(t.slot_nr); ++i)
  {
    const int x = kThermDot1X - i * kThermDotPitch;
    canvas.box(x, kThermDotY, x + 1, kThermDotY + 1, 1);
  }
}

// Value in tenths as the module prints it (disp_draw_fixed, unsigned): "<v/10>" and ".<v%10> °C".
void format_tenths(std::int16_t v, char *int_buf, std::size_t int_len, char *dec_buf, std::size_t dec_len)
{
  const auto u = static_cast<unsigned long>(static_cast<std::uint32_t>(static_cast<std::int32_t>(v)));
  std::snprintf(int_buf, int_len, "%lu", u / 10u);
  std::snprintf(dec_buf, dec_len, ".%lu%s", u % 10u, kThermUnit);
}

// Current temperature: integer part in font 3 at (Xt, 0), ".d °C" right of it (font 2, or font 1 when far right).
void draw_therm_current(Canvas &canvas, std::int16_t curr, int xt)
{
  char int_buf[12] = {};
  char dec_buf[16] = {};
  format_tenths(curr, int_buf, sizeof(int_buf), dec_buf, sizeof(dec_buf));
  module_text(canvas, xt, 0, int_buf, kThermFontBig, false);
  int x = 0;
  int y = 0;
  int font = 0;
  thermostat_decimals_pos(xt, static_cast<int>(std::strlen(int_buf)), x, y, font);
  module_text(canvas, x, y, dec_buf, font, false);
}

// Mode row with complete data and Mode known: "Off" centred at y 53, or the mode text and the heat/cool icon.
void draw_therm_mode_row(Canvas &canvas, const smartpanel::ThermostatSnap &t)
{
  if (!t.state_on)
  {
    module_text(canvas, therm_centre_x("Off", kThermFontSmall), kThermOffY, "Off", kThermFontSmall, false);
    return;
  }
  module_text(canvas, kThermModeTextX, kThermBottomY, thermostat_mode_text(t.mode), kThermFontSmall, false);
  if (t.ac_icon == kThermOutCodeHeat)
  {
    canvas.icon(kThermOutIconX, kThermBottomY, therm_heat_icon(), false);
  }
  if (t.ac_icon == kThermOutCodeCool)
  {
    canvas.icon(kThermOutIconX, kThermBottomY, therm_cool_icon(), false);
  }
}

// Set point with State on: ". . ." for 0, else "dd.d °C" (one string, font 1).
void draw_therm_setpoint(Canvas &canvas, const smartpanel::ThermostatSnap &t)
{
  if (!therm_value_known(t.setpoint) || !t.state_on)
  {
    return;
  }
  if (t.setpoint == 0)
  {
    module_text(canvas, kThermSetZeroX, kThermBottomY, kThermIncomplete, kThermFontSmall, false);
    return;
  }
  char int_buf[12] = {};
  char dec_buf[16] = {};
  format_tenths(t.setpoint, int_buf, sizeof(int_buf), dec_buf, sizeof(dec_buf));
  char buf[32] = {};
  std::snprintf(buf, sizeof(buf), "%s%s", int_buf, dec_buf);
  module_text(canvas, kThermSetX, kThermBottomY, buf, kThermFontSmall, false);
}

// Values with a CLU (therm_thread draw part): default icon when no custom one, mode row, temperature or
// ". . .", set point.
void draw_therm_values(Canvas &canvas, const smartpanel::ThermostatSnap &t, bool custom, int icon_w)
{
  if (!custom)
  {
    canvas.icon(0, 0, therm_mode_icon(), false);
  }
  const bool mode_known = t.mode < kThermModeUnknown;
  if (t.complete && mode_known)
  {
    draw_therm_mode_row(canvas, t);
  }
  const int xt = thermostat_temp_x(icon_w);
  if (!t.complete || t.curr == kThermValueUnknown)
  {
    module_text(canvas, xt + kThermIncompleteDx, kThermIncompleteY, kThermIncomplete, kThermFontMid, false);
    if (!t.complete)
    {
      return;
    }
  }
  else if (t.curr != kThermValueHidden)
  {
    draw_therm_current(canvas, t.curr, xt);
  }
  draw_therm_setpoint(canvas, t);
}

// Small crossed "CLU" at the top left (no CLU), drawn in the "on" phase of its 1 s blink.
void draw_therm_no_clu(Canvas &canvas, bool blink_on)
{
  if (!blink_on)
  {
    return;
  }
  module_text(canvas, kThermNoCluX, 0, "CLU", kThermFontSmall, false);
  canvas.line(0, 0, kThermNoCluCrossX, kThermNoCluCrossY, 1);
  canvas.line(0, kThermNoCluCrossY, kThermNoCluCrossX, 0, 1);
}

// Renders the thermostat page view of the module (therm_thread draw part, 7.0.6).
void render_thermostat(Canvas &canvas, const IconTable &icons, const smartpanel::SmartPanelSnap &snap)
{
  const smartpanel::ThermostatSnap &t = snap.active_thermostat;
  IconBitmap custom_bm{};
  const bool custom = !snap.no_clu_sign && therm_custom_icon(icons, t, custom_bm);
  if (custom)
  {
    canvas.icon(0, 0, custom_bm, false);
    // Big icon: only that bitmap at (0,0).
    if (static_cast<int>(custom_bm.width) > kThermBigIconW)
    {
      return;
    }
  }
  draw_therm_dots(canvas, t);
  draw_lines(canvas, kThermArrow);
  if (t.state_on)
  {
    draw_lines(canvas, kThermPlus);
    draw_lines(canvas, kThermMinus);
  }
  if (snap.no_clu_sign)
  {
    draw_therm_no_clu(canvas, snap.no_clu_blink);
  }
  else
  {
    draw_therm_values(canvas, t, custom, custom ? static_cast<int>(custom_bm.width) : 0);
  }
  module_text(canvas, therm_centre_x(t.name, kThermFontSmall), kThermNameY, t.name, kThermFontSmall, false);
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Text measurement – also called by tests (part of the public API; A4 Z-142)

// Measures the pixel width of `text` in font_size without drawing.
// Returns 0 for null/empty string or unknown font_size.
int text_width(const char *text, int font_size)
{
  if (text == nullptr || *text == '\0')
  {
    return 0;
  }
  int w    = 0;
  const char *p = text;
  while (*p != '\0')
  {
    const std::uint32_t cp = utf8_next(&p);
    if (cp == 0)
    {
      continue;
    }
    GlyphInfo g;
    if (find_glyph(font_size, cp, g))
    {
      w += static_cast<int>(g.advance);
    }
  }
  return w;
}

// u8g2_GetStrWidth of the module with this renderer's font metrics: the sum of the advances, but the last glyph
// counts up to its ink (advances - last advance + last glyph's x offset + ink width) when it has ink.
// Returns 0 for null/empty string or unknown font_size.  Measured per UTF-8 code point (the module walks bytes).
int module_str_width(const char *text, int font_size)
{
  if (text == nullptr || *text == '\0')
  {
    return 0;
  }
  int w = 0;
  int last_adv = 0;
  int last_ink = 0;
  const char *p = text;
  while (*p != '\0')
  {
    const std::uint32_t cp = utf8_next(&p);
    GlyphInfo g;
    if (cp == 0 || !find_glyph(font_size, cp, g))
    {
      continue;
    }
    last_adv = static_cast<int>(g.advance);
    last_ink = glyph_ink_right(g);
    w += last_adv;
  }
  // u8g2_string_width: the ink correction only when the last glyph has a bitmap (a space keeps its advance).
  return last_ink > 0 ? w - last_adv + last_ink : w;
}

// Reference descent of a font as u8g2 (descent of 'g', negative: rows below the baseline); 0 for an unknown
// size.  The reference ascent is the cap height (font_height), which puts capitals at y + 1 with font position top.
int font_ref_descent(int font_size)
{
  GlyphInfo g;
  if (!find_glyph(font_size, static_cast<std::uint32_t>('g'), g))
  {
    return 0;
  }
  return font_height(font_size) - (static_cast<int>(g.y_off) + static_cast<int>(g.height));
}

// x of disp_draw_text(0x80, ...): 64 - string width / 2 (the width halved by a shift of the unsigned value).
int module_centre_x(const char *text, int font_size)
{
  return Framebuffer128x64::kWidth / 2 - module_str_width(text, font_size) / 2;
}

// y of disp_draw_text(..., 0x80, ...): 32 - (ascent + descent) / 2, C division (towards zero).
int module_centre_y(int font_size)
{
  return Framebuffer128x64::kHeight / 2 - (font_height(font_size) + font_ref_descent(font_size)) / 2;
}

// Gesture feedback word and its x (ui_draw_gesture 7.0.6) for hint_gesture_dir `dir` (0 Up, 1 Down, 2 Left,
// 3 Right): "UP" 60, "DOWN" 50, "LEFT" 50, "RIGHT" 45; "" and x 0 for any other value.
const char *gesture_hint_text(int dir, int &x)
{
  struct Word
  {
    const char *text;
    int x;
  };
  static constexpr Word kWords[] = {{"UP", 60}, {"DOWN", 50}, {"LEFT", 50}, {"RIGHT", 45}};
  constexpr int kCount = static_cast<int>(sizeof(kWords) / sizeof(kWords[0]));
  if (dir < 0 || dir >= kCount)
  {
    x = 0;
    return "";
  }
  x = kWords[dir].x;
  return kWords[dir].text;
}

// ---------------------------------------------------------------------------
// Thermostat page layout helpers – also called by tests (part of the public API)

// Mode text of the 7.0.6 thermostat page for Mode value `mode`: 0 Man, 2 Auto, 1 and 3..7 Dsyn, 8 Cool,
// 9 Heat, 10 Fan, 11 Dry, 12 Auto; "" for any other value.
const char *thermostat_mode_text(std::uint8_t mode)
{
  static constexpr const char *kTexts[] = {"Man", "Dsyn", "Auto", "Dsyn", "Dsyn", "Dsyn", "Dsyn",
                                           "Dsyn", "Cool", "Heat", "Fan", "Dry", "Auto"};
  constexpr std::size_t kCount = sizeof(kTexts) / sizeof(kTexts[0]);
  return mode < kCount ? kTexts[mode] : "";
}

// True when the shown thermostat has a custom icon wider than 64 px (big-icon view: only the icon, every
// button click raises OnThermXModeButtonClick).
bool thermostat_big_icon(const smartpanel::SmartPanelSnap &snap, const IconTable &icons)
{
  return thermostat_custom_icon_width(snap, icons) > kThermBigIconW;
}

// The bitmap width of the custom icon the page draws; 0 when it draws the default icon.
int thermostat_custom_icon_width(const smartpanel::SmartPanelSnap &snap, const IconTable &icons)
{
  IconBitmap bm{};
  return therm_custom_icon(icons, snap.active_thermostat, bm) ? static_cast<int>(bm.width) : 0;
}

// Xt: x of the big current temperature = max(custom icon width, 44); 0 for the default icon.
int thermostat_temp_x(int custom_icon_w)
{
  constexpr int kMinTempX = 44;
  return custom_icon_w > kMinTempX ? custom_icon_w : kMinTempX;
}

// Position and font of ".d °C": x = Xt + 12 n + 13 (n = characters of the integer part) at y 14 in font 2;
// from x 94 on font 1 at y 18.
void thermostat_decimals_pos(int xt, int int_chars, int &x, int &y, int &font)
{
  constexpr int kPerChar = 12;
  constexpr int kGap = 13;
  constexpr int kSmallFromX = 94;
  x = xt + kPerChar * int_chars + kGap;
  if (x >= kSmallFromX)
  {
    y = kThermDecSmallY;
    font = kThermFontSmall;
    return;
  }
  y = kThermDecY;
  font = kThermFontMid;
}

// ---------------------------------------------------------------------------
// Button lookup helpers – also called by tests (part of the public API)

// Parses `id_str` as a non-negative decimal integer.
// Returns the value on success (0..255), or -1 when the string is empty,
// contains non-digit characters, or overflows uint8.
// Used to match Object_X_Id against button_nr (Z-118, 1-based).
int parse_button_nr(const char *id_str)
{
  if (id_str == nullptr || *id_str == '\0')
  {
    return -1;
  }
  int val = 0;
  const char *p = id_str;
  while (*p != '\0')
  {
    if (*p < '0' || *p > '9')
    {
      return -1;
    }
    val = val * 10 + (*p - '0');
    if (val > 255)
    {
      return -1; // overflow guard
    }
    ++p;
  }
  return val;
}

// Finds the PanelButtonSnap whose button_nr matches `nr`.
// Returns a pointer into `snap.buttons[]`, or nullptr when not found.
const smartpanel::PanelButtonSnap *find_button_by_nr(const smartpanel::SmartPanelSnap &snap, int nr)
{
  if (nr < 0)
  {
    return nullptr;
  }
  for (int i = 0; i < static_cast<int>(snap.button_count); ++i)
  {
    if (static_cast<int>(snap.buttons[i].button_nr) == nr)
    {
      return &snap.buttons[i];
    }
  }
  return nullptr;
}

// ---------------------------------------------------------------------------
// No-CLU sign and FreeDraw timeout screen (module 7.0.6 ui_task)

// Draws the small crossed "CLU" a buttons page shows after its content with the link lost, only in the "on" phase
// of the 1000 ms blink (`blink_on`).
static void draw_no_clu_sign(Canvas &canvas, bool blink_on)
{
  if (!blink_on)
  {
    return;
  }
  module_text(canvas, kNoCluTextX, kNoCluTextY, "CLU", kNoCluFont, false);
  canvas.line(kNoCluLeftX, kNoCluTopY, kNoCluRightX, kNoCluBotY, 1);
  canvas.line(kNoCluLeftX, kNoCluBotY, kNoCluRightX, kNoCluTopY, 1);
}

// Draws the FreeDraw timeout screen of the module (page state 5): "page:" and the page name when the page has a
// type (`page_typed`), "free draw", and "! NO CLU ! " with the link lost (`link_lost`), else "! TIMEOUT !".
// Hypothesis Z-148 closed by the 7.0.6 code: one u8g2_DrawStr per item, font 1, font position top.
static void render_freedraw_timeout(Canvas &canvas, const char *page_name, bool page_typed, bool link_lost)
{
  if (page_typed)
  {
    module_text(canvas, kTimeoutPageX, kTimeoutTopY, "page:", kTimeoutFont, false);
    module_text(canvas, kTimeoutNameX, kTimeoutTopY, page_name, kTimeoutFont, false);
  }
  module_text(canvas, kTimeoutFreeX, kTimeoutFreeY, "free draw", kTimeoutFont, false);
  if (link_lost)
  {
    module_text(canvas, kTimeoutNoCluMsgX, kTimeoutMsgY, "! NO CLU ! ", kTimeoutFont, false);
  }
  else
  {
    module_text(canvas, kTimeoutMsgX, kTimeoutMsgY, "! TIMEOUT !", kTimeoutFont, false);
  }
}

// Renders the FreeDraw view: the shown commands, or the timeout screen with "! NO CLU ! " once the OnDraw window
// ended with the link lost (page state 5, snap.freedraw_no_clu_screen from the ui task).
static void render_freedraw(Canvas &canvas, const IconTable &icons, const smartpanel::SmartPanelSnap &snap)
{
  if (!snap.no_clu_sign || !snap.freedraw_no_clu_screen)
  {
    exec_draw_list(canvas, icons, snap.panel.draw_list);
    return;
  }
  const int pidx = snap.panel.page_nr - 1;
  const bool in_range = pidx >= 0 && pidx < static_cast<int>(smartpanel::kSmartPanelMaxPages);
  const char *name = in_range ? snap.pages[pidx].page_name : "";
  const bool typed = in_range && snap.pages[pidx].page_type != 0;
  render_freedraw_timeout(canvas, name, typed, true);
}

// ---------------------------------------------------------------------------
// Pure view selection function

// Evaluates active view from snapshot state with strict priority:
//   no_clu_sign → hint_kind → PageType (3=FreeDraw, 1=Buttons, 2=Thermostats, 0=display_mode).
// Hypothesis Z-147: PageType 0 (Inactive) uses display_mode for backward compatibility (manual l. 80).
DisplayView select_display_view(const smartpanel::SmartPanelSnap &snap)
{
  // The link state does not choose the view (7.0.6): each view draws its own no-CLU mark (render()).
  // 1. Page-change / gesture hint overlay.
  if (snap.panel.hint_kind != smartpanel::PageHintKind::None)
  {
    return DisplayView::PageHint;
  }

  // 2. Resolve view by active page's PageType (feature 0).
  const int page_idx = snap.panel.page_nr - 1;
  if (page_idx >= 0 && page_idx < static_cast<int>(smartpanel::kSmartPanelMaxPages))
  {
    const std::uint8_t page_type = snap.pages[page_idx].page_type;
    if (page_type == 3)
    {
      return DisplayView::FreeDraw;
    }
    if (page_type == 1)
    {
      return DisplayView::Buttons;
    }
    if (page_type == 2)
    {
      return DisplayView::Thermostats;
    }
    // Hypothesis Z-147: PageType 0 (Inactive) is a backward-compatibility mode (manual l. 80)
    // where display_mode (0=ShowButtons, 1=DisplayContent) selects between Buttons and FreeDraw.
    if (page_type == 0)
    {
      return (snap.panel.display_mode == 1) ? DisplayView::FreeDraw : DisplayView::Buttons;
    }
  }

  // Fallback for invalid page index: follow display_mode.
  return (snap.panel.display_mode == 1) ? DisplayView::FreeDraw : DisplayView::Buttons;
}

// ---------------------------------------------------------------------------
// Public API: render into Framebuffer128x64 (backward-compatible, 1-bit path)

// Renders one frame.  Clears the framebuffer, then draws according to the snapshot state.
// When snap.no_clu_sign is true, draws the crossed-CLU sign.
// Dispatch order: no_clu_sign → hint → display_mode (0=Buttons/Thermostats, 1=FreeDraw).
void render(const smartpanel::SmartPanelSnap &snap,
            const IconTable              &icons,
            Framebuffer128x64            &fb)
{
  // Wrap the framebuffer in a MonoCanvas and delegate to the Canvas-based render.
  MonoCanvas mono(fb);
  render(snap, icons, static_cast<Canvas &>(mono));
}

// ---------------------------------------------------------------------------
// Public API: render into any Canvas (MonoCanvas or HiResCanvas)

// Renders one frame into `canvas`.
// Clears the canvas, then dispatches based on snap state.
void render(const smartpanel::SmartPanelSnap &snap,
            const IconTable              &icons,
            Canvas                       &canvas)
{
  canvas.clear();

  if (!snap.valid && !snap.no_clu_sign)
  {
    return;
  }

  const DisplayView view = select_display_view(snap);
  switch (view)
  {
    case DisplayView::PageHint:
      draw_page_hint(canvas, icons, snap.panel);
      break;

    case DisplayView::Buttons:
      render_buttons(canvas, icons, snap);
      if (snap.no_clu_sign)
      {
        draw_no_clu_sign(canvas, snap.no_clu_blink);
      }
      break;

    case DisplayView::Thermostats:
      render_thermostat(canvas, icons, snap);
      break;

    case DisplayView::FreeDraw:
      render_freedraw(canvas, icons, snap);
      break;
  }
}

} // namespace smartpanel_oled

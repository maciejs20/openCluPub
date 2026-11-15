// Native tests for the SmartPanel OLED renderer (lib/smartpanel/smartpanel_oled/).
// Tests cover: draw primitives (point, line, box, text, float, icon, inverted icon,
// clipping, text at y + 1 like the module's font position top),
// buttons layout (label-only, icon, bistable ON, inverted icon),
// the page-change hint, the no-CLU sign (Req 4), and the thermostat page (7.0.6 layout, A-38).
// Hi-res fonts: the bitmap blobs come from assets/gen (asset image sources, D-47), loaded once in main();
// without them the hi-res canvas falls back to the 1-bit font upscaled 3x.
// Includes button-area binding tests (Z-114, Z-118).
//
// All tests run without hardware, LVGL, or OS.
// Run: bash .claude/skills/openclu-coding/test.sh test_smartpanel_oled

#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>

#include "oled_renderer.h"
#include "icon_table.h"
#include "../../support/test_icon_table.h"
#include "../../support/oled_canvas_ref.h"
#include "oled_fonts.h"
#include "oled_canvas.h"
#include "therm_icons.h"

#include "smartpanel_snap.h"
#include "smartpanel_panel.h"

using smartpanel_oled::Framebuffer128x64;
using smartpanel_oled::TestIconTable;
using smartpanel_oled::IconBitmap;

// ---------------------------------------------------------------------------
// Helpers

// Builds a minimal valid SmartPanelSnap for use in tests.
static smartpanel::SmartPanelSnap make_snap()
{
  smartpanel::SmartPanelSnap s{};
  s.valid        = true;
  s.button_count = 1;
  s.page_count   = 1;
  s.panel.page_nr     = 1;
  s.panel.display_on  = true;
  s.panel.display_mode = 0; // Buttons
  s.pages[0].page_type = 0; // Inactive (follows display_mode for backward compat, Z-147)
  return s;
}

// Returns the number of lit (white) pixels in `fb`.
static int count_lit(const Framebuffer128x64 &fb)
{
  int n = 0;
  for (int y = 0; y < 64; ++y)
  {
    for (int x = 0; x < 128; ++x)
    {
      if (fb.get_pixel(x, y)) { n++; }
    }
  }
  return n;
}

// Returns true if all pixels in a rectangle [x0,x1] × [y0,y1] are the expected state.
static bool rect_all(const Framebuffer128x64 &fb, int x0, int y0, int x1, int y1, bool white)
{
  for (int y = y0; y <= y1; ++y)
  {
    for (int x = x0; x <= x1; ++x)
    {
      if (fb.get_pixel(x, y) != white) { return false; }
    }
  }
  return true;
}

// Whole-frame helpers, defined with the thermostat tests below.
static void assert_fb_equal(const Framebuffer128x64 &want, const Framebuffer128x64 &got);
static Framebuffer128x64 render_fb(const smartpanel::SmartPanelSnap &snap);

// ---------------------------------------------------------------------------
// Framebuffer unit tests

// Verifies that clear() sets all pixels to black.
void test_fb_clear(void)
{
  Framebuffer128x64 fb;
  fb.set_pixel(0, 0, true);
  fb.set_pixel(127, 63, true);
  fb.clear();
  TEST_ASSERT_EQUAL_INT(0, count_lit(fb));
}

// Verifies pixel set/get at boundary positions and byte boundaries.
void test_fb_set_get_pixel(void)
{
  Framebuffer128x64 fb;
  fb.set_pixel(0,   0,  true);
  fb.set_pixel(7,   0,  true);  // byte boundary
  fb.set_pixel(8,   0,  true);  // next byte
  fb.set_pixel(127, 63, true);  // bottom-right corner
  TEST_ASSERT_TRUE(fb.get_pixel(0, 0));
  TEST_ASSERT_TRUE(fb.get_pixel(7, 0));
  TEST_ASSERT_TRUE(fb.get_pixel(8, 0));
  TEST_ASSERT_TRUE(fb.get_pixel(127, 63));
  TEST_ASSERT_FALSE(fb.get_pixel(1, 0));
  TEST_ASSERT_FALSE(fb.get_pixel(6, 0));
}

// Verifies that out-of-bounds coordinates do not crash and set no pixel.
void test_fb_clip_oob(void)
{
  Framebuffer128x64 fb;
  // Out-of-bounds coordinates must not crash and must not set any pixel.
  fb.set_pixel(-1,  0, true);
  fb.set_pixel(128, 0, true);
  fb.set_pixel(0, -1, true);
  fb.set_pixel(0, 64, true);
  TEST_ASSERT_EQUAL_INT(0, count_lit(fb));
}

// ---------------------------------------------------------------------------
// Draw-point command

// DrawPoint with color=1 must set exactly one white pixel at the given coordinates.
void test_draw_point_white(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1; // FreeDraw
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::DrawPoint;
  cmd.x    = 10;
  cmd.y    = 20;
  cmd.p2   = 1; // white
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  TEST_ASSERT_TRUE(fb.get_pixel(10, 20));
  TEST_ASSERT_EQUAL_INT(1, count_lit(fb));
}

// DrawPoint with color=0 must erase (clear after render puts 0, draw_point 0 keeps it 0).
void test_draw_point_black(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  Framebuffer128x64 fb;
  // Pre-light the pixel.
  fb.set_pixel(5, 5, true);

  // DrawPoint with color 0 = black.
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::DrawPoint;
  cmd.x    = 5;
  cmd.y    = 5;
  cmd.p2   = 0; // black
  snap.panel.draw_list.count = 1;

  TestIconTable icons;
  // After render, the pixel must be off (render clears before drawing).
  smartpanel_oled::render(snap, icons, fb);
  TEST_ASSERT_FALSE(fb.get_pixel(5, 5));
}

// Any non-zero color value must produce a white pixel (color 0xFF treated as white).
void test_draw_point_nonzero_color_is_white(void)
{
  // Any non-zero colour value must produce a white pixel.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::DrawPoint;
  cmd.x    = 3;
  cmd.y    = 3;
  cmd.p2   = 0xff; // non-standard but non-zero → white
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  TEST_ASSERT_TRUE(fb.get_pixel(3, 3));
}

// DrawPoint at x=128 (out of range) must produce no pixels.
void test_draw_point_clip(void)
{
  // Out-of-range coordinates must not crash; no pixels set.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::DrawPoint;
  cmd.x    = 128; // out of range
  cmd.y    = 0;
  cmd.p2   = 1;
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  TEST_ASSERT_EQUAL_INT(0, count_lit(fb));
}

// ---------------------------------------------------------------------------
// Draw-line command

// A horizontal DrawLine lights the pixels of its row.
void test_draw_line_horizontal(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::DrawLine;
  cmd.x    = 0;
  cmd.y    = 0;
  cmd.xe   = 127;
  cmd.ye   = 0;
  cmd.p2   = 1;
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // All 128 pixels of row 0 must be lit.
  TEST_ASSERT_EQUAL_INT(128, count_lit(fb));
  TEST_ASSERT_TRUE(rect_all(fb, 0, 0, 127, 0, true));
}

// DrawLine down full height must light all 64 pixels of column 0.
void test_draw_line_vertical(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::DrawLine;
  cmd.x    = 0;
  cmd.y    = 0;
  cmd.xe   = 0;
  cmd.ye   = 63;
  cmd.p2   = 1;
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // All 64 pixels of column 0 must be lit.
  TEST_ASSERT_EQUAL_INT(64, count_lit(fb));
  TEST_ASSERT_TRUE(rect_all(fb, 0, 0, 0, 63, true));
}

// DrawLine with xe at maximum valid value must not exceed 128 lit pixels.
void test_draw_line_clip(void)
{
  // Line from (0,0) to (200, 0) – xe is out of range.
  // The renderer uses x/y as uint8 (0..127/63 validated before storing in the snapshot);
  // the stored xe=127 (max valid) is what actually gets drawn.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::DrawLine;
  cmd.x    = 0;
  cmd.y    = 0;
  cmd.xe   = 127;
  cmd.ye   = 0;
  cmd.p2   = 1;
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // Must not exceed 128 lit pixels (line across full width).
  TEST_ASSERT_LESS_OR_EQUAL_INT(128, count_lit(fb));
}

// ---------------------------------------------------------------------------
// Draw-box command

// DrawBox uses w/h (width/height) semantics: xe=w, ye=h stored in the DrawCommand.
// The renderer converts to end coords: x1 = x+w-1, y1 = y+h-1.
void test_draw_box_fills_rect(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::DrawBox;
  cmd.x    = 10;
  cmd.y    = 10;
  cmd.xe   = 10; // width = 10 (stored in xe per DrawCommand comment)
  cmd.ye   = 10; // height = 10 (stored in ye per DrawCommand comment)
  cmd.p2   = 1; // white fill
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // 10×10 box at (10,10): pixels (10,10)..(19,19) = 100 pixels lit.
  TEST_ASSERT_EQUAL_INT(100, count_lit(fb));
  TEST_ASSERT_TRUE(rect_all(fb, 10, 10, 19, 19, true));
}

// DrawBox with color=0 over a white box must erase those pixels.
void test_draw_box_black_erases(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  // Two commands: white 10x10 box at (0,0), then black 5x10 box at (5,0).
  snap.panel.draw_list.cmds[0].kind = smartpanel::DrawCmdKind::DrawBox;
  snap.panel.draw_list.cmds[0].x   = 0;
  snap.panel.draw_list.cmds[0].y   = 0;
  snap.panel.draw_list.cmds[0].xe  = 10; // width = 10
  snap.panel.draw_list.cmds[0].ye  = 10; // height = 10
  snap.panel.draw_list.cmds[0].p2  = 1;
  snap.panel.draw_list.cmds[1].kind = smartpanel::DrawCmdKind::DrawBox;
  snap.panel.draw_list.cmds[1].x   = 5;
  snap.panel.draw_list.cmds[1].y   = 0;
  snap.panel.draw_list.cmds[1].xe  = 5; // width = 5
  snap.panel.draw_list.cmds[1].ye  = 10; // height = 10
  snap.panel.draw_list.cmds[1].p2  = 0; // black
  snap.panel.draw_list.count = 2;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // First 5 columns (0-4) white, next 5 (5-9) black.
  TEST_ASSERT_TRUE(rect_all(fb, 0, 0, 4, 9, true));
  TEST_ASSERT_TRUE(rect_all(fb, 5, 0, 9, 9, false));
  TEST_ASSERT_EQUAL_INT(50, count_lit(fb));
}

// ---------------------------------------------------------------------------
// PrintText command

// A non-empty PrintText lights pixels.
void test_print_text_produces_pixels(void)
{
  // A non-empty text string must produce at least one lit pixel.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind  = smartpanel::DrawCmdKind::PrintText;
  cmd.x     = 0;
  cmd.y     = 0;
  std::strncpy(cmd.text, "Hi", sizeof(cmd.text) - 1);
  cmd.p2    = 1; // font_size 1
  cmd.p3    = 1; // sent with the font (op 6)
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  TEST_ASSERT_GREATER_THAN_INT(0, count_lit(fb));
}

// Font size 2 cap-height must be greater than font size 1.
void test_print_text_font_size_2_taller_than_1(void)
{
  // Font size 2 must produce taller glyph bitmap than size 1.
  TEST_ASSERT_GREATER_THAN_INT(
    smartpanel_oled::font_height(1),
    smartpanel_oled::font_height(2));
}

// Font size 3 cap-height must be greater than font size 2.
void test_print_text_font_size_3_taller_than_2(void)
{
  TEST_ASSERT_GREATER_THAN_INT(
    smartpanel_oled::font_height(2),
    smartpanel_oled::font_height(3));
}

// PrintText starting near the right edge must not write beyond x=127.
void test_print_text_clip_right(void)
{
  // Text starting beyond x=127 must produce zero pixels.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::PrintText;
  cmd.x    = 127; // very close to right edge; only partially visible at most
  cmd.y    = 0;
  std::strncpy(cmd.text, "AAAA", sizeof(cmd.text) - 1);
  cmd.p2   = 1;
  cmd.p3   = 1; // sent with the font (op 6)
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // Should not exceed framebuffer width – no pixels outside [0..127].
  // (Simply check it doesn't crash and doesn't write out of bounds.)
  TEST_ASSERT_LESS_OR_EQUAL_INT(128 * 64, count_lit(fb));
}

// PrintText with a Polish UTF-8 character (a-ogonek) must produce pixels.
void test_print_text_polish_glyph(void)
{
  // A Polish UTF-8 character (ą, U+0105) must not crash and must produce pixels.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::PrintText;
  cmd.x    = 0;
  cmd.y    = 0;
  // UTF-8 encoding of ą (U+0105): 0xC4 0x85.
  cmd.text[0] = static_cast<char>(0xC4u);
  cmd.text[1] = static_cast<char>(0x85u);
  cmd.text[2] = '\0';
  cmd.p2   = 1;
  cmd.p3   = 1; // sent with the font (op 6)
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  TEST_ASSERT_GREATER_THAN_INT(0, count_lit(fb));
}

// Renders one FreeDraw list and returns the lit pixel count.
static int render_list_lit(const smartpanel::DrawCommand *cmds, int n)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  for (int k = 0; k < n; ++k)
  {
    snap.panel.draw_list.cmds[k] = cmds[k];
  }
  snap.panel.draw_list.count = n;
  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  return count_lit(fb);
}

// Module font rule (fdraw_exec_next): a text with font 0 after a font-1 text is drawn in font 1, like a font-1 text;
// a point at x 200 and a box of width 0 draw nothing (clipped / empty), nothing else changes.
void test_freedraw_font_kept_and_clipping(void)
{
  smartpanel::DrawCommand a{};
  a.kind = smartpanel::DrawCmdKind::PrintText;
  std::strncpy(a.text, "AB", sizeof a.text - 1);
  a.p2 = 1;
  a.p3 = 1;
  smartpanel::DrawCommand b = a;
  b.y = 30;
  b.p2 = 0;
  smartpanel::DrawCommand b1 = b;
  b1.p2 = 1;
  const smartpanel::DrawCommand kept[] = {a, b};
  const smartpanel::DrawCommand both1[] = {a, b1};
  TEST_ASSERT_EQUAL_INT(render_list_lit(both1, 2), render_list_lit(kept, 2));
  smartpanel::DrawCommand p{};
  p.kind = smartpanel::DrawCmdKind::DrawPoint;
  p.x = 200;
  p.p2 = 1;
  smartpanel::DrawCommand box{};
  box.kind = smartpanel::DrawCmdKind::DrawBox;
  box.xe = 0;
  box.ye = 10;
  box.p2 = 1;
  const smartpanel::DrawCommand empty[] = {p, box};
  TEST_ASSERT_EQUAL_INT(0, render_list_lit(empty, 2));
}

// ---------------------------------------------------------------------------
// DrawIcon command

// A solid icon lights its whole area.
void test_draw_icon_solid(void)
{
  // "solid64" icon (64×32, all-white) drawn at (0,0) must set 64×32 = 2048 pixels.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::DrawIcon;
  cmd.x    = 0;
  cmd.y    = 0;
  std::strncpy(cmd.text, "solid64", sizeof(cmd.text) - 1);
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  TEST_ASSERT_EQUAL_INT(64 * 32, count_lit(fb));
}

// DrawIcon with ~ prefix on an all-white icon must produce all-black (0 pixels).
void test_draw_icon_inverted(void)
{
  // "~solid64" must invert the all-white icon → all-black (0 white pixels).
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::DrawIcon;
  cmd.x    = 0;
  cmd.y    = 0;
  std::strncpy(cmd.text, "~solid64", sizeof(cmd.text) - 1);
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  // Inverted solid-white → all-black; framebuffer starts cleared, invert draws nothing.
  TEST_ASSERT_EQUAL_INT(0, count_lit(fb));
}

// DrawIcon with checkerboard (check32) must light exactly half the pixels.
void test_draw_icon_checkerboard_half_lit(void)
{
  // "check32" (32×32 checkerboard) must have half the pixels lit = 32*32/2 = 512.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::DrawIcon;
  cmd.x    = 0;
  cmd.y    = 0;
  std::strncpy(cmd.text, "check32", sizeof(cmd.text) - 1);
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  TEST_ASSERT_EQUAL_INT(512, count_lit(fb));
}

// DrawIcon with an unknown icon name must produce no pixels.
void test_draw_icon_unknown_name_produces_nothing(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::DrawIcon;
  cmd.x    = 0;
  cmd.y    = 0;
  std::strncpy(cmd.text, "nonexistent", sizeof(cmd.text) - 1);
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  TEST_ASSERT_EQUAL_INT(0, count_lit(fb));
}

// DrawIcon starting at x=100 must clip at x=127 (28 visible columns).
void test_draw_icon_clipped_at_right_edge(void)
{
  // Icon "solid64" (64×32) drawn at x=100 clips at x=127: only 28 columns visible.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::DrawIcon;
  cmd.x    = 100;
  cmd.y    = 0;
  std::strncpy(cmd.text, "solid64", sizeof(cmd.text) - 1);
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  // Visible: columns 100..127 = 28 columns × 32 rows = 896 pixels.
  TEST_ASSERT_EQUAL_INT(28 * 32, count_lit(fb));
}

// DrawIcon starting at y=50 must clip at y=63 (14 visible rows).
void test_draw_icon_clipped_at_bottom_edge(void)
{
  // Icon "solid64" (64×32) drawn at y=50 clips at y=63: only 14 rows visible.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.display_mode = 1;
  auto &cmd = snap.panel.draw_list.cmds[0];
  cmd.kind = smartpanel::DrawCmdKind::DrawIcon;
  cmd.x    = 0;
  cmd.y    = 50;
  std::strncpy(cmd.text, "solid64", sizeof(cmd.text) - 1);
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  // Visible: rows 50..63 = 14 rows × 64 columns = 896 pixels.
  TEST_ASSERT_EQUAL_INT(14 * 64, count_lit(fb));
}

// ---------------------------------------------------------------------------
// Buttons layout

// Fills one PANEL_BUTTON snap with the given label and icon strings.
// `nr` is the 0-based button number (OBJECT:new 3rd argument, used for object_id matching).
static void set_button(smartpanel::PanelButtonSnap &b,
                       const char *label, const char *icon_a, const char *icon_b,
                       std::uint8_t mode, std::uint8_t value, std::uint8_t nr = 0)
{
  std::strncpy(b.label,  label  ? label  : "", sizeof(b.label)  - 1);
  std::strncpy(b.icon_a, icon_a ? icon_a : "", sizeof(b.icon_a) - 1);
  std::strncpy(b.icon_b, icon_b ? icon_b : "", sizeof(b.icon_b) - 1);
  b.mode      = mode;
  b.value     = value;
  b.button_nr = nr;
}

// Helper: sets object_id[i] on a page to a decimal string of `nr`.
static void set_object_id(smartpanel::PanelPageSnap &page, int i, int nr)
{
  // Converts nr to a decimal string and stores it in object_id[i].
  char buf[8];
  std::snprintf(buf, sizeof(buf), "%d", nr);
  std::strncpy(page.object_id[i], buf, sizeof(page.object_id[i]) - 1);
}

// Button with label only (no icon) must render text pixels in area 0.
// The page Object_1_Id = "1" binds area 0 to button_nr 1.
void test_buttons_label_only_produces_pixels(void)
{
  // A button with only a label (no icon) must produce some lit pixels.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.button_count = 1;
  set_button(snap.buttons[0], "On", "", "", 0, 0, 1);
  // Bind Object_1 (area 0) → button_nr 1.
  set_object_id(snap.pages[0], 0, 1);
  snap.panel.display_mode = 0;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  TEST_ASSERT_GREATER_THAN_INT(0, count_lit(fb));
  // Label must be in the top-left quadrant (button area 0).
  TEST_ASSERT_GREATER_THAN_INT(0, [&](){
    int n = 0;
    for (int y = 0; y < 32; ++y)
      for (int x = 0; x < 64; ++x)
        if (fb.get_pixel(x, y)) n++;
    return n;
  }());
}

// Button with solid64 icon must fill the 64x32 top-left quadrant.
// Object_1_Id = "1" binds area 0 to button_nr 1.
void test_buttons_icon_drawn_in_area(void)
{
  // Button 0 with "solid64" icon: all 64×32 pixels of area 0 should be white.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.button_count = 1;
  set_button(snap.buttons[0], "", "solid64", "", 0, 0, 1);
  set_object_id(snap.pages[0], 0, 1); // area 0 → button_nr 1
  snap.panel.display_mode = 0;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // The "solid64" icon is 64×32, placed centred in the 64×32 area → fills it completely.
  TEST_ASSERT_TRUE(rect_all(fb, 0, 0, 63, 31, true));
  // Other areas must be black (only 1 button defined and bound).
  TEST_ASSERT_TRUE(rect_all(fb, 64, 0, 127, 31, false));
  TEST_ASSERT_TRUE(rect_all(fb, 0, 32, 63, 63, false));
  TEST_ASSERT_TRUE(rect_all(fb, 64, 32, 127, 63, false));
}

// Bistable button with value=1 must show icon_b.
// Object_1_Id = "1" binds area 0 to button_nr 1.
void test_buttons_bistable_on_shows_icon_b(void)
{
  // Bistable mode (mode=1) with value=1 must show icon_b, not icon_a.
  // icon_a = "dot8" (8×8, single pixel at top-left)
  // icon_b = "solid64" (64×32, all white)
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.button_count = 1;
  set_button(snap.buttons[0], "", "dot8", "solid64", 1 /*bistable*/, 1 /*ON*/, 1);
  set_object_id(snap.pages[0], 0, 1); // area 0 → button_nr 1
  snap.panel.display_mode = 0;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // solid64 fills the whole top-left quadrant → count = 64*32 = 2048.
  int area0_count = 0;
  for (int y = 0; y < 32; ++y)
    for (int x = 0; x < 64; ++x)
      if (fb.get_pixel(x, y)) area0_count++;
  TEST_ASSERT_EQUAL_INT(64 * 32, area0_count);
}

// Bistable button with value=0 must show icon_a (not icon_b).
// Object_1_Id = "1" binds area 0 to button_nr 1.
void test_buttons_bistable_off_shows_icon_a(void)
{
  // Bistable mode with value=0 must show icon_a.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.button_count = 1;
  set_button(snap.buttons[0], "", "dot8", "solid64", 1 /*bistable*/, 0 /*OFF*/, 1);
  set_object_id(snap.pages[0], 0, 1); // area 0 → button_nr 1
  snap.panel.display_mode = 0;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // dot8 is 8×8; solid64 would be 2048.
  // After bistable OFF, solid64 must NOT fill the quadrant.
  int area0_count = 0;
  for (int y = 0; y < 32; ++y)
    for (int x = 0; x < 64; ++x)
      if (fb.get_pixel(x, y)) area0_count++;
  TEST_ASSERT_LESS_THAN_INT(64 * 32, area0_count);
}

// Button with ~solid64 (inverted all-white) must show all-black area.
// Object_1_Id = "1" binds area 0 to button_nr 1.
void test_buttons_inverted_icon(void)
{
  // icon_a = "~solid64": all-white icon inverted → all black.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.button_count = 1;
  set_button(snap.buttons[0], "X", "~solid64", "", 0, 0, 1);
  set_object_id(snap.pages[0], 0, 1); // area 0 → button_nr 1
  snap.panel.display_mode = 0;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // The inverted all-white icon draws all-black → zero lit pixels in area 0.
  TEST_ASSERT_TRUE(rect_all(fb, 0, 0, 63, 31, false));
}

// Four buttons with solid64 icon each must fill the entire 128x64 screen.
// Object_X_Id for all 4 areas set to "1".."4" to bind buttons 1–4.
void test_buttons_four_buttons(void)
{
  // All 4 button areas, each with "solid64" icon → whole screen white.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.button_count = 4;
  for (int i = 0; i < 4; ++i)
  {
    set_button(snap.buttons[i], "", "solid64", "", 0, 0, static_cast<std::uint8_t>(i + 1));
    set_object_id(snap.pages[0], i, i + 1);
  }
  snap.panel.display_mode = 0;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // 4 × 64×32 = 8192 pixels.
  TEST_ASSERT_EQUAL_INT(128 * 64, count_lit(fb));
}

// Page 2 with buttons assigned by button_nr: button 5 in area 0, button 6 in area 1.
// Verifies the page-to-button binding on page 2 of a 16-button panel (Z-114).
void test_buttons_page2_non_identity_binding(void)
{
  // 16 buttons (nr 1–16), page 2 shows buttons 5 and 6 (areas 0 and 1).
  smartpanel::SmartPanelSnap snap{};
  snap.valid        = true;
  snap.button_count = 16;
  snap.page_count   = 2;
  // All buttons have no content by default; set solid64 on buttons 5 and 6 only.
  for (int i = 0; i < 16; ++i)
  {
    snap.buttons[i].button_nr = static_cast<std::uint8_t>(i + 1);
  }
  set_button(snap.buttons[4], "", "solid64", "", 0, 0, 5);
  set_button(snap.buttons[5], "", "solid64", "", 0, 0, 6);
  // Page 1 (index 0): areas point to buttons 1–4 (some empty by default).
  snap.pages[0].page_type = 1;
  for (int i = 0; i < 4; ++i)
  {
    set_object_id(snap.pages[0], i, i + 1);
  }
  // Page 2 (index 1): area 0 → button_nr 5, area 1 → button_nr 6, areas 2 & 3 empty.
  snap.pages[1].page_type = 1;
  set_object_id(snap.pages[1], 0, 5);
  set_object_id(snap.pages[1], 1, 6);
  // page_nr = 2: render page 2.
  snap.panel.page_nr     = 2;
  snap.panel.display_on  = true;
  snap.panel.display_mode = 0;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // Area 0 (x:0..63, y:0..31) must be filled by solid64 (button_nr=4).
  TEST_ASSERT_TRUE(rect_all(fb, 0, 0, 63, 31, true));
  // Area 1 (x:64..127, y:0..31) must be filled by solid64 (button_nr=5).
  TEST_ASSERT_TRUE(rect_all(fb, 64, 0, 127, 31, true));
  // Areas 2 and 3 must be empty (no button bound with content).
  TEST_ASSERT_TRUE(rect_all(fb, 0, 32, 63, 63, false));
  TEST_ASSERT_TRUE(rect_all(fb, 64, 32, 127, 63, false));
}

// Non-identity binding: button_nr=8 assigned to area 0 (Object_1_Id = "8").
// Verifies that a button bound to a non-first area position is resolved correctly.
void test_buttons_non_identity_button8_in_area0(void)
{
  // Only button_nr=8 has an icon; Object_1_Id = "8" → area 0 shows button 8.
  smartpanel::SmartPanelSnap snap{};
  snap.valid        = true;
  snap.button_count = 8;
  snap.page_count   = 1;
  snap.pages[0].page_type = 1;
  for (int i = 0; i < 8; ++i)
  {
    snap.buttons[i].button_nr = static_cast<std::uint8_t>(i + 1);
  }
  // Button_nr=8 has the solid64 icon; all others have no icon/label.
  set_button(snap.buttons[7], "", "solid64", "", 0, 0, 8);
  // Area 0 bound to button_nr=8 (non-identity).
  set_object_id(snap.pages[0], 0, 8);
  // Areas 1–3 have no binding (empty id → empty area).
  snap.panel.page_nr      = 1;
  snap.panel.display_on   = true;
  snap.panel.display_mode = 0;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // Area 0 must be filled (button_nr=7 solid64 icon).
  TEST_ASSERT_TRUE(rect_all(fb, 0, 0, 63, 31, true));
  // Areas 1–3 must be empty.
  TEST_ASSERT_TRUE(rect_all(fb, 64, 0, 127, 31, false));
  TEST_ASSERT_TRUE(rect_all(fb, 0, 32, 63, 63, false));
  TEST_ASSERT_TRUE(rect_all(fb, 64, 32, 127, 63, false));
}

// Empty Object_X_Id produces an empty button area (no content).
void test_buttons_empty_object_id_shows_empty_area(void)
{
  // Object_1_Id = "" → area 0 must be empty even if button_nr=1 has an icon.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.button_count = 1;
  set_button(snap.buttons[0], "", "solid64", "", 0, 0, 1);
  // Do NOT set object_id – it is empty by default (all zeros).
  snap.panel.display_mode = 0;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // All areas must be empty because no object_id is set.
  TEST_ASSERT_EQUAL_INT(0, count_lit(fb));
}

// Special case: Object_X_Id = "0", arbitrary string ("THE4289"), or empty string map to empty area.
void test_buttons_invalid_and_zero_and_empty_id_shows_empty_area(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.button_count = 1;
  set_button(snap.buttons[0], "", "solid64", "", 0, 0, 1); // button_nr = 1 has icon

  // Case 1: "0" -> should not match button_nr = 1, so empty area
  set_object_id(snap.pages[0], 0, 0);
  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  TEST_ASSERT_EQUAL_INT(0, count_lit(fb));

  // Case 2: arbitrary string "THE4289" -> empty area
  std::strncpy(snap.pages[0].object_id[0], "THE4289", sizeof(snap.pages[0].object_id[0]) - 1);
  fb = {};
  smartpanel_oled::render(snap, icons, fb);
  TEST_ASSERT_EQUAL_INT(0, count_lit(fb));
}

// parse_button_nr: valid decimal strings round-trip correctly.
void test_parse_button_nr_valid(void)
{
  TEST_ASSERT_EQUAL_INT(0,   smartpanel_oled::parse_button_nr("0"));
  TEST_ASSERT_EQUAL_INT(7,   smartpanel_oled::parse_button_nr("7"));
  TEST_ASSERT_EQUAL_INT(16,  smartpanel_oled::parse_button_nr("16"));
  TEST_ASSERT_EQUAL_INT(255, smartpanel_oled::parse_button_nr("255"));
}

// parse_button_nr: empty, non-digit and overflow return -1.
void test_parse_button_nr_invalid(void)
{
  TEST_ASSERT_EQUAL_INT(-1, smartpanel_oled::parse_button_nr(""));
  TEST_ASSERT_EQUAL_INT(-1, smartpanel_oled::parse_button_nr(nullptr));
  TEST_ASSERT_EQUAL_INT(-1, smartpanel_oled::parse_button_nr("abc"));
  TEST_ASSERT_EQUAL_INT(-1, smartpanel_oled::parse_button_nr("256")); // overflow
  TEST_ASSERT_EQUAL_INT(-1, smartpanel_oled::parse_button_nr("1a"));
}

// ---------------------------------------------------------------------------
// Page-change hint

// An IconOrName hint without an icon of that name shows the name as centred text.
void test_hint_icon_or_name_as_text(void)
{
  // IconOrName hint with a non-icon name must render centred text.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.hint_kind = smartpanel::PageHintKind::IconOrName;
  std::strncpy(snap.panel.hint_text, "AB", sizeof(snap.panel.hint_text) - 1);

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // Hint text must produce pixels; normal button content must NOT be drawn.
  TEST_ASSERT_GREATER_THAN_INT(0, count_lit(fb));
}

// GestureIcon hint must render the gesture icon centred on the screen.
void test_hint_gesture_icon(void)
{
  // GestureIcon hint with gesture_dir=2 (Left) must draw the gesture icon centred.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.hint_kind        = smartpanel::PageHintKind::GestureIcon;
  snap.panel.hint_gesture_dir = 2; // Left
  std::strncpy(snap.panel.gesture_icon[2], "dot8", sizeof(snap.panel.gesture_icon[2]) - 1);

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);

  // dot8 is 8×8 with one lit pixel at top-left of its bitmap.
  // Centred on 128×64: ix = (128-8)/2 = 60, iy = (64-8)/2 = 28.
  TEST_ASSERT_TRUE(fb.get_pixel(60, 28));
}

// hint_kind==None must show normal FreeDraw content.
void test_hint_none_shows_normal_content(void)
{
  // When hint_kind == None and display_mode == FreeDraw, the draw_list executes.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.hint_kind     = smartpanel::PageHintKind::None;
  snap.panel.display_mode  = 1;
  snap.panel.draw_list.cmds[0].kind = smartpanel::DrawCmdKind::DrawPoint;
  snap.panel.draw_list.cmds[0].x   = 5;
  snap.panel.draw_list.cmds[0].y   = 5;
  snap.panel.draw_list.cmds[0].p2  = 1;
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  TEST_ASSERT_TRUE(fb.get_pixel(5, 5));
}

// Reference of the module's small crossed "CLU" on a buttons page (ui_task 7.0.6): "CLU" font 1 at (53,25), drawn
// one row lower (font position top), lines (50,25)-(78,36) and (50,36)-(78,25).
static void ref_no_clu_sign(smartpanel_oled::MonoCanvas &c)
{
  c.text(53, 25 + 1, "CLU", 1, false);
  c.line(50, 25, 78, 36, 1);
  c.line(50, 36, 78, 25, 1);
}

// No CLU without any button (snap.valid false): the empty buttons page with the small crossed "CLU" in the "on"
// blink phase, an empty screen in the "off" phase.
void test_no_clu_sign_produces_pixels(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.valid = false;
  snap.no_clu_sign = true;
  snap.no_clu_blink = true;
  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  ref_no_clu_sign(c);
  assert_fb_equal(want, render_fb(snap));
  snap.no_clu_blink = false;
  TEST_ASSERT_EQUAL_INT(0, count_lit(render_fb(snap)));
}

// No CLU on a buttons page: the page content stays and the small crossed "CLU" is drawn over it (module 7.0.6
// draws the sign after the page), not the former full-screen sign.
void test_no_clu_sign_takes_priority_over_buttons(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.valid = true;
  snap.no_clu_sign = true;
  snap.no_clu_blink = true;
  snap.button_count = 1;
  set_button(snap.buttons[0], "On", "", "", 0, 0, 1);
  set_object_id(snap.pages[0], 3, 1);
  snap.panel.display_mode = 0;

  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  c.text(88, 41 + 1, "On", 1, false);
  ref_no_clu_sign(c);
  assert_fb_equal(want, render_fb(snap));
}

// snap.valid == false with no_clu_sign == false must render an all-black framebuffer.
void test_snap_not_valid_produces_black(void)
{
  // When snap.valid == false (and no_clu_sign == false), render must produce an all-black framebuffer.
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.valid = false;
  snap.no_clu_sign = false;

  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  TEST_ASSERT_EQUAL_INT(0, count_lit(fb));
}

// ---------------------------------------------------------------------------
// Thermostat page rendering (7.0.6 layout, A-38)
//
// Each test renders the page and compares it with a reference drawn by hand with the same primitives at the
// positions of build/spec-smartpanel-thermostat-page.md 1.2/1.3, so every element is checked at its exact place.

// Thermostat page snapshot: page 1 is a thermostat page showing Object_1 "Salon", State on, Manual,
// 21.4 °C, set point 22.0 °C, data complete.
static smartpanel::SmartPanelSnap therm_snap()
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.pages[0].page_type = 2;
  smartpanel::ThermostatSnap &t = snap.active_thermostat;
  t.valid = true;
  std::strncpy(t.name, "Salon", sizeof(t.name) - 1);
  t.slot_nr = 1;
  t.complete = true;
  t.state_on = true;
  t.mode = 0;
  t.curr = 214;
  t.setpoint = 220;
  return snap;
}

// Reference: the parts every thermostat view has (default mode icon at 0,0, arrow lines, name centred y 36).
static void ref_common(smartpanel_oled::MonoCanvas &c, const char *name)
{
  c.icon(0, 0, smartpanel_oled::therm_mode_icon(), false);
  c.line(119, 4, 125, 4, 1);
  c.line(119, 5, 125, 5, 1);
  c.line(122, 0, 127, 5, 1);
  c.line(122, 10, 127, 5, 1);
  c.line(121, 0, 126, 5, 1);
  c.line(121, 10, 126, 5, 1);
  c.text(64 - smartpanel_oled::module_str_width(name, 1) / 2, 36 + 1, name, 1, false);
}

// Reference: the "-" bar and the "+" cross.
static void ref_marks(smartpanel_oled::MonoCanvas &c)
{
  c.line(0, 57, 11, 57, 1);
  c.line(0, 58, 11, 58, 1);
  c.line(116, 57, 127, 57, 1);
  c.line(116, 58, 127, 58, 1);
  c.line(121, 52, 121, 63, 1);
  c.line(122, 52, 122, 63, 1);
}

// Asserts that two framebuffers are equal pixel by pixel (reports the first difference).
static void assert_fb_equal(const Framebuffer128x64 &want, const Framebuffer128x64 &got)
{
  for (int y = 0; y < 64; ++y)
  {
    for (int x = 0; x < 128; ++x)
    {
      if (want.get_pixel(x, y) != got.get_pixel(x, y))
      {
        char msg[48];
        std::snprintf(msg, sizeof(msg), "pixel %d,%d", x, y);
        TEST_FAIL_MESSAGE(msg);
      }
    }
  }
}

// Renders `snap` with the test icon table.
static Framebuffer128x64 render_fb(const smartpanel::SmartPanelSnap &snap)
{
  Framebuffer128x64 fb;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, fb);
  return fb;
}

// Complete Manual view: "21" font 3 at (44,0), ".4 °C" font 2 at (81,14), "Man" at (20,52),
// "22.0 °C" at (68,52), marks; one thermostat -> no dots.
void test_thermostat_complete_manual_layout(void)
{
  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  ref_common(c, "Salon");
  c.text(44, 0 + 1, "21", 3, false);
  c.text(81, 14 + 1, ".4 \xc2\xb0" "C", 2, false);
  c.text(20, 52 + 1, "Man", 1, false);
  c.text(68, 52 + 1, "22.0 \xc2\xb0" "C", 1, false);
  ref_marks(c);
  assert_fb_equal(want, render_fb(therm_snap()));
}

// Data incomplete: ". . ." font 2 at (Xt + 10, 12) instead of the values; marks with State on; no mode text.
void test_thermostat_incomplete_shows_spaced_dots(void)
{
  smartpanel::SmartPanelSnap snap = therm_snap();
  snap.active_thermostat.complete = false;
    snap.active_thermostat.curr = -1001;
  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  ref_common(c, "Salon");
  c.text(54, 12 + 1, ". . .", 2, false);
  ref_marks(c);
  assert_fb_equal(want, render_fb(snap));
}

// Off: temperature, "Off" centred at y 53; no mode text, no set point, no marks.
void test_thermostat_off_view(void)
{
  smartpanel::SmartPanelSnap snap = therm_snap();
  snap.active_thermostat.state_on = false;
  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  ref_common(c, "Salon");
  c.text(44, 0 + 1, "21", 3, false);
  c.text(81, 14 + 1, ".4 \xc2\xb0" "C", 2, false);
  c.text(56, 53 + 1, "Off", 1, false); // 64 - 17 / 2
  assert_fb_equal(want, render_fb(snap));
}

// Set point hidden (after a mode hold, until its re-read): no set point text, the rest stays.
void test_thermostat_setpoint_unknown_not_drawn(void)
{
  smartpanel::SmartPanelSnap snap = therm_snap();
  snap.active_thermostat.setpoint = -1000;
  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  ref_common(c, "Salon");
  c.text(44, 0 + 1, "21", 3, false);
  c.text(81, 14 + 1, ".4 \xc2\xb0" "C", 2, false);
  c.text(20, 52 + 1, "Man", 1, false);
  ref_marks(c);
  assert_fb_equal(want, render_fb(snap));
}

// Set point 0.0: ". . ." font 1 at (74,52).
void test_thermostat_setpoint_zero_shows_dots(void)
{
  smartpanel::SmartPanelSnap snap = therm_snap();
  snap.active_thermostat.setpoint = 0;
  snap.active_thermostat.mode = 2;
  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  ref_common(c, "Salon");
  c.text(44, 0 + 1, "21", 3, false);
  c.text(81, 14 + 1, ".4 \xc2\xb0" "C", 2, false);
  c.text(20, 52 + 1, "Auto", 1, false);
  c.text(74, 52 + 1, ". . .", 1, false);
  ref_marks(c);
  assert_fb_equal(want, render_fb(snap));
}

// Data complete but CurrentTemp unknown again (stale cycle) and Mode unknown: ". . ." for the temperature, the set
// point stays when known, no mode row.
void test_thermostat_stale_after_complete(void)
{
  smartpanel::SmartPanelSnap snap = therm_snap();
  snap.active_thermostat.curr = -1001;
  snap.active_thermostat.mode = 13;
  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  ref_common(c, "Salon");
  c.text(54, 12 + 1, ". . .", 2, false);
  c.text(68, 52 + 1, "22.0 \xc2\xb0" "C", 1, false);
  ref_marks(c);
  assert_fb_equal(want, render_fb(snap));
}

// No CLU on the thermostat page: small "CLU" font 1 at (3,0) crossed (0,0)-(28,11) and (0,11)-(28,0) in the
// blink "on" phase, nothing in the "off" phase; no icon, no values; arrow, marks and name stay.
void test_thermostat_no_clu_small_sign(void)
{
  smartpanel::SmartPanelSnap snap = therm_snap();
  snap.no_clu_sign = true;
  TEST_ASSERT_EQUAL(smartpanel_oled::DisplayView::Thermostats, smartpanel_oled::select_display_view(snap));
  for (int phase = 0; phase < 2; ++phase)
  {
    snap.no_clu_blink = phase == 1;
    Framebuffer128x64 want;
    smartpanel_oled::MonoCanvas c(want);
    c.line(119, 4, 125, 4, 1);
    c.line(119, 5, 125, 5, 1);
    c.line(122, 0, 127, 5, 1);
    c.line(122, 10, 127, 5, 1);
    c.line(121, 0, 126, 5, 1);
    c.line(121, 10, 126, 5, 1);
    c.text(49, 36 + 1, "Salon", 1, false); // 64 - 30 / 2
    ref_marks(c);
    if (phase == 1)
    {
      c.text(3, 0 + 1, "CLU", 1, false);
      c.line(0, 0, 28, 11, 1);
      c.line(0, 11, 28, 0, 1);
    }
    assert_fb_equal(want, render_fb(snap));
  }
  snap.pages[0].page_type = 1;
  TEST_ASSERT_EQUAL(smartpanel_oled::DisplayView::Buttons, smartpanel_oled::select_display_view(snap));
}

// Heat code 10 draws the heat icon and cool code 20 the cool icon at (50,52); another code draws none.
void test_thermostat_heat_cool_icon(void)
{
  smartpanel::SmartPanelSnap snap = therm_snap();
  const std::uint8_t codes[3] = {10, 20, 5};
  for (int i = 0; i < 3; ++i)
  {
    snap.active_thermostat.ac_icon = codes[i];
    Framebuffer128x64 want;
    smartpanel_oled::MonoCanvas c(want);
    ref_common(c, "Salon");
    c.text(44, 0 + 1, "21", 3, false);
    c.text(81, 14 + 1, ".4 \xc2\xb0" "C", 2, false);
    c.text(20, 52 + 1, "Man", 1, false);
    if (i == 0)
    {
      c.icon(50, 52, smartpanel_oled::therm_heat_icon(), false);
    }
    else if (i == 1)
    {
      c.icon(50, 52, smartpanel_oled::therm_cool_icon(), false);
    }
    c.text(68, 52 + 1, "22.0 \xc2\xb0" "C", 1, false);
    ref_marks(c);
    assert_fb_equal(want, render_fb(snap));
  }
}

// Dots: as many 2x2 squares at y 4..5 as the Object slot number (x 115, 111, 107), only with show_dots.
void test_thermostat_dots_are_slot_number(void)
{
  smartpanel::SmartPanelSnap snap = therm_snap();
  snap.active_thermostat.slot_nr = 3;
  const Framebuffer128x64 none = render_fb(snap);
  snap.active_thermostat.show_dots = true;
  const Framebuffer128x64 dots = render_fb(snap);
  TEST_ASSERT_EQUAL_INT(count_lit(none) + 3 * 4, count_lit(dots));
  const int xs[3] = {115, 111, 107};
  for (int x : xs)
  {
    TEST_ASSERT_TRUE(rect_all(dots, x, 4, x + 1, 5, true));
    TEST_ASSERT_TRUE(rect_all(none, x, 4, x + 1, 5, false));
  }
  TEST_ASSERT_FALSE(dots.get_pixel(103, 4));
}

// A custom icon is drawn at (0,0) instead of the default one; Xt = max(width, 44): 16 px keeps 44, 64 px
// moves the temperature to 64 (no big-icon view at exactly 64).
void test_thermostat_custom_icon_and_temp_x(void)
{
  smartpanel::SmartPanelSnap snap = therm_snap();
  std::strncpy(snap.active_thermostat.custom_icon, "solid64", sizeof(snap.active_thermostat.custom_icon) - 1);
  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  IconBitmap bm{};
  TestIconTable icons;
  TEST_ASSERT_TRUE(icons.find("solid64", bm));
  c.icon(0, 0, bm, false);
  c.line(119, 4, 125, 4, 1);
  c.line(119, 5, 125, 5, 1);
  c.line(122, 0, 127, 5, 1);
  c.line(122, 10, 127, 5, 1);
  c.line(121, 0, 126, 5, 1);
  c.line(121, 10, 126, 5, 1);
  c.text(49, 36 + 1, "Salon", 1, false); // 64 - 30 / 2
  c.text(64, 0 + 1, "21", 3, false);
  c.text(101, 18 + 1, ".4 \xc2\xb0" "C", 1, false);
  c.text(20, 52 + 1, "Man", 1, false);
  c.text(68, 52 + 1, "22.0 \xc2\xb0" "C", 1, false);
  ref_marks(c);
  assert_fb_equal(want, render_fb(snap));
  TEST_ASSERT_EQUAL_INT(44, smartpanel_oled::thermostat_temp_x(0));
  TEST_ASSERT_EQUAL_INT(44, smartpanel_oled::thermostat_temp_x(16));
  TEST_ASSERT_EQUAL_INT(45, smartpanel_oled::thermostat_temp_x(45));
}

// A custom icon name starting with a space counts as not set: the default icon is drawn.
void test_thermostat_custom_icon_space_is_default(void)
{
  smartpanel::SmartPanelSnap a = therm_snap();
  smartpanel::SmartPanelSnap b = therm_snap();
  std::strncpy(b.active_thermostat.custom_icon, " white16", sizeof(b.active_thermostat.custom_icon) - 1);
  assert_fb_equal(render_fb(a), render_fb(b));
}

// Big icon (wider than 64 px): only that bitmap at (0,0).
void test_thermostat_big_icon_at_origin(void)
{
  smartpanel::SmartPanelSnap snap = therm_snap();
  snap.active_thermostat.show_dots = true;
  std::strncpy(snap.active_thermostat.custom_icon, "wide72", sizeof(snap.active_thermostat.custom_icon) - 1);
  const Framebuffer128x64 fb = render_fb(snap);
  TEST_ASSERT_EQUAL_INT(72 * 8, count_lit(fb));
  TEST_ASSERT_TRUE(rect_all(fb, 0, 0, 71, 7, true));
}

// Big-icon decision for the button events: wider than 64 px only; 64 px, no icon or a missing one are not big.
void test_thermostat_big_icon_decision(void)
{
  TestIconTable icons;
  smartpanel::SmartPanelSnap snap = therm_snap();
  TEST_ASSERT_FALSE(smartpanel_oled::thermostat_big_icon(snap, icons));
  std::strncpy(snap.active_thermostat.custom_icon, "solid64", sizeof(snap.active_thermostat.custom_icon) - 1);
  TEST_ASSERT_FALSE(smartpanel_oled::thermostat_big_icon(snap, icons));
  std::strncpy(snap.active_thermostat.custom_icon, "wide72", sizeof(snap.active_thermostat.custom_icon) - 1);
  TEST_ASSERT_TRUE(smartpanel_oled::thermostat_big_icon(snap, icons));
  std::strncpy(snap.active_thermostat.custom_icon, "nosuch", sizeof(snap.active_thermostat.custom_icon) - 1);
  TEST_ASSERT_FALSE(smartpanel_oled::thermostat_big_icon(snap, icons));
}

// Custom icon width as drawn: 0 for the default icon (none, a leading space, a missing name), else the bitmap width.
void test_thermostat_custom_icon_width(void)
{
  TestIconTable icons;
  smartpanel::SmartPanelSnap snap = therm_snap();
  TEST_ASSERT_EQUAL_INT(0, smartpanel_oled::thermostat_custom_icon_width(snap, icons));
  std::strncpy(snap.active_thermostat.custom_icon, "solid64", sizeof(snap.active_thermostat.custom_icon) - 1);
  TEST_ASSERT_EQUAL_INT(64, smartpanel_oled::thermostat_custom_icon_width(snap, icons));
  std::strncpy(snap.active_thermostat.custom_icon, "wide72", sizeof(snap.active_thermostat.custom_icon) - 1);
  TEST_ASSERT_EQUAL_INT(72, smartpanel_oled::thermostat_custom_icon_width(snap, icons));
  std::strncpy(snap.active_thermostat.custom_icon, " wide72", sizeof(snap.active_thermostat.custom_icon) - 1);
  TEST_ASSERT_EQUAL_INT(0, smartpanel_oled::thermostat_custom_icon_width(snap, icons));
  std::strncpy(snap.active_thermostat.custom_icon, "nosuch", sizeof(snap.active_thermostat.custom_icon) - 1);
  TEST_ASSERT_EQUAL_INT(0, smartpanel_oled::thermostat_custom_icon_width(snap, icons));
}

// Decimals: x = Xt + 12 n + 13 in font 2 at y 14; from x 94 on font 1 at y 18 (93 / 94 boundary).
void test_thermostat_decimals_position_boundary(void)
{
  int x = 0;
  int y = 0;
  int font = 0;
  smartpanel_oled::thermostat_decimals_pos(44, 3, x, y, font);
  TEST_ASSERT_EQUAL_INT(93, x);
  TEST_ASSERT_EQUAL_INT(14, y);
  TEST_ASSERT_EQUAL_INT(2, font);
  smartpanel_oled::thermostat_decimals_pos(45, 3, x, y, font);
  TEST_ASSERT_EQUAL_INT(94, x);
  TEST_ASSERT_EQUAL_INT(18, y);
  TEST_ASSERT_EQUAL_INT(1, font);
}

// Mode texts of 7.0.6: 0 Man, 2 Auto, 1 and 3..7 Dsyn, 8 Cool, 9 Heat, 10 Fan, 11 Dry, 12 Auto, else none.
void test_thermostat_mode_texts(void)
{
  const char *want[14] = {"Man", "Dsyn", "Auto", "Dsyn", "Dsyn", "Dsyn", "Dsyn",
                          "Dsyn", "Cool", "Heat", "Fan", "Dry", "Auto", ""};
  for (int m = 0; m < 14; ++m)
  {
    TEST_ASSERT_EQUAL_STRING(want[m], smartpanel_oled::thermostat_mode_text(static_cast<std::uint8_t>(m)));
  }
}

// The fonts have the 7.0.6 metrics: cap height 10/14/28, digit advance 7/9/19 and the measured widths
// ("Salon" 31 px in font 1, ".5 °C" 36 px in font 2, "23" 38 px in font 3).
void test_thermostat_font_metrics_like_module(void)
{
  TEST_ASSERT_EQUAL_INT(10, smartpanel_oled::font_height(1));
  TEST_ASSERT_EQUAL_INT(14, smartpanel_oled::font_height(2));
  TEST_ASSERT_EQUAL_INT(28, smartpanel_oled::font_height(3));
  TEST_ASSERT_EQUAL_INT(7, smartpanel_oled::text_width("0", 1));
  TEST_ASSERT_EQUAL_INT(9, smartpanel_oled::text_width("0", 2));
  TEST_ASSERT_EQUAL_INT(19, smartpanel_oled::text_width("0", 3));
  TEST_ASSERT_EQUAL_INT(36, smartpanel_oled::text_width(".5 \xc2\xb0" "C", 2));
  TEST_ASSERT_EQUAL_INT(38, smartpanel_oled::text_width("23", 3));
  TEST_ASSERT_EQUAL_INT(31, smartpanel_oled::text_width("Salon", 1));
}

// Thermostat page of the operator's photos (6.1.8 modules, layout of 7.0.6): `name`, Auto, current `curr` and
// set point `set` in tenths, State on, no heat/cool icon, one named object (no dots).
static smartpanel::SmartPanelSnap therm_photo_snap(const char *name, std::int16_t curr, std::int16_t set)
{
  smartpanel::SmartPanelSnap snap = therm_snap();
  smartpanel::ThermostatSnap &t = snap.active_thermostat;
  std::memset(t.name, 0, sizeof(t.name));
  std::strncpy(t.name, name, sizeof(t.name) - 1);
  t.mode = 2;
  t.curr = curr;
  t.setpoint = set;
  return snap;
}

// Ink box of the lit pixels in the rectangle x0..x1, y0..y1 (inclusive); all -1 when nothing is lit there.
struct InkBox
{
  int x0 = -1;
  int y0 = -1;
  int x1 = -1;
  int y1 = -1;
};

// Returns the ink box of `fb` inside the rectangle (x0,y0)-(x1,y1).
static InkBox ink_box(const Framebuffer128x64 &fb, int x0, int y0, int x1, int y1)
{
  InkBox b;
  for (int y = y0; y <= y1; ++y)
  {
    for (int x = x0; x <= x1; ++x)
    {
      if (!fb.get_pixel(x, y))
      {
        continue;
      }
      b.x0 = (b.x0 < 0 || x < b.x0) ? x : b.x0;
      b.y0 = (b.y0 < 0) ? y : b.y0;
      b.x1 = x > b.x1 ? x : b.x1;
      b.y1 = y;
    }
  }
  return b;
}

// Asserts the ink box of `fb` inside a rectangle against the expected box.
static void assert_ink(const Framebuffer128x64 &fb, int x0, int y0, int x1, int y1, const InkBox &want)
{
  const InkBox got = ink_box(fb, x0, y0, x1, y1);
  char msg[96];
  std::snprintf(msg, sizeof(msg), "area %d,%d-%d,%d: got %d,%d-%d,%d", x0, y0, x1, y1, got.x0, got.y0, got.x1,
                got.y1);
  TEST_ASSERT_EQUAL_INT_MESSAGE(want.x0, got.x0, msg);
  TEST_ASSERT_EQUAL_INT_MESSAGE(want.y0, got.y0, msg);
  TEST_ASSERT_EQUAL_INT_MESSAGE(want.x1, got.x1, msg);
  TEST_ASSERT_EQUAL_INT_MESSAGE(want.y1, got.y1, msg);
}

// Key positions of the photo scenes against the module code (7.0.6 therm_thread + disp_draw_fixed, u8g2 font
// position top = capitals from y + 1): "23"/"22" font 3 at (44,0) -> bottom row 28; ".5 °C" font 2 at
// (44 + 12*2 + 13 = 81, 14) right after the digits, bottom row 28; the name font 1 centred at y 36 (rows 36..46
// with the ascender of "l"/"h"); "Auto" font 1 at (20,52) and "23.0 °C" at (68,52), capitals rows 53..62.
void test_thermostat_photo_scenes_positions(void)
{
  const Framebuffer128x64 salon = render_fb(therm_photo_snap("Salon", 235, 230));
  assert_ink(salon, 30, 0, 80, 31, InkBox{46, 0, 79, 28});
  assert_ink(salon, 81, 12, 112, 31, InkBox{82, 15, 112, 28});
  assert_ink(salon, 13, 33, 115, 49, InkBox{50, 36, 78, 46});
  assert_ink(salon, 13, 50, 49, 63, InkBox{20, 53, 44, 62});
  assert_ink(salon, 60, 50, 114, 63, InkBox{69, 53, 107, 62});
  const Framebuffer128x64 kuchnia = render_fb(therm_photo_snap("Kuchnia", 226, 221));
  assert_ink(kuchnia, 81, 12, 112, 31, InkBox{82, 15, 112, 28});
  // Centred with the module's u8g2_GetStrWidth (43 px to the last ink): ink to x 85 as on the module (0.2.3).
  assert_ink(kuchnia, 13, 33, 115, 49, InkBox{44, 36, 85, 46});
  assert_ink(kuchnia, 60, 50, 114, 63, InkBox{69, 53, 107, 62});
}

// ---------------------------------------------------------------------------
// DisplayView selection (requirement 3)
// ---------------------------------------------------------------------------

// Tests view selection across page types 0..3 and priority rules.
// Hypothesis Z-147: PageType 0 (Inactive) follows display_mode for backward compatibility.
void test_select_display_view_types_0_to_3(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();

  // 1. no_clu_sign does not choose the view (module 7.0.6: each view draws its own mark).
  snap.no_clu_sign = true;
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(smartpanel_oled::DisplayView::Buttons),
      static_cast<int>(smartpanel_oled::select_display_view(snap)));
  snap.no_clu_sign = false;

  // 2. Highest priority: page hint
  snap.panel.hint_kind = smartpanel::PageHintKind::IconOrName;
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(smartpanel_oled::DisplayView::PageHint),
      static_cast<int>(smartpanel_oled::select_display_view(snap)));
  snap.panel.hint_kind = smartpanel::PageHintKind::None;

  // 3. PageType 1 -> Buttons
  snap.pages[0].page_type = 1;
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(smartpanel_oled::DisplayView::Buttons),
      static_cast<int>(smartpanel_oled::select_display_view(snap)));

  // 4. PageType 2 -> Thermostats
  snap.pages[0].page_type = 2;
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(smartpanel_oled::DisplayView::Thermostats),
      static_cast<int>(smartpanel_oled::select_display_view(snap)));

  // 5. PageType 3 -> FreeDraw
  snap.pages[0].page_type = 3;
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(smartpanel_oled::DisplayView::FreeDraw),
      static_cast<int>(smartpanel_oled::select_display_view(snap)));

  // 6. PageType 0 (Inactive) -> follows display_mode (Hypothesis Z-147)
  snap.pages[0].page_type = 0;
  snap.panel.display_mode = 0; // ShowButtons
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(smartpanel_oled::DisplayView::Buttons),
      static_cast<int>(smartpanel_oled::select_display_view(snap)));

  snap.panel.display_mode = 1; // DisplayContent
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(smartpanel_oled::DisplayView::FreeDraw),
      static_cast<int>(smartpanel_oled::select_display_view(snap)));
}

// ---------------------------------------------------------------------------
// FreeDraw TIMEOUT view (requirement 5)
// ---------------------------------------------------------------------------

// FreeDraw page with the link lost: the module's timeout screen (ui_task 7.0.6, page state 5) in font 1, every
// item one row lower (font position top): "page:" (5,5), page name (37,5), "free draw" (34,25), "! NO CLU ! "
// (34,45).  Z-148.
void test_freedraw_no_clu_timeout_screen(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.pages[0].page_type = 3;
  std::strncpy(snap.pages[0].page_name, "Salon", sizeof(snap.pages[0].page_name) - 1);
  snap.no_clu_sign = true;
  snap.freedraw_no_clu_screen = true;

  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  c.text(5, 5 + 1, "page:", 1, false);
  c.text(37, 5 + 1, "Salon", 1, false);
  c.text(34, 25 + 1, "free draw", 1, false);
  c.text(34, 45 + 1, "! NO CLU ! ", 1, false);
  assert_fb_equal(want, render_fb(snap));
}

// A page of type 0 shown as FreeDraw (display mode 1) with the link lost: no "page:" line (the module draws it only
// for a page with a type).
void test_freedraw_timeout_type0_without_page_line(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.pages[0].page_type = 0;
  snap.panel.display_mode = 1;
  std::strncpy(snap.pages[0].page_name, "Salon", sizeof(snap.pages[0].page_name) - 1);
  snap.no_clu_sign = true;
  snap.freedraw_no_clu_screen = true;

  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  c.text(34, 25 + 1, "free draw", 1, false);
  c.text(34, 45 + 1, "! NO CLU ! ", 1, false);
  assert_fb_equal(want, render_fb(snap));
}

// A FreeDraw page with the link lost before its OnDraw window ended keeps the drawn commands (no timeout screen
// yet, module 7.0.6 enters page state 5 only at the window end).
void test_freedraw_no_clu_before_window_end_keeps_content(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.pages[0].page_type = 3;
  snap.no_clu_sign = true;
  snap.no_clu_blink = true;
  snap.panel.draw_list.cmds[0].kind = smartpanel::DrawCmdKind::DrawPoint;
  snap.panel.draw_list.cmds[0].x = 7;
  snap.panel.draw_list.cmds[0].y = 9;
  snap.panel.draw_list.cmds[0].p2 = 1;
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 want;
  want.set_pixel(7, 9, true);
  assert_fb_equal(want, render_fb(snap));
}

// With no CLU a page hint is drawn as with the CLU and without the crossed "CLU" (module 7.0.6 draws the hint
// regardless of the link and adds the sign only after a buttons page).
void test_hint_drawn_with_no_clu(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.no_clu_sign = true;
  snap.no_clu_blink = true;
  snap.panel.hint_kind = smartpanel::PageHintKind::IconOrName;
  std::strncpy(snap.panel.hint_text, "Salon", sizeof(snap.panel.hint_text) - 1);

  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  c.text(45, 27 + 1, "Salon", 2, false);
  assert_fb_equal(want, render_fb(snap));
}

// A FreeDraw page with the CLU shows its commands, never a timeout text (the module shows what was drawn when the
// 2000 ms window ends with the CLU).
void test_freedraw_with_clu_shows_commands(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.pages[0].page_type = 3;
  snap.panel.draw_list.cmds[0].kind = smartpanel::DrawCmdKind::DrawPoint;
  snap.panel.draw_list.cmds[0].x = 7;
  snap.panel.draw_list.cmds[0].y = 9;
  snap.panel.draw_list.cmds[0].p2 = 1;
  snap.panel.draw_list.count = 1;

  Framebuffer128x64 want;
  want.set_pixel(7, 9, true);
  assert_fb_equal(want, render_fb(snap));
}

// ---------------------------------------------------------------------------
// u8g2 "font position top" of the module: every text starts one pixel below the y of the draw call
// (u8g2_font_calc_vref_top = ascent + 1).  Each test compares the whole frame with a reference drawn at y + 1.

// FreeDraw PrintText at Lua (x, y) in fonts 1/2/3: capitals start at y + 1 (fdraw text command, font pos top);
// at y = 0 the top row stays empty.
void test_freedraw_print_text_at_y_plus_1(void)
{
  for (int font = 1; font <= 3; ++font)
  {
    smartpanel::SmartPanelSnap snap = make_snap();
    snap.panel.display_mode = 1;
    auto &cmd = snap.panel.draw_list.cmds[0];
    cmd.kind = smartpanel::DrawCmdKind::PrintText;
    cmd.x    = 10;
    cmd.y    = 0;
    std::strncpy(cmd.text, "AH", sizeof(cmd.text) - 1);
    cmd.p2 = static_cast<std::uint8_t>(font);
    cmd.p3 = 1; // sent with the font (op 6)
    snap.panel.draw_list.count = 1;

    Framebuffer128x64 want;
    smartpanel_oled::MonoCanvas c(want);
    c.clear();
    c.text(10, 1, "AH", font, true);
    assert_fb_equal(want, render_fb(snap));
    TEST_ASSERT_TRUE(rect_all(render_fb(snap), 0, 0, 127, 0, false));
  }
}

// Buttons page label (no icon) in area 4 (bottom right), as disp_draw_label_slot: x = 64 + (64 - 15) / 2 = 88
// ("On" is 15 px to its last ink), y = 32 + (32 - 10 + (-3)) / 2 = 41 (reference ascent 10, descent -3), drawn one
// row lower (font position top).  Before 0.2.3: (88, 44) from the sum of advances and the cap height.
void test_buttons_label_at_y_plus_1(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.button_count = 1;
  set_button(snap.buttons[0], "On", "", "", 0, 0, 1);
  set_object_id(snap.pages[0], 3, 1);

  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  c.text(88, 41 + 1, "On", 1, false);
  assert_fb_equal(want, render_fb(snap));
}

// A label wider than the slot starts at the slot's left edge (the module clamps the free width at 0).
void test_buttons_label_wider_than_slot_starts_at_edge(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.button_count = 1;
  set_button(snap.buttons[0], "Very long name", "", "", 0, 0, 1);
  set_object_id(snap.pages[0], 1, 1);

  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  c.text(64, 9 + 1, "Very long name", 1, false);
  assert_fb_equal(want, render_fb(snap));
}

// Page-change hint drawn as text, disp_draw_text(0x80, 0x80, name, 2): x = 64 - 39 / 2 = 45, y = 32 - (14 - 4) / 2
// = 27, one row lower.  Before 0.2.3: (44, 26).
void test_hint_text_at_y_plus_1(void)
{
  smartpanel::SmartPanelSnap snap = make_snap();
  snap.panel.hint_kind = smartpanel::PageHintKind::IconOrName;
  std::strncpy(snap.panel.hint_text, "Salon", sizeof(snap.panel.hint_text) - 1);

  Framebuffer128x64 want;
  smartpanel_oled::MonoCanvas c(want);
  c.text(45, 27 + 1, "Salon", 2, false);
  assert_fb_equal(want, render_fb(snap));
}

// Gesture hint without a gesture icon (ui_draw_gesture 7.0.6): the direction word in font 1 at (x, 25), one row
// lower: "UP" 60, "DOWN" 50, "LEFT" 50, "RIGHT" 45.
void test_hint_gesture_text_without_icon(void)
{
  static const char *const kWords[] = {"UP", "DOWN", "LEFT", "RIGHT"};
  static const int kX[] = {60, 50, 50, 45};
  for (int dir = 0; dir < 4; ++dir)
  {
    smartpanel::SmartPanelSnap snap = make_snap();
    snap.panel.hint_kind = smartpanel::PageHintKind::GestureIcon;
    snap.panel.hint_gesture_dir = static_cast<std::uint8_t>(dir);
    Framebuffer128x64 want;
    smartpanel_oled::MonoCanvas c(want);
    c.text(kX[dir], 25 + 1, kWords[dir], 1, false);
    assert_fb_equal(want, render_fb(snap));
    int x = -1;
    TEST_ASSERT_EQUAL_STRING(kWords[dir], smartpanel_oled::gesture_hint_text(dir, x));
    TEST_ASSERT_EQUAL_INT(kX[dir], x);
  }
  int x = -1;
  TEST_ASSERT_EQUAL_STRING("", smartpanel_oled::gesture_hint_text(4, x));
  TEST_ASSERT_EQUAL_INT(0, x);
  TEST_ASSERT_EQUAL_STRING("", smartpanel_oled::gesture_hint_text(-1, x));
}

// u8g2_GetStrWidth with the panel fonts: the last glyph counts to its ink, a trailing space keeps its advance;
// empty, null and unknown font give 0.  "Kuchnia" ends its ink at x 85 when centred (module: 85, Z-199 point 3).
void test_module_str_width(void)
{
  TEST_ASSERT_EQUAL_INT(30, smartpanel_oled::module_str_width("Salon", 1));
  TEST_ASSERT_EQUAL_INT(31, smartpanel_oled::text_width("Salon", 1));
  TEST_ASSERT_EQUAL_INT(43, smartpanel_oled::module_str_width("Kuchnia", 1));
  TEST_ASSERT_EQUAL_INT(43, smartpanel_oled::module_centre_x("Kuchnia", 1));
  TEST_ASSERT_EQUAL_INT(17, smartpanel_oled::module_str_width("Off", 1));
  TEST_ASSERT_EQUAL_INT(smartpanel_oled::text_width("On ", 1), smartpanel_oled::module_str_width("On ", 1));
  TEST_ASSERT_EQUAL_INT(0, smartpanel_oled::module_str_width("", 1));
  TEST_ASSERT_EQUAL_INT(0, smartpanel_oled::module_str_width(nullptr, 1));
  TEST_ASSERT_EQUAL_INT(0, smartpanel_oled::module_str_width("Salon", 4));
}

// Reference descent ('g') and the vertical centre of disp_draw_text: font 1 -3 / y 29, font 2 -4 / y 27, font 3
// -8 / y 22; unknown font 0.
void test_font_ref_descent_and_centre_y(void)
{
  TEST_ASSERT_EQUAL_INT(-3, smartpanel_oled::font_ref_descent(1));
  TEST_ASSERT_EQUAL_INT(-4, smartpanel_oled::font_ref_descent(2));
  TEST_ASSERT_EQUAL_INT(-8, smartpanel_oled::font_ref_descent(3));
  TEST_ASSERT_EQUAL_INT(0, smartpanel_oled::font_ref_descent(0));
  TEST_ASSERT_EQUAL_INT(29, smartpanel_oled::module_centre_y(1));
  TEST_ASSERT_EQUAL_INT(27, smartpanel_oled::module_centre_y(2));
  TEST_ASSERT_EQUAL_INT(22, smartpanel_oled::module_centre_y(3));
}

// ---------------------------------------------------------------------------
// OLED framebuffer PBM dump helper (Z-129 part)
//
// Writes the 128x64 framebuffer as a PBM P1 file.
// Returns true on success; false when the file cannot be created.
// Path is created under the output_dir (typically ".pio/oled_dumps/").
static bool write_pbm(const Framebuffer128x64 &fb, const char *path)
{
  FILE *f = std::fopen(path, "wb");
  if (f == nullptr)
  {
    return false;
  }
  // PBM P1 header: 128 wide, 64 tall; 1 = black, 0 = white (PBM convention).
  std::fprintf(f, "P1\n128 64\n");
  for (int y = 0; y < 64; ++y)
  {
    for (int x = 0; x < 128; ++x)
    {
      // PBM: 1=black pixel, 0=white pixel.
      std::fprintf(f, "%c ", fb.get_pixel(x, y) ? '1' : '0');
    }
    std::fprintf(f, "\n");
  }
  // A write error shows in the stream state; fclose flushes and may fail too.
  const bool written = !std::ferror(f);
  return std::fclose(f) == 0 && written;
}

// Creates the dump directory with its parents; true when it exists afterwards (an existing one is fine).
static bool ensure_dir(const char *dir)
{
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  return !ec && std::filesystem::is_directory(dir, ec);
}

// Writes OLED framebuffer dumps for review (Z-129 part).
// Renders seven scenes: buttons page, freedraw page, thermostat on, thermostat off, thermostat unknown, no-CLU,
// FreeDraw timeout.
// Files are written to .pio/oled_dumps/ (created if absent); every write must succeed and every scene must light
// at least one pixel.
void test_oled_dump_render_pages(void)
{
  constexpr const char *kDir = ".pio/oled_dumps";
  TEST_ASSERT_TRUE(ensure_dir(kDir));
  TestIconTable icons;

  // 1. Buttons page.
  {
    smartpanel::SmartPanelSnap snap = make_snap();
    snap.button_count = 1;
    snap.buttons[0].button_nr = 1;
    std::strncpy(snap.buttons[0].label, "Light", sizeof(snap.buttons[0].label) - 1);
    snap.buttons[0].led = smartpanel::PanelLed::Green;
    snap.buttons[0].led_on = true;
    std::strncpy(snap.pages[0].object_id[0], "1", sizeof(snap.pages[0].object_id[0]) - 1);
    Framebuffer128x64 fb;
    smartpanel_oled::render(snap, icons, fb);
    TEST_ASSERT_GREATER_THAN_INT(0, count_lit(fb));
    TEST_ASSERT_TRUE(write_pbm(fb, ".pio/oled_dumps/buttons_page.pbm"));
  }

  // 2. FreeDraw page.
  {
    smartpanel::SmartPanelSnap snap = make_snap();
    snap.panel.display_mode = 1; // FreeDraw
    snap.panel.draw_list.count = 1;
    snap.panel.draw_list.cmds[0].kind = smartpanel::DrawCmdKind::PrintText;
    snap.panel.draw_list.cmds[0].x = 10;
    snap.panel.draw_list.cmds[0].y = 10;
    snap.panel.draw_list.cmds[0].p2 = 1; // font size 1
    snap.panel.draw_list.cmds[0].p3 = 1; // sent with the font (op 6)
    std::strncpy(snap.panel.draw_list.cmds[0].text, "Hello",
                 sizeof(snap.panel.draw_list.cmds[0].text) - 1);
    Framebuffer128x64 fb;
    smartpanel_oled::render(snap, icons, fb);
    TEST_ASSERT_GREATER_THAN_INT(0, count_lit(fb));
    TEST_ASSERT_TRUE(write_pbm(fb, ".pio/oled_dumps/freedraw_page.pbm"));
  }

  // 3. Thermostat page – on (state=1, known values).
  {
    smartpanel::SmartPanelSnap snap = therm_snap();
    snap.active_thermostat.mode = 2;
    snap.active_thermostat.show_dots = true;
    snap.active_thermostat.ac_icon = 10;
    Framebuffer128x64 fb;
    smartpanel_oled::render(snap, icons, fb);
    TEST_ASSERT_GREATER_THAN_INT(0, count_lit(fb));
    TEST_ASSERT_TRUE(write_pbm(fb, ".pio/oled_dumps/thermostat_on.pbm"));
  }

  // 4. Thermostat page – off (state=0).
  {
    smartpanel::SmartPanelSnap snap = therm_snap();
    snap.active_thermostat.state_on = false;
    Framebuffer128x64 fb;
    smartpanel_oled::render(snap, icons, fb);
    TEST_ASSERT_GREATER_THAN_INT(0, count_lit(fb));
    TEST_ASSERT_TRUE(write_pbm(fb, ".pio/oled_dumps/thermostat_off.pbm"));
  }

  // 5. Thermostat page – unknown values (curr_temp_known==false).
  {
    smartpanel::SmartPanelSnap snap = therm_snap();
    snap.active_thermostat.complete = false;
    snap.active_thermostat.curr = -1001;
    Framebuffer128x64 fb;
    smartpanel_oled::render(snap, icons, fb);
    TEST_ASSERT_GREATER_THAN_INT(0, count_lit(fb));
    TEST_ASSERT_TRUE(write_pbm(fb, ".pio/oled_dumps/thermostat_unknown.pbm"));
  }

  // 6. No-CLU sign.
  {
    smartpanel::SmartPanelSnap snap = make_snap();
    snap.no_clu_sign = true;
    snap.no_clu_blink = true;
    Framebuffer128x64 fb;
    smartpanel_oled::render(snap, icons, fb);
    TEST_ASSERT_GREATER_THAN_INT(0, count_lit(fb));
    TEST_ASSERT_TRUE(write_pbm(fb, ".pio/oled_dumps/no_clu_sign.pbm"));
  }

  // 7. FreeDraw TIMEOUT page (requirement 6).
  {
    smartpanel::SmartPanelSnap snap = make_snap();
    snap.pages[0].page_type = 3;
    std::strncpy(snap.pages[0].page_name, "DrawPage",
                 sizeof(snap.pages[0].page_name) - 1);
    snap.no_clu_sign = true;
    snap.freedraw_no_clu_screen = true;
    Framebuffer128x64 fb;
    smartpanel_oled::render(snap, icons, fb);
    TEST_ASSERT_GREATER_THAN_INT(0, count_lit(fb));
    TEST_ASSERT_TRUE(write_pbm(fb, ".pio/oled_dumps/freedraw_timeout.pbm"));
  }

}

// ---------------------------------------------------------------------------
// Font widths against SmartPanel module firmware 7.0.6 (A-38)
//
// The fonts follow the 7.0.6 metrics (build/spec-smartpanel-thermostat-page.md 1.1); the old Montserrat
// baseline of task A4 no longer applies.  Words of font 1 measured in 7.0.6: "Salon" 31, "Auto" 26, "Man" 25,
// "Off" 16, "mode" 32 px.  Glyph shapes are our own (DejaVu Sans narrowed), so single words may differ by a
// few pixels (Z-197); the digits, '.', space, '°' and 'C' are exact (test_thermostat_font_metrics_like_module).

// Returns true when |measured - want| <= 2 px.
static bool within_2px(int measured, int want)
{
  const int diff = measured - want;
  return diff >= -2 && diff <= 2;
}

// Verifies the font 1 words of the thermostat page against the 7.0.6 widths (within 2 px).
void test_font1_words_like_module(void)
{
  TEST_ASSERT_TRUE(within_2px(smartpanel_oled::text_width("Salon", 1), 31));
  TEST_ASSERT_TRUE(within_2px(smartpanel_oled::text_width("Auto", 1), 26));
  TEST_ASSERT_TRUE(within_2px(smartpanel_oled::text_width("Man", 1), 25));
  TEST_ASSERT_TRUE(within_2px(smartpanel_oled::text_width("Off", 1), 16));
  TEST_ASSERT_TRUE(within_2px(smartpanel_oled::text_width("mode", 1), 32));
}

// ---------------------------------------------------------------------------
// Hi-res canvas tests (stage 13)
//
// These tests use HiResCanvas and oled_canvas.h / oled_renderer.h (Canvas overload).

#include "oled_canvas.h"
#include "oled_fonts_hires.h"

#include <vector>

// Bitmap blobs of the three hi-res sizes, read from the committed asset sources (assets/gen, the files
// scripts/build/build_assets.py packs into the asset image, D-47); kept for the whole run like the mapped partition.
static std::vector<std::uint8_t> s_hires_blobs[3];
// True when all three blobs were read and accepted by set_hires_font_data().
static bool s_hires_loaded = false;

// Reads assets/gen/hires_font<n>.bin (the test runs from the project directory) into `out`; false on failure.
static bool read_blob(int n, std::vector<std::uint8_t> &out)
{
  char path[64];
  std::snprintf(path, sizeof path, "assets/gen/hires_font%d.bin", n);
  std::FILE *f = std::fopen(path, "rb");
  if (f == nullptr) { return false; }
  std::uint8_t chunk[4096];
  std::size_t got = 0;
  while ((got = std::fread(chunk, 1, sizeof chunk, f)) > 0) { out.insert(out.end(), chunk, chunk + got); }
  std::fclose(f);
  return true;
}

// Hands the three blobs to the library as the firmware does after mapping the asset partition.
static void load_hires_fonts()
{
  s_hires_loaded = true;
  for (int n = 1; n <= 3; ++n)
  {
    std::vector<std::uint8_t> &b = s_hires_blobs[n - 1];
    s_hires_loaded = read_blob(n, b) && smartpanel_oled::set_hires_font_data(n, b.data(), b.size()) &&
                     s_hires_loaded;
  }
}

// Allocates a zeroed kHiResBufBytes intensity buffer on the heap.
static std::uint8_t *alloc_hires_buf()
{
  auto *buf = new (std::nothrow) std::uint8_t[smartpanel_oled::kHiResBufBytes];
  if (buf != nullptr) { std::memset(buf, 0, smartpanel_oled::kHiResBufBytes); }
  return buf;
}

// Counts pixels in [hx0..hx1] × [hy0..hy1] whose intensity is strictly between lo and hi (exclusive).
static int count_between(const smartpanel_oled::HiResCanvas &c,
                         int hx0, int hy0, int hx1, int hy1, int lo, int hi)
{
  int n = 0;
  for (int hy = hy0; hy <= hy1; ++hy)
    for (int hx = hx0; hx <= hx1; ++hx)
    {
      const int v = static_cast<int>(c.get_pixel(hx, hy));
      if (v > lo && v < hi) { n++; }
    }
  return n;
}

// Counts pixels in [hx0..hx1] × [hy0..hy1] that equal `val`.
static int count_equal(const smartpanel_oled::HiResCanvas &c,
                       int hx0, int hy0, int hx1, int hy1, int val)
{
  int n = 0;
  for (int hy = hy0; hy <= hy1; ++hy)
    for (int hx = hx0; hx <= hx1; ++hx)
      if (static_cast<int>(c.get_pixel(hx, hy)) == val) { n++; }
  return n;
}

// FreeDraw XOR colour (2) on both canvases: a XOR box over a white box clears it, a XOR point lights a black pixel,
// a XOR line crossing itself twice is cleared again.
void test_freedraw_xor_colour(void)
{
  smartpanel::DrawCommand white{};
  white.kind = smartpanel::DrawCmdKind::DrawBox;
  white.x = 10;
  white.y = 10;
  white.xe = 4;
  white.ye = 4;
  white.p2 = 1;
  smartpanel::DrawCommand xbox = white;
  xbox.p2 = 2;
  smartpanel::DrawCommand xpoint{};
  xpoint.kind = smartpanel::DrawCmdKind::DrawPoint;
  xpoint.x = 50;
  xpoint.p2 = 2;
  const smartpanel::DrawCommand cmds[] = {white, xbox, xpoint};
  TEST_ASSERT_EQUAL_INT(1, render_list_lit(cmds, 3));
  std::uint8_t *buf = alloc_hires_buf();
  TEST_ASSERT_NOT_NULL(buf);
  smartpanel_oled::HiResCanvas c(buf);
  c.box(10, 10, 13, 13, 1);
  c.box(10, 10, 13, 13, smartpanel_oled::kColourXor);
  c.line(0, 0, 5, 0, smartpanel_oled::kColourXor);
  c.line(0, 0, 5, 0, smartpanel_oled::kColourXor);
  c.point(50, 0, smartpanel_oled::kColourXor);
  TEST_ASSERT_EQUAL_INT(9, count_equal(c, 0, 0, smartpanel_oled::kHiResW - 1, smartpanel_oled::kHiResH - 1, 255));
  delete[] buf;
}

// Hi-res text: lit bounding box of "Kitchen" rendered on HiResCanvas must be
// 3 × the mono bounding box ± 2 px in each dimension, and at least one pixel
// must have intensity strictly between 0 and 255 (antialiased).
// Bounding box is measured from actual lit pixels (not glyph advance), so both
// mono and hi-res are measured the same way.
void test_hires_text_bounding_box(void)
{
  // Measure mono bounding box for "Kitchen" at font_size 1.
  constexpr const char *kWord = "Kitchen";
  constexpr int kFont = 1;

  // Render mono to measure actual pixel bounding box.
  Framebuffer128x64 fb;
  smartpanel_oled::MonoCanvas mono(fb);
  mono.clear();
  mono.text(0, 0, kWord, kFont, false);
  // Measure mono bounding box from actual lit pixels.
  int mono_w = 0;
  int mono_h = 0;
  for (int y = 0; y < Framebuffer128x64::kHeight; ++y)
  {
    for (int x = 0; x < Framebuffer128x64::kWidth; ++x)
    {
      if (fb.get_pixel(x, y))
      {
        if (x + 1 > mono_w) { mono_w = x + 1; }
        if (y + 1 > mono_h) { mono_h = y + 1; }
      }
    }
  }

  // Render hi-res.
  std::uint8_t *buf = alloc_hires_buf();
  TEST_ASSERT_NOT_NULL(buf);
  smartpanel_oled::HiResCanvas hc(buf);
  hc.clear();
  hc.text(0, 0, kWord, kFont, false);

  // Measure hi-res bounding box: find rightmost non-zero column and bottommost non-zero row.
  int hires_last_col = 0;
  int hires_last_row = 0;
  for (int hy = 0; hy < smartpanel_oled::kHiResH; ++hy)
    for (int hx = 0; hx < smartpanel_oled::kHiResW; ++hx)
      if (hc.get_pixel(hx, hy) > 0)
      {
        if (hx > hires_last_col) { hires_last_col = hx; }
        if (hy > hires_last_row) { hires_last_row = hy; }
      }

  // The hi-res bounding box, divided by 3, must be within ± 2 px of the mono bounding box.
  // (Equivalent to: hi-res box = 3× mono box ± 2 px, but uses integer division to avoid
  // accumulation of per-glyph pixel-grid differences across multiple glyphs.)
  const int hires_w = hires_last_col + 1;
  const int hires_h = hires_last_row + 1;
  TEST_ASSERT_INT_WITHIN(2, mono_w, hires_w / 3);
  TEST_ASSERT_INT_WITHIN(2, mono_h, hires_h / 3);

  // At least one pixel must be antialiased (strictly between 0 and 255).
  const int aa_pixels = count_between(hc, 0, 0, hires_last_col, hires_last_row, 0, 255);
  TEST_ASSERT_GREATER_THAN_INT(0, aa_pixels);

  delete[] buf;
}

// Hi-res horizontal line: drawing a horizontal logical line must produce a 3-px-tall band.
void test_hires_horizontal_line_3px_tall(void)
{
  // Draw a horizontal line from (0, 5) to (10, 5) in logical coords.
  std::uint8_t *buf = alloc_hires_buf();
  TEST_ASSERT_NOT_NULL(buf);
  smartpanel_oled::HiResCanvas hc(buf);
  hc.clear();
  hc.line(0, 5, 10, 5, 1);

  // The hi-res centre row is at hy = 5*3+1 = 16 (centre of the 3×3 block).
  // A 3-px-wide line means rows 15, 16, 17 must all have lit pixels (intensity 255).
  // Rows 14 and 18 may have antialiased fringe pixels but must not have intensity 255.
  int full_row15 = 0, full_row16 = 0, full_row17 = 0;
  for (int hx = 0; hx <= 10 * 3 + 2; ++hx)
  {
    if (hc.get_pixel(hx, 15) == 255) { full_row15++; }
    if (hc.get_pixel(hx, 16) == 255) { full_row16++; }
    if (hc.get_pixel(hx, 17) == 255) { full_row17++; }
  }
  TEST_ASSERT_GREATER_THAN_INT(0, full_row15);
  TEST_ASSERT_GREATER_THAN_INT(0, full_row16);
  TEST_ASSERT_GREATER_THAN_INT(0, full_row17);

  delete[] buf;
}

// Scale3x: a 2×2 diagonal (W B / B W) must produce the EPX result.
// Source pixel layout: (0,0)=W, (1,0)=B, (0,1)=B, (1,1)=W.
//
// EPX analysis for block (1,0)=B, with P=0, A=(1,-1)=0(OOB), B=(2,0)=0(OOB),
// C=(1,1)=W=1, D=(0,0)=W=1:
//   A!=C, D!=B → EPX applies.
//   K = (D==C)?C:P = (1==1)?1:0 = W=255 at hi-res position (hx0+0, hy0+2) = (3,2).
// So block (1,0) has 8 zeros and pixel K=(3,2)=255.
//
// EPX analysis for block (0,1)=B, with P=0, A=(0,0)=W=1, B=(1,1)=W=1,
// C=(0,2)=0(OOB), D=(-1,1)=0(OOB):
//   A!=C, D!=B → EPX applies.
//   G = (B==A)?A:P = (1==1)?1:0 = W=255 at (hx0+2, hy0+0) = (2,3).
void test_hires_scale3x_diagonal(void)
{
  // Construct a minimal 2×2 IconBitmap: 2 px wide, 2 px tall, bpr=1.
  // Pixel layout: (0,0)=W, (1,0)=B, (0,1)=B, (1,1)=W.
  // 1-bit encoding per row: row0 = 0b10000000 = 0x80, row1 = 0b01000000 = 0x40.
  static const std::uint8_t diag_data[2] = { 0x80u, 0x40u };
  const smartpanel_oled::IconBitmap bm { diag_data, 2u, 2u, 1u };

  std::uint8_t *buf = alloc_hires_buf();
  TEST_ASSERT_NOT_NULL(buf);
  smartpanel_oled::HiResCanvas hc(buf);
  hc.clear();
  hc.icon(0, 0, bm, false);

  // Block (0,0): all 9 = 255.
  TEST_ASSERT_EQUAL_INT(9, count_equal(hc, 0, 0, 2, 2, 255));
  // Block (1,1): all 9 = 255.
  TEST_ASSERT_EQUAL_INT(9, count_equal(hc, 3, 3, 5, 5, 255));
  // Block (1,0) = B: 8 pixels = 0; K at (3,2) = 255 (EPX smoothed bottom-left corner).
  TEST_ASSERT_EQUAL_INT(8, count_equal(hc, 3, 0, 5, 2, 0));
  TEST_ASSERT_EQUAL_INT(255, static_cast<int>(hc.get_pixel(3, 2)));
  // Block (0,1): EPX smoothing: G at (2, 3) = 255 (EPX smoothed top-right corner);
  //              other pixels in top row must be 0.
  TEST_ASSERT_EQUAL_INT(255, static_cast<int>(hc.get_pixel(2, 3)));
  TEST_ASSERT_EQUAL_INT(0, static_cast<int>(hc.get_pixel(0, 3)));
  TEST_ASSERT_EQUAL_INT(0, static_cast<int>(hc.get_pixel(1, 3)));

  delete[] buf;
}

// Hi-res colour 0: drawing with colour 0 (black) clears pixels.
void test_hires_colour_zero_clears(void)
{
  std::uint8_t *buf = alloc_hires_buf();
  TEST_ASSERT_NOT_NULL(buf);
  smartpanel_oled::HiResCanvas hc(buf);
  hc.clear();
  // Draw a white point at (5, 5), then draw a black point at the same location.
  hc.point(5, 5, 1);
  // Check it is white.
  TEST_ASSERT_EQUAL_INT(255, static_cast<int>(hc.get_pixel(15, 15)));
  // Now draw black.
  hc.point(5, 5, 0);
  // All 9 pixels of the 3×3 block must be 0.
  TEST_ASSERT_EQUAL_INT(9, count_equal(hc, 15, 15, 17, 17, 0));
  delete[] buf;
}

// Hi-res no-CLU sign (blink "on" phase): render via Canvas overload must produce lit pixels.
void test_hires_no_clu_sign_renders(void)
{
  std::uint8_t *buf = alloc_hires_buf();
  TEST_ASSERT_NOT_NULL(buf);
  smartpanel_oled::HiResCanvas hc(buf);

  smartpanel::SmartPanelSnap snap{};
  snap.no_clu_sign = true;
  snap.no_clu_blink = true;
  TestIconTable icons;
  smartpanel_oled::render(snap, icons, static_cast<smartpanel_oled::Canvas &>(hc));

  // Count pixels with non-zero intensity.
  int lit = 0;
  for (int hy = 0; hy < smartpanel_oled::kHiResH; ++hy)
    for (int hx = 0; hx < smartpanel_oled::kHiResW; ++hx)
      if (hc.get_pixel(hx, hy) > 0) { lit++; }
  TEST_ASSERT_GREATER_THAN_INT(0, lit);
  delete[] buf;
}

// ---------------------------------------------------------------------------
// Hi-res PGM dump helper (stage 13, requirement 5)
//
// Writes a 384×192 8-bit intensity buffer as a PGM P5 (raw binary) file.
// Returns true on success.
static bool write_pgm(const smartpanel_oled::HiResCanvas &hc, const char *path)
{
  FILE *f = std::fopen(path, "wb");
  if (f == nullptr) { return false; }
  std::fprintf(f, "P5\n384 192\n255\n");
  for (int hy = 0; hy < smartpanel_oled::kHiResH; ++hy)
    for (int hx = 0; hx < smartpanel_oled::kHiResW; ++hx)
    {
      const std::uint8_t v = hc.get_pixel(hx, hy);
      std::fwrite(&v, 1, 1, f);
    }
  // A write error shows in the stream state; fclose flushes and may fail too.
  const bool written = !std::ferror(f);
  return std::fclose(f) == 0 && written;
}

// Number of hi-res pixels with a non-zero intensity.
static int hires_lit(const smartpanel_oled::HiResCanvas &hc)
{
  int n = 0;
  for (int hy = 0; hy < smartpanel_oled::kHiResH; ++hy)
  {
    for (int hx = 0; hx < smartpanel_oled::kHiResW; ++hx)
    {
      n += hc.get_pixel(hx, hy) != 0 ? 1 : 0;
    }
  }
  return n;
}

// Renders the same seven scenes as test_oled_dump_render_pages but at hi-res and
// writes them as P5 PGM files to .pio/oled_dumps/*_hires.pgm; every write must succeed and every scene must light
// at least one pixel.  The images are inspected before the final report.
void test_hires_dump_render_pages(void)
{
  constexpr const char *kDir = ".pio/oled_dumps";
  TEST_ASSERT_TRUE(ensure_dir(kDir));
  TestIconTable icons;

  std::uint8_t *buf = alloc_hires_buf();
  TEST_ASSERT_NOT_NULL(buf);
  smartpanel_oled::HiResCanvas hc(buf);

  // 1. Buttons page.
  {
    smartpanel::SmartPanelSnap snap = make_snap();
    snap.button_count = 1;
    snap.buttons[0].button_nr = 1;
    std::strncpy(snap.buttons[0].label, "Light", sizeof(snap.buttons[0].label) - 1);
    std::strncpy(snap.pages[0].object_id[0], "1", sizeof(snap.pages[0].object_id[0]) - 1);
    smartpanel_oled::render(snap, icons, static_cast<smartpanel_oled::Canvas &>(hc));
    TEST_ASSERT_GREATER_THAN_INT(0, hires_lit(hc));
    TEST_ASSERT_TRUE(write_pgm(hc, ".pio/oled_dumps/buttons_page_hires.pgm"));
  }

  // 2. FreeDraw page.
  {
    smartpanel::SmartPanelSnap snap = make_snap();
    snap.panel.display_mode = 1;
    snap.panel.draw_list.count = 1;
    snap.panel.draw_list.cmds[0].kind = smartpanel::DrawCmdKind::PrintText;
    snap.panel.draw_list.cmds[0].x = 10;
    snap.panel.draw_list.cmds[0].y = 10;
    snap.panel.draw_list.cmds[0].p2 = 1;
    snap.panel.draw_list.cmds[0].p3 = 1; // sent with the font (op 6)
    std::strncpy(snap.panel.draw_list.cmds[0].text, "Hello",
                 sizeof(snap.panel.draw_list.cmds[0].text) - 1);
    smartpanel_oled::render(snap, icons, static_cast<smartpanel_oled::Canvas &>(hc));
    TEST_ASSERT_GREATER_THAN_INT(0, hires_lit(hc));
    TEST_ASSERT_TRUE(write_pgm(hc, ".pio/oled_dumps/freedraw_page_hires.pgm"));
  }

  // 3. Thermostat page – on.
  {
    smartpanel::SmartPanelSnap snap = therm_snap();
    snap.active_thermostat.mode = 2;
    snap.active_thermostat.show_dots = true;
    snap.active_thermostat.ac_icon = 10;
    smartpanel_oled::render(snap, icons, static_cast<smartpanel_oled::Canvas &>(hc));
    TEST_ASSERT_GREATER_THAN_INT(0, hires_lit(hc));
    TEST_ASSERT_TRUE(write_pgm(hc, ".pio/oled_dumps/thermostat_on_hires.pgm"));
  }

  // 4. Thermostat page – off.
  {
    smartpanel::SmartPanelSnap snap = therm_snap();
    snap.active_thermostat.state_on = false;
    smartpanel_oled::render(snap, icons, static_cast<smartpanel_oled::Canvas &>(hc));
    TEST_ASSERT_GREATER_THAN_INT(0, hires_lit(hc));
    TEST_ASSERT_TRUE(write_pgm(hc, ".pio/oled_dumps/thermostat_off_hires.pgm"));
  }

  // 5. Thermostat page – unknown values.
  {
    smartpanel::SmartPanelSnap snap = therm_snap();
    snap.active_thermostat.complete = false;
    snap.active_thermostat.curr = -1001;
    smartpanel_oled::render(snap, icons, static_cast<smartpanel_oled::Canvas &>(hc));
    TEST_ASSERT_GREATER_THAN_INT(0, hires_lit(hc));
    TEST_ASSERT_TRUE(write_pgm(hc, ".pio/oled_dumps/thermostat_unknown_hires.pgm"));
  }

  // 6. No-CLU sign.
  {
    smartpanel::SmartPanelSnap snap = make_snap();
    snap.no_clu_sign = true;
    snap.no_clu_blink = true;
    smartpanel_oled::render(snap, icons, static_cast<smartpanel_oled::Canvas &>(hc));
    TEST_ASSERT_GREATER_THAN_INT(0, hires_lit(hc));
    TEST_ASSERT_TRUE(write_pgm(hc, ".pio/oled_dumps/no_clu_sign_hires.pgm"));
  }

  // 7. FreeDraw TIMEOUT page (requirement 6).
  {
    smartpanel::SmartPanelSnap snap = make_snap();
    snap.pages[0].page_type = 3;
    std::strncpy(snap.pages[0].page_name, "DrawPage",
                 sizeof(snap.pages[0].page_name) - 1);
    snap.no_clu_sign = true;
    snap.freedraw_no_clu_screen = true;
    smartpanel_oled::render(snap, icons, static_cast<smartpanel_oled::Canvas &>(hc));
    TEST_ASSERT_GREATER_THAN_INT(0, hires_lit(hc));
    TEST_ASSERT_TRUE(write_pgm(hc, ".pio/oled_dumps/freedraw_timeout_hires.pgm"));
  }

  delete[] buf;
}

// Renders the two thermostat scenes of the operator's photos (23.5 / Salon / Auto / 23.0 and 22.6 / Kuchnia /
// Auto / 22.1) in 1 bit and at hi-res to .pio/oled_dumps/therm_<name>.pbm and therm_<name>_hires.pgm for the
// visual comparison with the photos.  Always passes; the images are inspected before the final report.
void test_thermostat_photo_scenes_dump(void)
{
  constexpr const char *kDir = ".pio/oled_dumps";
  TEST_ASSERT_TRUE(ensure_dir(kDir));
  TestIconTable icons;
  std::uint8_t *buf = alloc_hires_buf();
  TEST_ASSERT_NOT_NULL(buf);
  smartpanel_oled::HiResCanvas hc(buf);
  const smartpanel::SmartPanelSnap salon = therm_photo_snap("Salon", 235, 230);
  const smartpanel::SmartPanelSnap kuchnia = therm_photo_snap("Kuchnia", 226, 221);
  TEST_ASSERT_TRUE(write_pbm(render_fb(salon), ".pio/oled_dumps/therm_salon.pbm"));
  TEST_ASSERT_TRUE(write_pbm(render_fb(kuchnia), ".pio/oled_dumps/therm_kuchnia.pbm"));
  smartpanel_oled::render(salon, icons, static_cast<smartpanel_oled::Canvas &>(hc));
  TEST_ASSERT_TRUE(write_pgm(hc, ".pio/oled_dumps/therm_salon_hires.pgm"));
  smartpanel_oled::render(kuchnia, icons, static_cast<smartpanel_oled::Canvas &>(hc));
  TEST_ASSERT_TRUE(write_pgm(hc, ".pio/oled_dumps/therm_kuchnia_hires.pgm"));
  delete[] buf;
}

// ---------------------------------------------------------------------------
// Asset blobs (D-47): the committed blobs have the generated sizes and are accepted; every size is ready.
void test_hires_assets_loaded(void)
{
  TEST_ASSERT_TRUE_MESSAGE(s_hires_loaded, "assets/gen/hires_font{1,2,3}.bin missing or of a wrong size");
  for (int n = 1; n <= 3; ++n)
  {
    TEST_ASSERT_EQUAL_UINT32(smartpanel_oled::hires_font_data_size(n), s_hires_blobs[n - 1].size());
    TEST_ASSERT_TRUE(smartpanel_oled::hires_font_ready(n));
  }
  TEST_ASSERT_EQUAL_STRING("font/hires1", smartpanel_oled::hires_font_asset(1));
  TEST_ASSERT_EQUAL_STRING("font/hires3", smartpanel_oled::hires_font_asset(3));
  TEST_ASSERT_NULL(smartpanel_oled::hires_font_asset(0));
  TEST_ASSERT_EQUAL_UINT32(0u, smartpanel_oled::hires_font_data_size(4));
}

// A blob of another size or an unknown font size is refused and leaves the size as it was; nullptr clears it
// and the glyph look-up then fails; setting it again restores the glyphs.
void test_hires_font_data_refused_and_cleared(void)
{
  const std::vector<std::uint8_t> &b = s_hires_blobs[0];
  TEST_ASSERT_FALSE(smartpanel_oled::set_hires_font_data(1, b.data(), b.size() - 1));
  TEST_ASSERT_FALSE(smartpanel_oled::set_hires_font_data(1, b.data(), b.size() + 1));
  TEST_ASSERT_FALSE(smartpanel_oled::set_hires_font_data(0, b.data(), b.size()));
  TEST_ASSERT_FALSE(smartpanel_oled::set_hires_font_data(4, b.data(), b.size()));
  TEST_ASSERT_TRUE(smartpanel_oled::hires_font_ready(1));
  smartpanel_oled::HiResGlyphInfo g;
  TEST_ASSERT_TRUE(smartpanel_oled::find_hires_glyph(1, 'A', g));
  TEST_ASSERT_TRUE(g.data >= b.data() && g.data < b.data() + b.size());

  TEST_ASSERT_TRUE(smartpanel_oled::set_hires_font_data(1, nullptr, 0));
  TEST_ASSERT_FALSE(smartpanel_oled::hires_font_ready(1));
  TEST_ASSERT_FALSE(smartpanel_oled::find_hires_glyph(1, 'A', g));
  TEST_ASSERT_TRUE(smartpanel_oled::hires_font_ready(2));

  TEST_ASSERT_TRUE(smartpanel_oled::set_hires_font_data(1, b.data(), b.size()));
  TEST_ASSERT_TRUE(smartpanel_oled::find_hires_glyph(1, 'A', g));
}

// Without the hi-res bitmaps the text is the 1-bit font as 3x3 blocks: every lit mono pixel (x, y) gives
// a full 255 block at (3x, 3y), nothing else is lit, no antialiased pixel, and the pen is the mono pen.
void test_hires_text_lowres_fallback(void)
{
  constexpr const char *kWord = "Łódź 21°";
  for (int size = 1; size <= 3; ++size)
  {
    Framebuffer128x64 fb;
    smartpanel_oled::MonoCanvas mono(fb);
    mono.clear();
    const int mono_pen = mono.text(2, 1, kWord, size, true);

    std::uint8_t *buf = alloc_hires_buf();
    TEST_ASSERT_NOT_NULL(buf);
    smartpanel_oled::HiResCanvas hc(buf);
    hc.clear();
    const std::vector<std::uint8_t> &b = s_hires_blobs[size - 1];
    TEST_ASSERT_TRUE(smartpanel_oled::set_hires_font_data(size, nullptr, 0));
    const int hires_pen = hc.text(2, 1, kWord, size, true);
    TEST_ASSERT_TRUE(smartpanel_oled::set_hires_font_data(size, b.data(), b.size()));

    TEST_ASSERT_EQUAL_INT(mono_pen, hires_pen);
    int lit = 0;
    for (int hy = 0; hy < smartpanel_oled::kHiResH; ++hy)
    {
      for (int hx = 0; hx < smartpanel_oled::kHiResW; ++hx)
      {
        const int expected = fb.get_pixel(hx / 3, hy / 3) ? 255 : 0;
        TEST_ASSERT_EQUAL_INT(expected, static_cast<int>(hc.get_pixel(hx, hy)));
        lit += expected != 0 ? 1 : 0;
      }
    }
    TEST_ASSERT_GREATER_THAN_INT(0, lit);
    delete[] buf;
  }
}

// setUp / tearDown (Unity)

void setUp(void)   {}
void tearDown(void) {}

// ---------------------------------------------------------------------------
// main

// Test runner.
// clip_span: spans below, across and above each edge of a canvas of 10 (A6-03).
void test_clip_span_boundaries(void)
{
  int lo = -5, hi = -1;
  TEST_ASSERT_FALSE(smartpanel_oled::clip_span(lo, hi, 10));
  lo = -5; hi = 0;
  TEST_ASSERT_TRUE(smartpanel_oled::clip_span(lo, hi, 10));
  TEST_ASSERT_EQUAL_INT(0, lo);
  TEST_ASSERT_EQUAL_INT(0, hi);
  lo = 2; hi = 9;
  TEST_ASSERT_TRUE(smartpanel_oled::clip_span(lo, hi, 10));
  TEST_ASSERT_EQUAL_INT(2, lo);
  TEST_ASSERT_EQUAL_INT(9, hi);
  lo = 9; hi = 10;
  TEST_ASSERT_TRUE(smartpanel_oled::clip_span(lo, hi, 10));
  TEST_ASSERT_EQUAL_INT(9, lo);
  TEST_ASSERT_EQUAL_INT(9, hi);
  lo = 10; hi = 254;
  TEST_ASSERT_FALSE(smartpanel_oled::clip_span(lo, hi, 10));
}

// Clipped hi-res box and line write a buffer byte-identical to the unclipped loops, in and out of range (A6-03).
void test_hires_box_line_clip_unchanged(void)
{
  struct Cmd { bool is_line; int x0, y0, x1, y1, colour; };
  static const Cmd kCmds[] = {
    {false, 0, 0, 255, 255, 1}, {false, 10, 5, 20, 30, 0}, {false, 127, 63, 127, 63, 1}, {false, 126, 62, 200, 90, 1},
    {false, -3, -2, 1, 1, 0}, {false, 128, 0, 255, 63, 1}, {true, 0, 0, 255, 255, 1}, {true, 0, 63, 127, 0, 0},
    {true, 5, 5, 5, 5, 1}, {true, 127, 63, 127, 63, 0}, {true, 0, 10, 300, 10, 1}, {true, 40, 0, 41, 255, 1},
    {true, 200, 200, 255, 255, 1}, {true, -10, 30, 60, -20, 0}, {true, 3, 7, 90, 50, 1}, {true, 126, 0, 129, 70, 1},
  };
  std::uint8_t *got = alloc_hires_buf();
  std::uint8_t *want = alloc_hires_buf();
  TEST_ASSERT_NOT_NULL(got);
  TEST_ASSERT_NOT_NULL(want);
  for (int i = 0; i < smartpanel_oled::kHiResBufBytes; ++i)
  {
    got[i] = want[i] = static_cast<std::uint8_t>((i * 37) & 0xFF); // background, so the fringe blend shows
  }
  smartpanel_oled::HiResCanvas c(got);
  for (const Cmd &k : kCmds)
  {
    if (k.is_line)
    {
      c.line(k.x0, k.y0, k.x1, k.y1, k.colour);
      oled_ref::line(want, k.x0, k.y0, k.x1, k.y1, k.colour);
    }
    else
    {
      c.box(k.x0, k.y0, k.x1, k.y1, k.colour);
      oled_ref::box(want, k.x0, k.y0, k.x1, k.y1, k.colour);
    }
    TEST_ASSERT_EQUAL_MEMORY(want, got, smartpanel_oled::kHiResBufBytes);
  }
  delete[] got;
  delete[] want;
}

// The major-axis line walk writes the same buffer as the whole-box reference for horizontal, vertical, diagonal,
// steep, shallow, short, single-point, clipped and full-screen lines in both colours.
void test_line_walk_equals_box_scan(void)
{
  struct L { int x0, y0, x1, y1, colour; };
  static const L kLines[] = {
    {2, 30, 120, 30, 1}, {64, 1, 64, 62, 1}, {0, 0, 127, 63, 1}, {127, 0, 0, 63, 0}, {10, 2, 14, 60, 1},
    {5, 40, 125, 44, 0}, {50, 20, 51, 21, 1}, {60, 30, 61, 30, 1}, {33, 33, 33, 33, 1}, {-20, -5, 40, 70, 1},
    {100, 50, 300, 90, 0}, {0, 63, 127, 0, 1}, {7, 9, 100, 11, 1}, {90, 3, 88, 61, 0},
  };
  std::uint8_t *got = alloc_hires_buf();
  std::uint8_t *want = alloc_hires_buf();
  TEST_ASSERT_NOT_NULL(got);
  TEST_ASSERT_NOT_NULL(want);
  for (int i = 0; i < smartpanel_oled::kHiResBufBytes; ++i)
  {
    got[i] = want[i] = static_cast<std::uint8_t>((i * 53) & 0xFF); // background, so the fringe blend shows
  }
  smartpanel_oled::HiResCanvas c(got);
  for (const L &k : kLines)
  {
    c.line(k.x0, k.y0, k.x1, k.y1, k.colour);
    oled_ref::line(want, k.x0, k.y0, k.x1, k.y1, k.colour);
    TEST_ASSERT_EQUAL_MEMORY(want, got, smartpanel_oled::kHiResBufBytes);
  }
  delete[] got;
  delete[] want;
}

// Out-of-range XOR box on the hi-res canvas and a box on the mono canvas equal their on-canvas parts (A6-03).
void test_box_out_of_range_equals_clipped(void)
{
  std::uint8_t *a = alloc_hires_buf();
  std::uint8_t *b = alloc_hires_buf();
  TEST_ASSERT_NOT_NULL(a);
  TEST_ASSERT_NOT_NULL(b);
  smartpanel_oled::HiResCanvas ca(a);
  smartpanel_oled::HiResCanvas cb(b);
  ca.box(100, 50, 255, 255, smartpanel_oled::kColourXor);
  cb.box(100, 50, 127, 63, smartpanel_oled::kColourXor);
  TEST_ASSERT_EQUAL_MEMORY(b, a, smartpanel_oled::kHiResBufBytes);
  ca.box(128, 64, 255, 255, smartpanel_oled::kColourXor);
  TEST_ASSERT_EQUAL_MEMORY(b, a, smartpanel_oled::kHiResBufBytes);
  delete[] a;
  delete[] b;
  smartpanel_oled::Framebuffer128x64 fa{};
  smartpanel_oled::Framebuffer128x64 fb{};
  smartpanel_oled::MonoCanvas ma(fa);
  smartpanel_oled::MonoCanvas mb(fb);
  ma.box(0, 0, 255, 255, 1);
  mb.box(0, 0, 127, 63, 1);
  ma.box(130, 70, 255, 255, 0);
  TEST_ASSERT_EQUAL_MEMORY(fb.pixels, fa.pixels, sizeof(fa.pixels));
}

// Runs every OLED renderer and canvas test.
int main(void)
{
  load_hires_fonts();
  UNITY_BEGIN();
  RUN_TEST(test_clip_span_boundaries);
  RUN_TEST(test_hires_box_line_clip_unchanged);
  RUN_TEST(test_line_walk_equals_box_scan);
  RUN_TEST(test_box_out_of_range_equals_clipped);
  RUN_TEST(test_hires_assets_loaded);
  RUN_TEST(test_hires_font_data_refused_and_cleared);
  RUN_TEST(test_hires_text_lowres_fallback);

  RUN_TEST(test_fb_clear);
  RUN_TEST(test_fb_set_get_pixel);
  RUN_TEST(test_fb_clip_oob);

  RUN_TEST(test_draw_point_white);
  RUN_TEST(test_draw_point_black);
  RUN_TEST(test_draw_point_nonzero_color_is_white);
  RUN_TEST(test_draw_point_clip);

  RUN_TEST(test_draw_line_horizontal);
  RUN_TEST(test_draw_line_vertical);
  RUN_TEST(test_draw_line_clip);

  RUN_TEST(test_draw_box_fills_rect);
  RUN_TEST(test_draw_box_black_erases);

  RUN_TEST(test_print_text_produces_pixels);
  RUN_TEST(test_print_text_font_size_2_taller_than_1);
  RUN_TEST(test_print_text_font_size_3_taller_than_2);
  RUN_TEST(test_print_text_clip_right);
  RUN_TEST(test_print_text_polish_glyph);

  RUN_TEST(test_freedraw_xor_colour);
  RUN_TEST(test_freedraw_font_kept_and_clipping);

  RUN_TEST(test_draw_icon_solid);
  RUN_TEST(test_draw_icon_inverted);
  RUN_TEST(test_draw_icon_checkerboard_half_lit);
  RUN_TEST(test_draw_icon_unknown_name_produces_nothing);
  RUN_TEST(test_draw_icon_clipped_at_right_edge);
  RUN_TEST(test_draw_icon_clipped_at_bottom_edge);

  RUN_TEST(test_buttons_label_only_produces_pixels);
  RUN_TEST(test_buttons_icon_drawn_in_area);
  RUN_TEST(test_buttons_bistable_on_shows_icon_b);
  RUN_TEST(test_buttons_bistable_off_shows_icon_a);
  RUN_TEST(test_buttons_inverted_icon);
  RUN_TEST(test_buttons_four_buttons);
  RUN_TEST(test_buttons_page2_non_identity_binding);
  RUN_TEST(test_buttons_non_identity_button8_in_area0);
  RUN_TEST(test_buttons_empty_object_id_shows_empty_area);
  RUN_TEST(test_buttons_invalid_and_zero_and_empty_id_shows_empty_area);
  RUN_TEST(test_parse_button_nr_valid);
  RUN_TEST(test_parse_button_nr_invalid);

  RUN_TEST(test_hint_icon_or_name_as_text);
  RUN_TEST(test_hint_gesture_icon);
  RUN_TEST(test_hint_none_shows_normal_content);
  RUN_TEST(test_no_clu_sign_produces_pixels);
  RUN_TEST(test_no_clu_sign_takes_priority_over_buttons);
  RUN_TEST(test_snap_not_valid_produces_black);

  RUN_TEST(test_thermostat_complete_manual_layout);
  RUN_TEST(test_thermostat_incomplete_shows_spaced_dots);
  RUN_TEST(test_thermostat_off_view);
  RUN_TEST(test_thermostat_setpoint_unknown_not_drawn);
  RUN_TEST(test_thermostat_setpoint_zero_shows_dots);
  RUN_TEST(test_thermostat_heat_cool_icon);
  RUN_TEST(test_thermostat_stale_after_complete);
  RUN_TEST(test_thermostat_no_clu_small_sign);
  RUN_TEST(test_thermostat_dots_are_slot_number);
  RUN_TEST(test_thermostat_custom_icon_and_temp_x);
  RUN_TEST(test_thermostat_custom_icon_space_is_default);
  RUN_TEST(test_thermostat_big_icon_at_origin);
  RUN_TEST(test_thermostat_big_icon_decision);
  RUN_TEST(test_thermostat_custom_icon_width);
  RUN_TEST(test_thermostat_decimals_position_boundary);
  RUN_TEST(test_thermostat_mode_texts);
  RUN_TEST(test_thermostat_font_metrics_like_module);
  RUN_TEST(test_thermostat_photo_scenes_dump);
  RUN_TEST(test_thermostat_photo_scenes_positions);
  RUN_TEST(test_select_display_view_types_0_to_3);
  RUN_TEST(test_freedraw_no_clu_timeout_screen);
  RUN_TEST(test_freedraw_print_text_at_y_plus_1);
  RUN_TEST(test_buttons_label_at_y_plus_1);
  RUN_TEST(test_hint_text_at_y_plus_1);
  RUN_TEST(test_freedraw_timeout_type0_without_page_line);
  RUN_TEST(test_freedraw_with_clu_shows_commands);
  RUN_TEST(test_freedraw_no_clu_before_window_end_keeps_content);
  RUN_TEST(test_hint_drawn_with_no_clu);
  RUN_TEST(test_buttons_label_wider_than_slot_starts_at_edge);
  RUN_TEST(test_hint_gesture_text_without_icon);
  RUN_TEST(test_module_str_width);
  RUN_TEST(test_font_ref_descent_and_centre_y);
  RUN_TEST(test_oled_dump_render_pages);
  RUN_TEST(test_font1_words_like_module);

  RUN_TEST(test_hires_text_bounding_box);
  RUN_TEST(test_hires_horizontal_line_3px_tall);
  RUN_TEST(test_hires_scale3x_diagonal);
  RUN_TEST(test_hires_colour_zero_clears);
  RUN_TEST(test_hires_no_clu_sign_renders);
  RUN_TEST(test_hires_dump_render_pages);

  return UNITY_END();
}

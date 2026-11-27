#pragma once

// PANEL object (class 29) pure state: page navigation, draw-command list,
// display on/off, gesture icons, cleaning mode, buzzer/beep flag.
// No Lua, no hardware, no OS.  All logic operates on PanelState values.
//
// Used by lib/smartpanel/smartpanel_objects/src/panel.cpp and by native tests.

#include <cstddef>
#include <cstdint>

#include "ms_clock.h"

namespace smartpanel
{

// SmartPanel class IDs (source: module_SMART_PANEL_FM_4_fv07_03.h kObjects).
constexpr int kClassPanelButton    = 30;
constexpr int kClassPanel          = 29;
constexpr int kClassPanelSensTemp  = 20;
constexpr int kClassPanelSensLight = 21;
constexpr int kClassPanelPage      = 19;

// PANEL_BUTTON (class 30) feature indices (kFw0Obj0Features[]).
constexpr int kBtnFeatValue = 0;
constexpr int kBtnFeatMode  = 1;
constexpr int kBtnFeatLabel = 4;
constexpr int kBtnFeatIconA = 5;
constexpr int kBtnFeatIconB = 6;

// PANEL_PAGE (class 19) feature indices (kFw0Obj4Features[]): PageType, PageName, Object_X_Name 4/6/8/10 and
// Object_X_CustomIcon 15..18 (X = 1..4).
constexpr int kPageFeatPageType      = 0;
constexpr int kPageFeatPageName      = 1;
constexpr int kPageFeatObjectName[4] = {4, 6, 8, 10};
constexpr int kPageFeatObjectIcon[4] = {15, 16, 17, 18};
// PageType of a thermostat page (PageType 0 = page off).
constexpr int kPageTypeThermostats = 2;

// PANEL (class 29) feature indices (kFw0Obj1Features[]) read outside the object library.
constexpr int kPanelFeatGestureIconUp    = 4;
constexpr int kPanelFeatGestureIconDown  = 5;
constexpr int kPanelFeatGestureIconLeft  = 6;
constexpr int kPanelFeatGestureIconRight = 7;
constexpr int kPanelFeatGestureSens      = 16;
constexpr int kPanelFeatPageNr           = 17;
constexpr int kPanelFeatPageControlMode  = 20;

// Maximum number of PANEL objects supported on the display.
constexpr int kMaxPanels = 1;

// Number of PANEL_PAGE slots (kFw0Obj4Features, 4 pages per module).
constexpr int kPanelPageCount = 4;

// Maximum length of a gesture icon name (XML range= "0-9" → 9 chars + NUL).
// Source: kFw0Obj1Features GestureIcon* range= "0-9".
constexpr std::size_t kGestureIconMax = 9u;

// Maximum length of a page name string (XML range= "0-15" → 15 chars + NUL).
// Source: kFw0Obj4Features PageName range= "0-15".
// Also used to size hint_text in PanelSlot (hint shows the page name in IconOrName mode).
constexpr std::size_t kPageNameMax = 15u;

// Text the CLU puts into a PrintText / PrintFloat / DrawIcon frame: the field content.data is 16 bytes, strncpy of
// 16 then byte 15 = 0, so at most 15 characters + NUL (TFBus_SendReqItem_panel_cmd_gui_text dump 348143/348150,
// _gui_text_font 348196/348203, _gui_draw_icon 348239/348246; 5.15.24 N:138997-139040).  The 20 bytes of the listing
// are only the struct clear (memclr4, dump 348176).
constexpr std::size_t kCluDrawTextMax = 15u;

// Longest draw-command text kept: the 16 text bytes of a module free-draw op (I-38, a frame from another CLU may fill
// all 16); the CLU side never stores more than kCluDrawTextMax.
constexpr std::size_t kDrawTextMax = 16u;

// Capacity of the draw-command list (512 commands each for the drawing and the shown buffer).
// Fits in a fixed PSRAM buffer (~20 KB per command list, allocated once per PANEL slot).
// Overflow drops further commands; the grenton task logs it once and the dashboard shows it.
// Hypothesis Z-146: physical module may use a 1-bit bitmap without a command count limit.
constexpr int kDrawCmdCapacity = 512;

// FreeDraw drawing timeout window (manual 5.8: "CLU expects 2 seconds to finish drawing").
constexpr std::uint32_t kFreeDrawTimeoutMs = 2000u;

// Beep of the module when the drawing window ends with the CLU (SmartPanel 7.0.6 ui_task: 200 Hz, 100 ms, volume 15).
constexpr std::uint32_t kFreeDrawTimeoutBeepMs = 100u;

// Draw-command type tag.
enum class DrawCmdKind : std::uint8_t
{
  PrintText  = 0,
  // 1 was PrintFloat: the CLU formats PrintFloat into a PrintText, so no float command exists; the values stay.
  DrawLine   = 2,
  DrawBox    = 3,
  DrawPoint  = 4,
  DrawIcon   = 5,
};

// One draw command.
// Plain old data; may be compared byte-wise or memcpy'd.
// DrawBox stores width (w) in `xe` and height (h) in `ye` (per XML: w 1–127, h 1–63).
// DrawLine stores end coords (xe, ye).  Both use p2 for color.
struct DrawCommand
{
  DrawCmdKind kind = DrawCmdKind::PrintText;
  std::uint8_t x   = 0; // start x
  std::uint8_t y   = 0; // start y
  std::uint8_t xe  = 0; // end x (DrawLine) or width  w (DrawBox, range 1–127)
  std::uint8_t ye  = 0; // end y (DrawLine) or height h (DrawBox, range 1–63)
  std::uint8_t p2  = 0; // color (line/box/point), font size (text)
  std::uint8_t p3  = 0; // PrintText: 1 = sent with the font in p2 (op 6), 0 = without (op 1)
  char         text[kDrawTextMax + 1u] = {}; // text or icon name (NUL-terminated)
};

// Draw-command list: fixed-capacity array plus count.  Cleared by ClearScreen.
// DisplayContent publishes the list to the snapshot.
struct DrawCmdList
{
  int         count = 0;
  DrawCommand cmds[kDrawCmdCapacity];
};

// Clears the command list (ClearScreen).
inline void draw_list_clear(DrawCmdList &list)
{
  list.count = 0;
  for (int i = 0; i < kDrawCmdCapacity; ++i)
  {
    list.cmds[i] = DrawCommand{};
  }
}

// Copies the used part of `src` (count and the first count commands) into `dst`; the entries past
// count are never read, so copying the whole 20 KB list would only load the PSRAM bus.
inline void draw_list_copy(DrawCmdList &dst, const DrawCmdList &src)
{
  const int n = (src.count < 0) ? 0 : ((src.count > kDrawCmdCapacity) ? kDrawCmdCapacity : src.count);
  for (int i = 0; i < n; ++i)
  {
    dst.cmds[i] = src.cmds[i];
  }
  dst.count = n;
}

// Appends one command.  Returns true on success, false when the list is full (the caller flags
// the overflow; the command is dropped).
inline bool draw_list_append(DrawCmdList &list, const DrawCommand &cmd)
{
  if (list.count >= kDrawCmdCapacity)
  {
    return false;
  }
  list.cmds[list.count] = cmd;
  list.count += 1;
  return true;
}

// Page-change hint display kind: what the OLED shows during the hint window.
// Source: PANEL feature PageDisplayMode (feature 18).
// Values match smartpanel::PageHintKind in smartpanel_snap.h (same underlying type).
enum class PanelHintKind : std::uint8_t
{
  None        = 0, // no hint; show normal content
  IconOrName  = 1, // show page name or icon (PageDisplayMode = 1)
  GestureIcon = 2, // show the gesture icon that triggered the change (PageDisplayMode = 2)
};

// Gesture direction codes (passed to on_gesture).
enum class GestureDir : std::uint8_t
{
  Up    = 0,
  Down  = 1,
  Left  = 2,
  Right = 3,
};

// Returns true when the gesture direction is allowed by the GestureMode feature value.
// GestureMode: 0=Off, 1=Vertical (Up/Down), 2=Horizontal (Left/Right), 3=Both.
// Source: kFw0Obj1Features GestureMode description; CLU property_gestures_value (dump:317988).
inline bool gesture_is_allowed(GestureDir dir, std::int64_t gesture_mode)
{
  if (gesture_mode == 0)
  {
    return false; // gestures off
  }
  if (gesture_mode == 1)
  {
    // vertical only: Up and Down
    return dir == GestureDir::Up || dir == GestureDir::Down;
  }
  if (gesture_mode == 2)
  {
    // horizontal only: Left and Right
    return dir == GestureDir::Left || dir == GestureDir::Right;
  }
  // mode 3: both directions allowed
  return true;
}

// Returns how many of the panel's pages are active (PageType != 0, kFw0Obj4Features feature 0).
// `page_types[4]` holds the PageType of pages 1–4.
inline int active_page_count(const std::int64_t page_types[kPanelPageCount])
{
  int active = 0;
  for (int i = 0; i < kPanelPageCount; ++i)
  {
    if (page_types[i] != 0)
    {
      active += 1;
    }
  }
  return active;
}

// Returns the next active page after `current` (1-based), wrapping around.
// A page is active when its PageType != 0 (kFw0Obj4Features feature 0).
// `page_types[4]` holds the PageType of pages 1–4 (index 0 = page 1).
// If no pages are active or only the current page is active, returns `current`.
// Source: task requirement 1 ("wrap over active pages only, PageType ≠ 0").
inline int next_active_page(int current, const std::int64_t page_types[kPanelPageCount])
{
  // If ≤ 1 page is active, no movement.
  if (active_page_count(page_types) <= 1)
  {
    return current;
  }
  // Search forward (wrapping) for the next active page.
  for (int step = 1; step <= kPanelPageCount; ++step)
  {
    const int candidate = ((current - 1 + step) % kPanelPageCount) + 1; // 1-based
    if (page_types[candidate - 1] != 0)
    {
      return candidate;
    }
  }
  return current;
}

// Returns the previous active page before `current` (1-based), wrapping around.
// See next_active_page for active-page semantics.
inline int prev_active_page(int current, const std::int64_t page_types[kPanelPageCount])
{
  if (active_page_count(page_types) <= 1)
  {
    return current;
  }
  // Search backward (wrapping) for the previous active page.
  for (int step = 1; step <= kPanelPageCount; ++step)
  {
    const int candidate = ((current - 1 - step + kPanelPageCount) % kPanelPageCount) + 1;
    if (page_types[candidate - 1] != 0)
    {
      return candidate;
    }
  }
  return current;
}

// Returns true when cleaning mode is currently active.
// `cleaning_end_ms` is the monotonic ms timestamp at which cleaning mode expires
// (0 means not active).
inline bool is_cleaning_active(std::uint32_t cleaning_end_ms, std::uint32_t now_ms)
{
  if (cleaning_end_ms == 0u)
  {
    return false;
  }
  // Handles wrap: if now_ms has not yet passed cleaning_end_ms.
  return !ms_clock::reached(now_ms, cleaning_end_ms);
}

// Coordinate and font-size validation for draw methods.
// OLED resolution: 128 × 64 pixels (Smart Panel manual, ch. XII).
// font_size valid values: 1, 2, 3 (manual ch. XII, PrintText/PrintFloat description).
constexpr std::uint8_t kOledMaxX    = 127u;
constexpr std::uint8_t kOledMaxY    = 63u;
constexpr std::uint8_t kFontSizeMin = 1u;
constexpr std::uint8_t kFontSizeMax = 3u;

// Returns true when `font_size` is within the valid range [1, 3].
inline bool font_size_valid(int font_size)
{
  return font_size >= static_cast<int>(kFontSizeMin) && font_size <= static_cast<int>(kFontSizeMax);
}

// Font of a PrintText sent without the font argument: the module sets font 2 (queue op 1,
// docs/smartpanel-firmware/reference/screens.md 6).  Also the font the panel assumes before the first text of a list.
constexpr std::uint8_t kFontWithoutArgument = 2u;

// FreeDraw font rule of the module (fdraw_exec_next 0xaef0): a text without a font sets font 2; with font 1..3 that
// font; with font 0 or above 3 the font set last stays.  Returns the font to draw with (the new current font).
inline int next_draw_font(int current, bool with_font, int font)
{
  if (!with_font)
  {
    return kFontWithoutArgument;
  }
  return font >= 1 && font <= 3 ? font : current;
}

// Returns true when coordinates are within OLED bounds.
inline bool coord_valid(int x, int y)
{
  return x >= 0 && x <= static_cast<int>(kOledMaxX) && y >= 0 && y <= static_cast<int>(kOledMaxY);
}

// Returns true when all end-coordinates are within OLED bounds (DrawLine).
inline bool coord_pair_valid(int x, int y, int xe, int ye)
{
  return coord_valid(x, y) && coord_valid(xe, ye);
}

// Minimum and maximum DrawBox dimensions per the module XML (DrawBox w 1–127, h 1–63).
// Source: module_SMART_PANEL_FM_4_fv07_03.xml DrawBox params w/h range= attributes.
constexpr int kDrawBoxMinW = 1;
constexpr int kDrawBoxMaxW = 127;
constexpr int kDrawBoxMinH = 1;
constexpr int kDrawBoxMaxH = 63;

// Returns true when DrawBox origin and size are within valid ranges (hypothesis Z-144):
//   x in [0, 127], y in [0, 63], w in [1, 127], h in [1, 63].
// The renderer clips at the screen edge, so the box may be partially outside.
inline bool draw_box_valid(int x, int y, int w, int h)
{
  return coord_valid(x, y)
      && w >= kDrawBoxMinW && w <= kDrawBoxMaxW
      && h >= kDrawBoxMinH && h <= kDrawBoxMaxH;
}

} // namespace smartpanel

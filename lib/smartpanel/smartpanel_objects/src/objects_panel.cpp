// PANEL (class 29) plugin: execute and write callbacks, and host-API entry points
// on_gesture() / on_touch_presence() / tick_all_panel_displays() /
// tick_cleaning_mode() / reset_panel_state().
//
// PANEL runtime state (PanelSlot) is kept per Vm slot, allocated by ensure_panel_slot()
// through the object_table allocator (psram::allocate on the panel) and freed with its two
// FreeDraw lists on script reload (on-demand rule, operator 2026-10-13).
// PanelSlot is ~1.2 KB – below the SDK PSRAM calloc threshold – so explicit PSRAM
// allocation is required to keep it out of SRAM (Z-112 closed).
//
// PANEL state kept per slot:
//   - display_on: mirrors the LCD power state (true = Active, false = ScreenOff/other).
//   - last_touch_ms: last proximity/touch timestamp (kept for ProximityTimeout readability).
//   - cleaning_end_ms: monotonic expiry of cleaning mode (0 = off).
//     Set by StartCleaningMode(duration_s): value * 1000 added to now_ms.
//     Expired in the grenton tick by tick_cleaning_mode().
//   - beep_counter: incremented on each SetBeep; ui task detects the edge.
//   - beep_duration_ms: Duration arg of the last SetBeep call (at most 20000 ms, kBeepMaxDurationMs).
//   - display_mode: 0=buttons, 1=freedraw.
//   - draw_list: free-draw command buffer (cleared by ClearScreen, published by DisplayContent).
//
// Display model (operator decision 2026-10-12, Z-138):
//   display_on mirrors the LCD power state passed in tick_all_panel_displays().
//   SwitchOnDisplay calls s_panel_display_hook to wake the LCD (the module XML has no "switch off");
//   the actual display_on update and OnDisplayOn/Off events come from the LCD state change.
//   ProximityTimeout is still readable/settable but no longer drives display_on.
//   on_touch_presence() fires OnProximityDetect only.
//
// Feature cells (written/read via write/read_int/str_feature) hold the PANEL features
// (PageNr=17, GestureMode=15, ButtonsLEDMode=19, ...).  The host runtime manages them; the setters
// (write_panel_results) store them with the CLU 5.15.24 casts (build/spec-smartpanel-objects.md P1):
//   4-7 gesture icons      luaL_checklstring; longer than 9 -> 0 results, nothing stored.
//   10, 11                 uint32 (d2uiz).          13 BuzzerValue, 14 Vibra   d2uiz != 0 -> 0 / 1.
//   15, 16                 (uint8)d2uiz.            18-21                      (uint8)d2iz (-1 -> 255).
//   17 PageNr              not stored by the set: it asks the module for the page (set_page_by_number); the cell
//                          changes only with the page change (do_page_change), like the CLU module report.
// Execute aliases 12-15, 18, 19, 22-26 call the same setters (kPanelSetterAliases).  All fields are 0 after
// OBJECT:new like the CLU (IMG 0xadcf8): PageNr becomes the module's page with its first page report
// (panel_module_page_reports, the plugin tick), ButtonsLEDMode reads 0 while the module keeps its own default 1
// until the CLU sends a value (PanelSlot::module_led_mode, operator 2026-10-14).
//
// Page change sequence (TFBus_ActionPanel → page_close_open_action dump 350373-350430 → l_page_isr dump
// 321222-321262):
//   OnPageClose(old) → PageNr updated → OnPageOpen(new) → OnPageChange on PANEL.
//
// Draw method arguments like CLU 5.15.24 (Z-208): every number through luaL_checknumber (a Lua error for a missing
// or non-number argument) and d2uiz cut to uint8, texts through luaL_checklstring; PrintFloat is formatted by the CLU.
// The emulated module draws every command like SmartPanel 7.0.6 (fdraw_exec_next 0xaef0): the byte coordinates go to
// u8g2 unchanged and the drawing is clipped to the 128 x 64 screen; the font of a text with font 1..3 is set, 0 or
// above 3 keeps the font set last, a text without a font sets font 2.  Colours: 0 black, 1 white, 2 XOR, above 2
// drawn as 1 (draw_colour); the colour of one op does not carry to the next.
//
// Cleaning mode: started by StartCleaningMode(duration_s): (uint8)d2iz of the number, in seconds (XML unit="s"),
// multiplied by 1000 to get ms; 0 ends a running cleaning (module panel_start_cleaning).
// Requires now_ms injected via register_panel_clock().
// While active, gestures and touch presence give no Lua events (on_gesture/on_touch_presence),
// and button input is blocked (apply_button_input_impl via is_any_panel_cleaning_active()).
// The OLED keeps the last image (snap_should_publish returns false for draw_list while cleaning).
// tick_cleaning_mode() expires cleaning_end_ms each grenton tick.
//
// All functions run on the grenton task only.

#include "objects_panel.h"

#include <climits>
#include <cstdlib>
#include <cstring>
#include <new>

#include "copy_bounded.h"
#include "lua.hpp"

#include "class_catalog.h"

// Pure PANEL logic (page navigation, gesture filter, draw list, cleaning mode).
#include "smartpanel_objects.h"
#include "smartpanel_panel.h"
#include "object_table.h"

// CLU number conversions of the setters (d2iz, d2uiz).
#include "clu_convert.h"

// PANEL_PAGE event raise helpers (OnPageOpen/Close/Draw).
#include "objects_page.h"

namespace smartpanel
{

// Note: kMaxPanels is declared in smartpanel_panel.h.

// Lookup table: maps Vm slot numbers to PanelSlot pointers.
// Filled lazily by ensure_panel_slot().
static int          s_panel_slot_ids[kMaxPanels];
static PanelSlot   *s_panel_slot_ptrs[kMaxPanels];
static int          s_panel_count = 0;

// Host-clock callback injected from src/ so cleaning mode and the hint timer can be
// stamped with now_ms without a direct lib/→src/ dependency.
static std::uint32_t (*s_panel_now_ms)() = nullptr;

// LCD power callback injected from src/ via register_panel_display_hook().
// Called by SwitchOnDisplay (hook(true)).
// Nullptr until registered; calls are silently dropped (native-test scenario).
static void (*s_panel_display_hook)(bool on) = nullptr;

// Hint display duration injected from src/app/app_config.h via register_panel_hint_duration().
// The module shows the hint 500 ms (Z-192, cfg::kPanelHintDurationMs); 0 (not registered) means no hint timer.
static std::uint32_t s_hint_duration_ms = 0u;

// FreeDraw generation for the next PANEL slot: it keeps counting across a reload (the slots are
// freed then), so a snapshot copy never mistakes a new, empty list for the old one.
static std::uint32_t s_next_freedraw_gen = 0u;

// ---------------------------------------------------------------------------
// Feature indices for PANEL (class 29), kFw0Obj1Features[].
namespace feat
{
constexpr int GestureIconUp      = 4;
constexpr int GestureIconDown    = 5;
constexpr int GestureIconLeft    = 6;
constexpr int GestureIconRight   = 7;
constexpr int ProximitySens      = 10;
constexpr int ProximityTimeout   = 11;
constexpr int ProximityValue     = 12;
constexpr int BuzzerValue        = 13;
constexpr int Vibra              = 14; // hidden (not in the XML), I-11
constexpr int GestureMode        = 15;
constexpr int GestureSens        = 16;
constexpr int PageNr             = 17;
constexpr int PageDisplayMode    = 18;
constexpr int ButtonsLEDMode     = 19;
constexpr int PageControlMode    = 20;
constexpr int GestureDisplayMode = 21;
} // namespace feat

// Execute method indices for PANEL (class 29), kFw0Obj1Methods[].
namespace meth
{
constexpr int SwitchOnDisplay   = 0;
constexpr int ShowButtons       = 1;
constexpr int ClearScreen       = 2;
constexpr int PrintText         = 3;
constexpr int DrawLine          = 4;
constexpr int DrawPoint         = 5;
constexpr int DrawIcon          = 6;
constexpr int DisplayContent    = 7;
constexpr int PrintFloat        = 20;
constexpr int SetBeep           = 21;
constexpr int SetNextPage       = 27;
constexpr int SetPrevPage       = 28;
constexpr int Draw              = 29;
constexpr int DrawBox           = 30;
constexpr int StartCleaningMode = 31;
} // namespace meth

// Event indices for PANEL (class 29), kFw0Obj1Events[].
namespace evt
{
constexpr int GestureUp       = 0;
constexpr int GestureDown     = 1;
constexpr int GestureLeft     = 2;
constexpr int GestureRight    = 3;
constexpr int ProximityDetect = 4;
constexpr int PageChange      = 5;
constexpr int DisplayOn       = 6;
constexpr int DisplayOff      = 7;
} // namespace evt

// SetBeep limits of the module (SPREF behaviour.md §3): longest duration 20000 ms; volume 0 ignores the command.
constexpr std::uint32_t kBeepMaxDurationMs = 20000u;
// Page the module shows after its start and the ButtonsLEDMode default of the module (7.0.6, Z-192).
constexpr std::int64_t kModuleStartPage = 1;
constexpr std::uint8_t kModuleDefaultLedMode = 1u;
// StartCleaningMode duration unit: seconds (XML unit="s").
constexpr std::uint32_t kMsPerSecond = 1000u;

// Block kind names of the PANEL memory (log label and memory page counters); the same text allocates
// and releases each block.
constexpr const char *kPanelSlotName = "panel_slot";
constexpr const char *kDrawListName = "panel_draw_cmds";
constexpr const char *kShownListName = "panel_shown_cmds";

// ---------------------------------------------------------------------------
// Allocates zeroed memory for a block the caller value-initialises with placement new, through the
// object_table allocator (PSRAM on the panel, std::calloc in native tests), counted under `name` for the
// memory page.  nullptr without memory.
static void *allocate_panel_block(std::size_t bytes, const char *name)
{
  return object_table::allocate_block(bytes, name);
}

// Destroys and frees one FreeDraw list allocated under `name` (nullptr allowed) and clears the pointer.
static void release_draw_list(DrawCmdList *&list, const char *name)
{
  if (list == nullptr)
  {
    return;
  }
  list->~DrawCmdList();
  object_table::release_block(list, sizeof(DrawCmdList), name);
  list = nullptr;
}

// Allocates one FreeDraw command list (~20 KB) when `list` is still null.
static void ensure_draw_list(DrawCmdList *&list, const char *name)
{
  if (list != nullptr)
  {
    return;
  }
  void *raw = allocate_panel_block(sizeof(DrawCmdList), name);
  list = (raw != nullptr) ? new (raw) DrawCmdList{} : nullptr;
}

// Returns the PanelSlot for `vm_slot`, allocating it and its two command lists (~40 KB) on first use;
// reset_panel_state() frees them on script reload.
// Returns nullptr when kMaxPanels is exceeded or allocation fails.
PanelSlot *ensure_panel_slot(int vm_slot)
{
  for (int i = 0; i < s_panel_count; ++i)
  {
    if (s_panel_slot_ids[i] == vm_slot)
    {
      return s_panel_slot_ptrs[i];
    }
  }
  if (s_panel_count >= kMaxPanels)
  {
    return nullptr;
  }
  void *raw = allocate_panel_block(sizeof(PanelSlot), kPanelSlotName);
  if (raw == nullptr)
  {
    return nullptr;
  }
  PanelSlot *p = new (raw) PanelSlot{};
  p->freedraw_gen = s_next_freedraw_gen;
  ensure_draw_list(p->drawing_list, kDrawListName);
  ensure_draw_list(p->shown_list, kShownListName);

  s_panel_slot_ids[s_panel_count]  = vm_slot;
  s_panel_slot_ptrs[s_panel_count] = p;
  s_panel_count += 1;
  return p;
}

// ---------------------------------------------------------------------------
// Page the emulated module shows: the PageNr the CLU stored from the module's reports, or the module's start page 1
// while the CLU still holds 0 (before the first page report, Z-207 H-1).
static std::int64_t module_page(lua_State *state, int slot)
{
  std::int64_t page = 0;
  grenton::runtime::read_int_feature(state, slot, feat::PageNr, page);
  return page == 0 ? kModuleStartPage : page;
}

// ---------------------------------------------------------------------------
// Reads PageType feature (index 0) for all four PANEL_PAGE slots into `types[4]`.
// Slots are collected by collect_class_slots (order = OBJECT:new order in the script).
static void read_page_types(lua_State *state, std::int64_t types[kPanelPageCount])
{
  for (int i = 0; i < kPanelPageCount; ++i)
  {
    types[i] = 0;
  }
  int page_slots[kPanelPageCount];
  const int count = grenton::runtime::collect_class_slots(state, kClassPanelPage,
                                                          page_slots, kPanelPageCount);
  for (int i = 0; i < count && i < kPanelPageCount; ++i)
  {
    grenton::runtime::read_int_feature(state, page_slots[i], kPageFeatPageType, types[i]);
  }
}

// ---------------------------------------------------------------------------
// Reads the PageName feature of the PANEL_PAGE slot for page `nr` (1-based) into `buf`.
// `buf` must be at least kPageNameMax+1 bytes.  Returns false when the page slot is absent.
static bool read_page_name(lua_State *state, int page_nr, char *buf, std::size_t buf_len)
{
  int page_slots[kPanelPageCount];
  const int count = grenton::runtime::collect_class_slots(state, kClassPanelPage,
                                                          page_slots, kPanelPageCount);
  const int idx = page_nr - 1;
  if (idx < 0 || idx >= count)
  {
    return false;
  }
  // PageName is feature index 1 for PANEL_PAGE (kFw0Obj4Features; matches snap builder).
  constexpr int kFeatPageName = 1;
  grenton::runtime::read_str_feature(state, page_slots[idx], kFeatPageName, buf, buf_len);
  return true;
}

// Starts the page-change hint on `ps` according to `page_display_mode`.
// Mode 1 (IconOrName): copies the page name of `new_nr` into hint_text.
// Mode 2 (GestureIcon): stores the gesture direction in hint_gesture_dir.
// Mode 0 (ShowImmediately): no hint started.
// When s_hint_duration_ms == 0, the hint_kind is set but hint_end_ms stays 0
// (hint never expires automatically; it stays until the next page change).
static void start_page_hint(lua_State *state, PanelSlot *ps, int new_nr,
                             int page_display_mode, int gesture_dir)
{
  if (ps == nullptr)
  {
    return;
  }
  if (page_display_mode == 1)
  {
    // IconOrName: show the page name (or page icon name) until the hint expires.
    ps->hint_kind        = PanelHintKind::IconOrName;
    ps->hint_gesture_dir = 0u;
    ps->hint_text[0]     = '\0';
    read_page_name(state, new_nr, ps->hint_text, sizeof(ps->hint_text));
  }
  else if (page_display_mode == 2)
  {
    // GestureIcon: show the gesture icon that triggered the page change.
    ps->hint_kind        = PanelHintKind::GestureIcon;
    ps->hint_gesture_dir = static_cast<std::uint8_t>(gesture_dir >= 0 ? gesture_dir : 0u);
    ps->hint_text[0]     = '\0';
  }
  else
  {
    // ShowImmediately (0) or unknown: no hint.
    ps->hint_kind    = PanelHintKind::None;
    ps->hint_end_ms  = 0u;
    return;
  }
  // Stamp the expiry when a duration was registered.
  ps->hint_end_ms = (s_hint_duration_ms > 0u && s_panel_now_ms != nullptr)
                    ? (s_panel_now_ms() + s_hint_duration_ms)
                    : 0u;
}

// Starts the gesture-display hint on `ps` when GestureDisplayMode is On (1).
// Shows the gesture icon centred on screen.
// `dir`: 0=Up, 1=Down, 2=Left, 3=Right.
static void start_gesture_hint(PanelSlot *ps, int dir, int gesture_display_mode)
{
  if (ps == nullptr || gesture_display_mode != 1)
  {
    return;
  }
  ps->hint_kind        = PanelHintKind::GestureIcon;
  ps->hint_gesture_dir = static_cast<std::uint8_t>(dir >= 0 ? dir : 0u);
  ps->hint_text[0]     = '\0';
  ps->hint_end_ms      = (s_hint_duration_ms > 0u && s_panel_now_ms != nullptr)
                         ? (s_panel_now_ms() + s_hint_duration_ms)
                         : 0u;
}

// Starts the 2000 ms FreeDraw drawing timeout window (manual 5.8, l. 1024).
// Clears any previous timeout state; arms the deadline for tick expiry.  Without a clock (not
// registered) the window is not armed: a deadline could never be checked.
static void start_freedraw_timeout(PanelSlot *ps)
{
  if (ps == nullptr)
  {
    return;
  }
  ps->freedraw_timeout = false;
  ps->freedraw_timeout_armed = (s_panel_now_ms != nullptr);
  ps->freedraw_timeout_end_ms = (s_panel_now_ms != nullptr) ? (s_panel_now_ms() + kFreeDrawTimeoutMs) : 0u;
}

// Changes the page: fires OnPageClose(old page slot) → updates PageNr feature →
// fires OnPageOpen(new page slot) → fires OnPageChange on the PANEL slot.
// Also starts the page-change hint according to PageDisplayMode (feature 18).
// `gesture_dir`: direction of the gesture that triggered the change (-1 if not a gesture).
// Returns true when the page was actually changed.
static bool do_page_change(lua_State *state, int panel_slot, int old_nr, int new_nr,
                           int gesture_dir = -1)
{
  if (new_nr == old_nr || new_nr < 1 || new_nr > kPanelPageCount)
  {
    return false;
  }
  int page_slots[kPanelPageCount];
  const int count = grenton::runtime::collect_class_slots(state, kClassPanelPage,
                                                          page_slots, kPanelPageCount);
  // OnPageClose for the old page.
  if (old_nr >= 1 && old_nr <= count)
  {
    raise_page_close(state, page_slots[old_nr - 1]);
  }
  // Update PageNr.
  grenton::runtime::write_int_feature(state, panel_slot, feat::PageNr,
                                       static_cast<std::int64_t>(new_nr));
  // OnPageOpen for the new page.
  if (new_nr >= 1 && new_nr <= count)
  {
    raise_page_open(state, page_slots[new_nr - 1]);
  }
  // OnPageChange on the PANEL.
  grenton::runtime::raise_event(state, panel_slot, evt::PageChange);
  // Start the page-change hint if PageDisplayMode != 0 (ShowImmediately).
  std::int64_t page_disp_mode = 0;
  grenton::runtime::read_int_feature(state, panel_slot, feat::PageDisplayMode, page_disp_mode);
  PanelSlot *ps = ensure_panel_slot(panel_slot);
  start_page_hint(state, ps, new_nr, static_cast<int>(page_disp_mode), gesture_dir);

  // A page change ends the TIMEOUT message and any running drawing window (the TIMEOUT text stays
  // "until the next DisplayContent or page change"); the new page arms its own window below.
  if (ps != nullptr)
  {
    ps->freedraw_timeout_armed = false;
    ps->freedraw_timeout       = false;
  }

  // OnDraw (PANEL_PAGE event 2, manual l. 791 / l. 985):
  // "after entering the given page ... Generation only in freedraw mode"
  // "For page type Buttons, the On Draw event is not generated."
  if (new_nr >= 1 && new_nr <= count)
  {
    std::int64_t new_page_type = 0;
    grenton::runtime::read_int_feature(state, page_slots[new_nr - 1], kPageFeatPageType, new_page_type);
    if (new_page_type == 3)
    {
      raise_page_draw(state, page_slots[new_nr - 1]);
      start_freedraw_timeout(ps);
    }
  }

  return true;
}

// Advances to the next active page (PageType != 0), wrapping around.
// Called by PANEL execute method 27 (SetNextPage) and by thermostat arrow button navigation.
bool panel_set_next_page(lua_State *state, int slot)
{
  std::int64_t types[kPanelPageCount] = {};
  read_page_types(state, types);
  const std::int64_t cur = module_page(state, slot);
  const int nxt = next_active_page(static_cast<int>(cur), types);
  return do_page_change(state, slot, static_cast<int>(cur), nxt);
}

// ---------------------------------------------------------------------------
// SetPageNr / set(17) (method_set_page IMG 0xae652 + module page_set_nr): v = (uint8)d2uiz(luaL_checknumber(3));
// the module ignores 0, numbers above the page count, the current page and a page of PageType 0; otherwise the
// page changes with its events and hint.  The CLU itself stores nothing (the page number follows the change).
static void set_page_by_number(lua_State *state, int slot)
{
  const auto nr = static_cast<std::uint8_t>(clu_d2uiz(luaL_checknumber(state, 3)));
  if (nr == 0u || nr > kPanelPageCount)
  {
    return;
  }
  std::int64_t types[kPanelPageCount] = {};
  read_page_types(state, types);
  if (types[nr - 1] == 0)
  {
    return;
  }
  const std::int64_t cur = module_page(state, slot);
  do_page_change(state, slot, static_cast<int>(cur), nr);
}

// Gesture icon set (method_set_gesture_icon_*, IMG 0xae46e): luaL_checklstring; longer than 9 characters ->
// 0 results and nothing stored; else stored and nil.
static int set_gesture_icon(lua_State *state, int slot, int index)
{
  const char *txt = luaL_checklstring(state, 3, nullptr);
  if (std::strlen(txt) > kGestureIconMax)
  {
    return 0;
  }
  grenton::runtime::write_str_feature(state, slot, index, txt);
  lua_pushnil(state);
  return 1;
}

// Stored value of numeric PANEL setter `index` for the checked number `v` (the CLU cast of that setter).
static std::int64_t panel_numeric_value(int index, double v)
{
  switch (index)
  {
  case feat::ProximitySens:
  case feat::ProximityTimeout:
    return clu_d2uiz(v);
  case feat::BuzzerValue:
  case feat::Vibra:
    return clu_d2uiz(v) != 0u ? 1 : 0;
  case feat::GestureMode:
  case feat::GestureSens:
    return static_cast<std::uint8_t>(clu_d2uiz(v));
  default:
    // PageDisplayMode, ButtonsLEDMode, PageControlMode, GestureDisplayMode: (uint8)d2iz.
    return static_cast<std::uint8_t>(clu_d2iz(v));
  }
}

// True for the PANEL indexes whose setter stores a number (10, 11, 13-16, 18-21).
static bool is_numeric_setter(int index)
{
  return index == feat::ProximitySens || index == feat::ProximityTimeout ||
         (index >= feat::BuzzerValue && index <= feat::GestureSens) ||
         (index >= feat::PageDisplayMode && index <= feat::GestureDisplayMode);
}

// PANEL obj:set(index, v) and the execute aliases: the CLU setter of `index`.  Returns the result count; -1 for an
// index without a setter (0-3, 8, 9, 12 and outside the table: the host answers nil like the CLU).
static int write_panel_results(lua_State *state, int index)
{
  const int slot = grenton::runtime::self_slot(state);
  if (index >= feat::GestureIconUp && index <= feat::GestureIconRight)
  {
    return set_gesture_icon(state, slot, index);
  }
  if (index == feat::PageNr)
  {
    set_page_by_number(state, slot);
  }
  else if (is_numeric_setter(index))
  {
    const std::int64_t value = panel_numeric_value(index, luaL_checknumber(state, 3));
    if (index == feat::Vibra)
    {
      // Hidden feature without a host cell: kept in the PANEL state (I-11, stored only).
      PanelSlot *ps = ensure_panel_slot(slot);
      if (ps != nullptr)
      {
        ps->vibra = static_cast<std::uint8_t>(value);
      }
    }
    else
    {
      grenton::runtime::write_int_feature(state, slot, index, value);
      if (index == feat::ButtonsLEDMode)
      {
        // The CLU sends the value to the module, which keeps it for its LEDs.
        PanelSlot *ps = ensure_panel_slot(slot);
        if (ps != nullptr)
        {
          ps->module_led_mode = static_cast<std::uint8_t>(value);
        }
      }
    }
  }
  else
  {
    return -1;
  }
  lua_pushnil(state);
  return 1;
}

// PANEL obj:get(index) for the hidden Vibra (14): the stored 0 / 1, 0 before any set.  -1 for every other index
// (the host cell answers).
static int read_panel_results(lua_State *state, int index)
{
  if (index != feat::Vibra)
  {
    return -1;
  }
  const PanelSlot *ps = get_panel_slot(grenton::runtime::self_slot(state));
  lua_pushinteger(state, ps != nullptr ? ps->vibra : 0);
  return 1;
}

// ---------------------------------------------------------------------------
// Individual handler functions for PANEL execute methods that are not setter aliases.
// Each handler takes (state, slot, ps) where ps may be nullptr for methods that
// do not need per-slot state.  All return void; execute_panel() pushes nil after.
// Handlers are dispatched through kPanelHandlerTable (below).

// SwitchOnDisplay (0): ask the LCD to wake up via the display hook.
// display_on and OnDisplayOn follow from the LCD state change (operator 2026-10-12, Z-138).
static void handle_switch_on_display(lua_State * /*state*/, int /*slot*/, PanelSlot * /*ps*/)
{
  if (s_panel_display_hook != nullptr)
  {
    s_panel_display_hook(true);
  }
}

// ShowButtons (1): switch display mode to buttons.
static void handle_show_buttons(lua_State * /*state*/, int /*slot*/, PanelSlot *ps)
{
  if (ps != nullptr)
  {
    ps->display_mode = 0u; // buttons
  }
}

// ClearScreen (2): empties the drawing list buffer and resets the overflow flag.
// Manual l. 522: ClearScreen "Cleans the display content in freedraw mode".
static void handle_clear_screen(lua_State * /*state*/, int /*slot*/, PanelSlot *ps)
{
  if (ps != nullptr && ps->drawing_list != nullptr)
  {
    draw_list_clear(*ps->drawing_list);
    ps->freedraw_overflow = false;
  }
}

// One FreeDraw byte argument like the CLU draw methods: luaL_checknumber (a Lua error for a missing or non-number
// argument) and __aeabi_d2uiz cut to uint8 (method_gui_draw_point and the others, 5.15.24 IMG 0xae28c-0xae834, Z-208).
static std::uint8_t draw_byte(lua_State *state, int index)
{
  return static_cast<std::uint8_t>(clu_d2uiz(luaL_checknumber(state, index)));
}

// FreeDraw colour of the module: 0 black, 1 white, 2 XOR; a value above 2 is drawn as 1 (screens.md, Colours).
static std::uint8_t draw_colour(std::uint8_t c)
{
  return c > 2 ? 1u : c;
}

// Appends `cmd` to the drawing list of `ps`; a missing list does nothing, a full list drops the command and sets
// freedraw_overflow.
static void append_draw(PanelSlot *ps, const DrawCommand &cmd)
{
  if (ps == nullptr || ps->drawing_list == nullptr)
  {
    return;
  }
  if (!draw_list_append(*ps->drawing_list, cmd))
  {
    ps->freedraw_overflow = true;
  }
}

// Appends a text command: queue op 6 (with `font`, `with_font` true) or op 1 (without a font) of the module; the
// renderer applies the module's font rule (fdraw_exec_next).
static void append_text(PanelSlot *ps, std::uint8_t x, std::uint8_t y, const char *text, std::uint8_t font,
                        bool with_font)
{
  DrawCommand cmd{};
  cmd.kind = DrawCmdKind::PrintText;
  cmd.x    = x;
  cmd.y    = y;
  cmd.p2   = font;
  cmd.p3   = with_font ? 1u : 0u;
  // The CLU frame carries at most 15 characters (kCluDrawTextMax, Z-829).
  core_text::copy_bounded(cmd.text, text, kCluDrawTextMax);
  cmd.text[kCluDrawTextMax] = '\0';
  append_draw(ps, cmd);
}

// PrintText (3): x, y (bytes), txt (luaL_checklstring), optional font (byte when argument 6 is present: the CLU sends
// the text with the font, op 6, else without one, op 1).  IMG 0xae28c.
static void handle_print_text(lua_State *state, int /*slot*/, PanelSlot *ps)
{
  const std::uint8_t x   = draw_byte(state, 3);
  const std::uint8_t y   = draw_byte(state, 4);
  const char        *txt = luaL_checklstring(state, 5, nullptr);
  const bool         with_font = lua_type(state, 6) != LUA_TNONE;
  const std::uint8_t font      = with_font ? draw_byte(state, 6) : 0u;
  append_text(ps, x, y, txt, font, with_font);
}

// PrintFloat (20): x, y (bytes), num, precision (d2uiz), optional font (byte, 0 when absent); the CLU formats the text
// itself (precision 0: "%d" of d2iz, 1: "%.1f", other: "%.2f") and sends it as a text with the font.  IMG 0xae1a0.
static void handle_print_float(lua_State *state, int /*slot*/, PanelSlot *ps)
{
  const std::uint8_t  x         = draw_byte(state, 3);
  const std::uint8_t  y         = draw_byte(state, 4);
  const double        num       = luaL_checknumber(state, 5);
  const std::uint32_t precision = clu_d2uiz(luaL_checknumber(state, 6));
  const std::uint8_t  font      = lua_type(state, 7) != LUA_TNONE ? draw_byte(state, 7) : 0u;
  char text[kPrintFloatTextCap];
  print_float_text(num, precision, text, sizeof text);
  append_text(ps, x, y, text, font, true);
}

// DrawLine (4): x, y, xe, ye, color – five bytes.  IMG 0xae386.
static void handle_draw_line(lua_State *state, int /*slot*/, PanelSlot *ps)
{
  const std::uint8_t x     = draw_byte(state, 3);
  const std::uint8_t y     = draw_byte(state, 4);
  const std::uint8_t xe    = draw_byte(state, 5);
  const std::uint8_t ye    = draw_byte(state, 6);
  const std::uint8_t color = draw_colour(draw_byte(state, 7));
  DrawCommand cmd{};
  cmd.kind = DrawCmdKind::DrawLine;
  cmd.x    = x;
  cmd.y    = y;
  cmd.xe   = xe;
  cmd.ye   = ye;
  cmd.p2   = color;
  append_draw(ps, cmd);
}

// DrawBox (30): x, y, w, h, color – five bytes (IMG 0xae7a8).
// w and h are width/height (XML: w 1–127, h 1–63); stored in cmd.xe/cmd.ye.
// Filled drawing; filled vs outline is not documented – hypothesis Z-144.
static void handle_draw_box(lua_State *state, int /*slot*/, PanelSlot *ps)
{
  const std::uint8_t x     = draw_byte(state, 3);
  const std::uint8_t y     = draw_byte(state, 4);
  const std::uint8_t w     = draw_byte(state, 5);
  const std::uint8_t h     = draw_byte(state, 6);
  const std::uint8_t color = draw_colour(draw_byte(state, 7));
  DrawCommand cmd{};
  cmd.kind = DrawCmdKind::DrawBox;
  cmd.x    = x;
  cmd.y    = y;
  cmd.xe   = w; // width stored in xe
  cmd.ye   = h; // height stored in ye
  cmd.p2   = color;
  append_draw(ps, cmd);
}

// DrawPoint (5): x, y, color – three bytes (method_gui_draw_point, IMG 0xae412).
static void handle_draw_point(lua_State *state, int /*slot*/, PanelSlot *ps)
{
  const std::uint8_t x     = draw_byte(state, 3);
  const std::uint8_t y     = draw_byte(state, 4);
  const std::uint8_t color = draw_colour(draw_byte(state, 5));
  DrawCommand cmd{};
  cmd.kind = DrawCmdKind::DrawPoint;
  cmd.x    = x;
  cmd.y    = y;
  cmd.p2   = color;
  append_draw(ps, cmd);
}

// DrawIcon (6): x, y (bytes), icon name (luaL_checklstring) – method_gui_draw_icon, IMG 0xae31c.
static void handle_draw_icon(lua_State *state, int /*slot*/, PanelSlot *ps)
{
  const std::uint8_t x    = draw_byte(state, 3);
  const std::uint8_t y    = draw_byte(state, 4);
  const char        *name = luaL_checklstring(state, 5, nullptr);
  DrawCommand cmd{};
  cmd.kind = DrawCmdKind::DrawIcon;
  cmd.x    = x;
  cmd.y    = y;
  // The CLU frame carries at most 15 characters of the name (kCluDrawTextMax, Z-829).
  core_text::copy_bounded(cmd.text, name, kCluDrawTextMax);
  cmd.text[kCluDrawTextMax] = '\0';
  append_draw(ps, cmd);
}

// DisplayContent (7): copies drawing buffer → shown buffer, bumps freedraw_gen,
// sets display mode 1.
// Manual l. 562: DisplayContent "Displays the contents of the graphical memory buffer.
// Changes the display mode to freedraw".
// Ends the 2000 ms OnDraw timeout window (manual 5.8, l. 1024).
static void handle_display_content(lua_State * /*state*/, int /*slot*/, PanelSlot *ps)
{
  if (ps != nullptr)
  {
    ps->display_mode           = 1u; // freedraw
    ps->freedraw_timeout_armed = false;
    ps->freedraw_timeout       = false;
    if (ps->drawing_list != nullptr && ps->shown_list != nullptr)
    {
      draw_list_copy(*ps->shown_list, *ps->drawing_list);
      ps->freedraw_gen += 1u;
    }
  }
}

// SetBeep (21): four luaL_checknumber arguments (frequency, duration, volume, 4th), each d2iz and sent as
// uint16 / uint16 / uint16 / uint8 (IMG 0xae5de).  The module ignores a volume of 0 and limits the duration to
// 20000 ms.  No buzzer on board (I-10): the counter and duration drive the visual beep cue of the ui task.
static void handle_set_beep(lua_State *state, int /*slot*/, PanelSlot *ps)
{
  luaL_checknumber(state, 3); // frequency: checked; the module clamps it, the cue does not use it
  const auto duration = static_cast<std::uint16_t>(clu_d2iz(luaL_checknumber(state, 4)));
  const auto volume = static_cast<std::uint16_t>(clu_d2iz(luaL_checknumber(state, 5)));
  luaL_checknumber(state, 6); // 4th argument: checked like the CLU, unused by the module
  if (ps == nullptr || volume == 0u)
  {
    return;
  }
  ps->beep_counter    += 1u;
  ps->beep_duration_ms = duration < kBeepMaxDurationMs ? duration : kBeepMaxDurationMs;
}

// SetNextPage (27): advance to the next active page (PageType ≠ 0), wrapping.
static void handle_set_next_page(lua_State *state, int slot, PanelSlot * /*ps*/)
{
  panel_set_next_page(state, slot);
}

// SetPrevPage (28): go back to the previous active page, wrapping.
static void handle_set_prev_page(lua_State *state, int slot, PanelSlot * /*ps*/)
{
  std::int64_t types[kPanelPageCount] = {};
  read_page_types(state, types);
  const std::int64_t cur = module_page(state, slot);
  const int prv = prev_active_page(static_cast<int>(cur), types);
  do_page_change(state, slot, static_cast<int>(cur), prv);
}

// Draw (29): trigger OnDraw on the current page – only when display is on
// and PageType is 3 (manual 5.8, l. 791, l. 985).
static void handle_draw(lua_State *state, int slot, PanelSlot *ps)
{
  if (ps == nullptr || !ps->display_on) { return; }
  const std::int64_t cur = module_page(state, slot);
  int page_slots[kPanelPageCount];
  const int count = grenton::runtime::collect_class_slots(state, kClassPanelPage,
                                                          page_slots, kPanelPageCount);
  const int pidx = static_cast<int>(cur) - 1;
  if (pidx >= 0 && pidx < count)
  {
    std::int64_t ptype = 0;
    grenton::runtime::read_int_feature(state, page_slots[pidx], kPageFeatPageType, ptype);
    if (ptype == 3)
    {
      raise_page_draw(state, page_slots[pidx]);
      start_freedraw_timeout(ps);
    }
  }
}

// StartCleaningMode (31): s = (uint8)d2iz(luaL_checknumber(3)) seconds (IMG 0xae835); the module replaces a running
// cleaning with the new one and 0 ends it (panel_start_cleaning); the end re-evaluates the keys touched meanwhile.
// Without a clock nothing can expire, so a start is not armed then.
static void handle_start_cleaning_mode(lua_State *state, int /*slot*/, PanelSlot *ps)
{
  const auto duration_s = static_cast<std::uint8_t>(clu_d2iz(luaL_checknumber(state, 3)));
  if (ps == nullptr)
  {
    return;
  }
  if (duration_s == 0u)
  {
    ps->cleaning_end_ms = 0u;
    reevaluate_buttons_after_cleaning(state);
  }
  else if (s_panel_now_ms != nullptr)
  {
    ps->cleaning_end_ms = s_panel_now_ms() + duration_s * kMsPerSecond;
  }
}

// ---------------------------------------------------------------------------
// Dispatch table for PANEL execute methods.
// Each entry maps a method index to its handler.
// An index not present in the table returns nil without error (CLU: unknown method).
using PanelHandler = void (*)(lua_State *, int slot, PanelSlot *);
struct PanelHandlerEntry
{
  int          index;
  PanelHandler handler;
};

// constexpr table: {method_index, handler_function}.
// Source indexes: kFw0Obj1Methods[] in module_SMART_PANEL_FM_4_fv07_03.h.
constexpr PanelHandlerEntry kPanelHandlerTable[] = {
  { meth::SwitchOnDisplay,   handle_switch_on_display   },
  { meth::ShowButtons,       handle_show_buttons        },
  { meth::ClearScreen,       handle_clear_screen        },
  { meth::PrintText,         handle_print_text          },
  { meth::DrawLine,          handle_draw_line           },
  { meth::DrawPoint,         handle_draw_point          },
  { meth::DrawIcon,          handle_draw_icon           },
  { meth::DisplayContent,    handle_display_content     },
  { meth::PrintFloat,        handle_print_float         },
  { meth::SetBeep,           handle_set_beep            },
  { meth::SetNextPage,       handle_set_next_page       },
  { meth::SetPrevPage,       handle_set_prev_page       },
  { meth::Draw,              handle_draw                },
  { meth::DrawBox,           handle_draw_box            },
  { meth::StartCleaningMode, handle_start_cleaning_mode },
};
constexpr int kPanelHandlerTableSize =
    static_cast<int>(sizeof(kPanelHandlerTable) / sizeof(kPanelHandlerTable[0]));

// Execute methods that are the CLU setters of a feature (method table IMG 0x21bbc): {method, feature}.
struct PanelSetterAlias
{
  int method;
  int feature;
};
constexpr PanelSetterAlias kPanelSetterAliases[] = {
  {12, feat::GestureIconUp},   {13, feat::GestureIconDown},    {14, feat::GestureIconLeft},
  {15, feat::GestureIconRight}, {18, feat::ProximitySens},     {19, feat::ProximityTimeout},
  {22, feat::PageNr},          {23, feat::PageDisplayMode},    {24, feat::ButtonsLEDMode},
  {25, feat::PageControlMode}, {26, feat::GestureDisplayMode},
};

// Feature whose setter execute method `method_index` calls, or -1 when the method is not a setter alias.
static int alias_feature(int method_index)
{
  for (const PanelSetterAlias &alias : kPanelSetterAliases)
  {
    if (alias.method == method_index)
    {
      return alias.feature;
    }
  }
  return -1;
}

// Returns the handler for the given method index, or nullptr when not found.
// Used by execute_panel() and by test_smartpanel_panel coverage tests (has_panel_handler()).
static PanelHandler find_panel_handler(int method_index)
{
  for (int i = 0; i < kPanelHandlerTableSize; ++i)
  {
    if (kPanelHandlerTable[i].index == method_index)
    {
      return kPanelHandlerTable[i].handler;
    }
  }
  return nullptr;
}

// ---------------------------------------------------------------------------
// PANEL execute callback: setter aliases go to write_panel_results (their result count, e.g. 0 for a long gesture
// icon), the other methods to kPanelHandlerTable and answer nil.
// Stack on entry: 1=self(userdata), 2=method_index, 3..=arguments.
// An unknown method index (8-11, 16, 17, 32+) returns nil and changes nothing (nil entries of the CLU table).
static int execute_panel(lua_State *state)
{
  const int slot   = grenton::runtime::self_slot(state);
  const int method = static_cast<int>(luaL_checkinteger(state, 2));
  const int feature = alias_feature(method);
  if (feature >= 0)
  {
    const int results = write_panel_results(state, feature);
    if (results >= 0)
    {
      return results;
    }
  }
  PanelSlot *ps    = (slot >= 0) ? ensure_panel_slot(slot) : nullptr;

  const PanelHandler h = find_panel_handler(method);
  if (h != nullptr)
  {
    h(state, slot, ps);
  }
  // Unknown index: return nil without error (CLU: unknown method is silently ignored).

  lua_pushnil(state);
  return 1;
}

// ===========================================================================
// Public API (out of anonymous scope so they can be declared in panel.h)
// ===========================================================================

// Registers the now_ms callback for the cleaning mode clock and hint timer.
// Called from src/ at grenton task startup (dependency injection).
void register_panel_clock(std::uint32_t (*now_ms)())
{
  s_panel_now_ms = now_ms;
}

// Injects the page-change / gesture hint display duration (ms).
// Must be called from src/ before any script loads (before any gesture or page change).
// The module value is 500 ms (Z-192, cfg::kPanelHintDurationMs).
void register_panel_hint_duration(std::uint32_t hint_ms)
{
  s_hint_duration_ms = hint_ms;
}

// Returns the PanelSlot for the given Vm slot, or nullptr.
// Called by src/grenton/smartpanel_snap.cpp to read display/draw-list state.
PanelSlot *get_panel_slot(int vm_slot)
{
  for (int i = 0; i < s_panel_count; ++i)
  {
    if (s_panel_slot_ids[i] == vm_slot)
    {
      return s_panel_slot_ptrs[i];
    }
  }
  return nullptr;
}

// Fires the gesture event and optionally changes page (PageControlMode == 1).
// Also starts the gesture-display hint when GestureDisplayMode == 1 (Z-116).
// Skipped while cleaning mode is active (StartCleaningMode blocks gestures).
// `dir`: 0=Up, 1=Down, 2=Left, 3=Right (matches GestureDir enum).
void on_gesture(lua_State *state, int panel_slot, int dir_int)
{
  if (dir_int < 0 || dir_int > 3) { return; }
  // Block while cleaning mode is active for this slot.
  if (s_panel_now_ms != nullptr)
  {
    const PanelSlot *ps = get_panel_slot(panel_slot);
    if (ps != nullptr && is_cleaning_active(ps->cleaning_end_ms, s_panel_now_ms()))
    {
      return;
    }
  }
  const GestureDir dir = static_cast<GestureDir>(dir_int);

  std::int64_t gesture_mode = 0;
  grenton::runtime::read_int_feature(state, panel_slot, feat::GestureMode, gesture_mode);
  if (!gesture_is_allowed(dir, gesture_mode))
  {
    return;
  }

  // Fire OnGestureUp/Down/Left/Right.
  constexpr int kEvts[4] = {evt::GestureUp, evt::GestureDown, evt::GestureLeft, evt::GestureRight};
  grenton::runtime::raise_event(state, panel_slot, kEvts[dir_int]);

  // Start gesture-display hint when GestureDisplayMode == 1 (show the gesture icon).
  std::int64_t gest_disp_mode = 0;
  grenton::runtime::read_int_feature(state, panel_slot, feat::GestureDisplayMode, gest_disp_mode);
  PanelSlot *ps = ensure_panel_slot(panel_slot);
  start_gesture_hint(ps, dir_int, static_cast<int>(gest_disp_mode));

  // PageControlMode == 1: Left/Right also navigate pages.
  // Pass dir_int so the page-change hint can use the gesture direction.
  std::int64_t page_ctrl = 0;
  grenton::runtime::read_int_feature(state, panel_slot, feat::PageControlMode, page_ctrl);
  if (page_ctrl == 1)
  {
    if (dir == GestureDir::Right)
    {
      std::int64_t types[kPanelPageCount] = {};
      read_page_types(state, types);
      const std::int64_t cur = module_page(state, panel_slot);
      do_page_change(state, panel_slot, static_cast<int>(cur),
                     next_active_page(static_cast<int>(cur), types), dir_int);
    }
    else if (dir == GestureDir::Left)
    {
      std::int64_t types[kPanelPageCount] = {};
      read_page_types(state, types);
      const std::int64_t cur = module_page(state, panel_slot);
      do_page_change(state, panel_slot, static_cast<int>(cur),
                     prev_active_page(static_cast<int>(cur), types), dir_int);
    }
  }
}

// Called when a touch is detected; fires OnProximityDetect only.
// display_on is now driven by the LCD state, not by touches (operator 2026-10-12, Z-138).
// Skipped while cleaning mode is active (StartCleaningMode blocks touch presence events).
void on_touch_presence(lua_State *state, int panel_slot, std::uint32_t now_ms)
{
  PanelSlot *ps = ensure_panel_slot(panel_slot);
  if (ps == nullptr) { return; }
  // Block touch presence events while cleaning mode is active.
  if (is_cleaning_active(ps->cleaning_end_ms, now_ms))
  {
    return;
  }
  // Keep last_touch_ms so ProximityTimeout remains readable/settable.
  ps->last_touch_ms = now_ms;
  grenton::runtime::raise_event(state, panel_slot, evt::ProximityDetect);
}

// Clears the page-change / gesture hint when its display time has elapsed.
// Only active when hint_end_ms != 0 (i.e., s_hint_duration_ms was set).
// Resets hint_kind to None after expiry.
void tick_panel_hint(int panel_slot, std::uint32_t now_ms)
{
  PanelSlot *ps = get_panel_slot(panel_slot);
  if (ps == nullptr || ps->hint_kind == PanelHintKind::None) { return; }
  if (ps->hint_end_ms == 0u) { return; } // no expiry set (no duration registered)
  // Expired when now_ms has passed hint_end_ms (handles 32-bit wrap).
  if (static_cast<std::int32_t>(now_ms - ps->hint_end_ms) >= 0)
  {
    ps->hint_kind   = PanelHintKind::None;
    ps->hint_end_ms = 0u;
  }
}

// Ticks the hint timer for all registered PANEL slots.
// Called from the grenton task loop so the hint clears without needing the panel vm_slot.
void tick_all_panel_hints(std::uint32_t now_ms)
{
  for (int i = 0; i < s_panel_count; ++i)
  {
    tick_panel_hint(s_panel_slot_ids[i], now_ms);
  }
}

// Synchronises display_on for all known PANEL slots with the LCD power state.
// Called from the grenton task loop every tick and once after a script load.
void tick_all_panel_displays(lua_State *state, bool lcd_on)
{
  for (int i = 0; i < s_panel_count; ++i)
  {
    tick_panel_display(state, s_panel_slot_ids[i], lcd_on);
  }
}

// Synchronises display_on with the LCD power state; fires events only on change.
// lcd_on = true (Active) or false (ScreenOff/other).  Called every grenton-task tick
// and once after a script load so the initial state is set immediately (Z-138).
// Raises OnDraw on wake / load when the current page is FreeDraw (PageType 3, manual l. 791).
void tick_panel_display(lua_State *state, int panel_slot, bool lcd_on)
{
  PanelSlot *ps = ensure_panel_slot(panel_slot);
  if (ps == nullptr) { return; }
  if (ps->display_on == lcd_on) { return; } // no change, no event
  ps->display_on = lcd_on;
  if (lcd_on)
  {
    grenton::runtime::raise_event(state, panel_slot, evt::DisplayOn);
    // Manual l. 791: OnDraw "after entering the given page or when calling the Draw
    // method and wake up ... Generation only in freedraw mode"
    const std::int64_t cur = module_page(state, panel_slot);
    int page_slots[kPanelPageCount];
    const int count = grenton::runtime::collect_class_slots(state, kClassPanelPage,
                                                            page_slots, kPanelPageCount);
    const int pidx = static_cast<int>(cur) - 1;
    if (pidx >= 0 && pidx < count)
    {
      std::int64_t ptype = 0;
      grenton::runtime::read_int_feature(state, page_slots[pidx], kPageFeatPageType, ptype);
      if (ptype == 3)
      {
        raise_page_draw(state, page_slots[pidx]);
        start_freedraw_timeout(ps);
      }
    }
  }
  else
  {
    grenton::runtime::raise_event(state, panel_slot, evt::DisplayOff);
  }
}

// Ends the FreeDraw drawing window when elapsed (2000 ms, manual 5.8); checked wrap-safely.  On expiry with the CLU
// (this task runs only while the script runs) the module 7.0.6 queues DisplayContent itself, so what was drawn so
// far is shown, and beeps 100 ms (ui_task); it shows its timeout text screen only with the link lost, which the
// renderer draws from no_clu_sign.  Sets freedraw_timeout (the window expired) and counts the beep.
void tick_panel_freedraw_timeout(int panel_slot, std::uint32_t now_ms)
{
  PanelSlot *ps = get_panel_slot(panel_slot);
  if (ps == nullptr || !ps->freedraw_timeout_armed) { return; }
  if (static_cast<std::int32_t>(now_ms - ps->freedraw_timeout_end_ms) >= 0)
  {
    ps->freedraw_timeout_armed = false;
    ps->freedraw_timeout       = true;
    ps->display_mode           = 1u; // as DisplayContent
    if (ps->drawing_list != nullptr && ps->shown_list != nullptr)
    {
      draw_list_copy(*ps->shown_list, *ps->drawing_list);
      ps->freedraw_gen += 1u;
    }
    ps->beep_counter    += 1u;
    ps->beep_duration_ms = kFreeDrawTimeoutBeepMs;
  }
}

// Ticks the FreeDraw timeout for all registered PANEL slots.
void tick_all_panel_freedraw_timeouts(std::uint32_t now_ms)
{
  for (int i = 0; i < s_panel_count; ++i)
  {
    tick_panel_freedraw_timeout(s_panel_slot_ids[i], now_ms);
  }
}

// Frees every PANEL slot and its FreeDraw lists on script reload.  The FreeDraw generation of the
// next slots continues after the highest one freed, so a snapshot copy sees the emptied list as new.
void reset_panel_state()
{
  for (int i = 0; i < s_panel_count; ++i)
  {
    PanelSlot *ps = s_panel_slot_ptrs[i];
    if (ps == nullptr)
    {
      continue;
    }
    if (ps->freedraw_gen + 1u > s_next_freedraw_gen)
    {
      s_next_freedraw_gen = ps->freedraw_gen + 1u;
    }
    release_draw_list(ps->drawing_list, kDrawListName);
    release_draw_list(ps->shown_list, kShownListName);
    ps->~PanelSlot();
    object_table::release_block(ps, sizeof(PanelSlot), kPanelSlotName);
    s_panel_slot_ptrs[i] = nullptr;
    s_panel_slot_ids[i] = 0;
  }
  s_panel_count = 0;
}

// Returns true when any registered PANEL slot has a FreeDraw command overflow.
bool is_any_panel_freedraw_overflow()
{
  for (int i = 0; i < s_panel_count; ++i)
  {
    const PanelSlot *ps = s_panel_slot_ptrs[i];
    if (ps != nullptr && ps->freedraw_overflow)
    {
      return true;
    }
  }
  return false;
}

// Returns true when cleaning mode is active for `vm_slot` at `now_ms`.
// Called by smartpanel_objects.cpp::apply_button_input_impl() to block presses.
bool is_panel_cleaning_active(int vm_slot, std::uint32_t now_ms)
{
  const PanelSlot *ps = get_panel_slot(vm_slot);
  if (ps == nullptr) { return false; }
  return is_cleaning_active(ps->cleaning_end_ms, now_ms);
}

// Returns true when any known PANEL slot is in cleaning mode at the time returned by
// s_panel_now_ms().  Called by apply_button_input_impl() where now_ms is not passed in.
// Returns false when the clock hook is not injected (native tests without PSRAM).
bool is_any_panel_cleaning_active()
{
  if (s_panel_now_ms == nullptr)
  {
    return false;
  }
  const std::uint32_t now = s_panel_now_ms();
  for (int i = 0; i < s_panel_count; ++i)
  {
    const PanelSlot *ps = s_panel_slot_ptrs[i];
    if (ps != nullptr && is_cleaning_active(ps->cleaning_end_ms, now))
    {
      return true;
    }
  }
  return false;
}

// Expires cleaning_end_ms for each slot whose deadline has passed.
// Must be called once per grenton-task tick so snap_should_publish detects the change.
void tick_cleaning_mode(std::uint32_t now_ms)
{
  for (int i = 0; i < s_panel_count; ++i)
  {
    PanelSlot *ps = s_panel_slot_ptrs[i];
    if (ps != nullptr && ps->cleaning_end_ms != 0u &&
        !is_cleaning_active(ps->cleaning_end_ms, now_ms))
    {
      // Deadline passed: clear so the snapshot reflects cleaning mode ended.
      ps->cleaning_end_ms = 0u;
    }
  }
}

// Stores the LCD power hook injected from src/.
void register_panel_display_hook(void (*hook)(bool on))
{
  s_panel_display_hook = hook;
}

// First page report of the emulated module (CLU analyze_display_events N:128802): a PANEL whose PageNr is still
// 0 gets the module's start page and OnPageChange (hipoteza Z-207 H-1: only OnPageChange, no PANEL_PAGE events).
void panel_module_page_reports(lua_State *state)
{
  int slots[kMaxPanels];
  const int count = grenton::runtime::collect_class_slots(state, kClassPanel, slots, kMaxPanels);
  for (int i = 0; i < count; ++i)
  {
    std::int64_t page = 0;
    if (grenton::runtime::read_int_feature(state, slots[i], feat::PageNr, page) && page == 0)
    {
      grenton::runtime::write_int_feature(state, slots[i], feat::PageNr, kModuleStartPage);
      grenton::runtime::raise_event(state, slots[i], evt::PageChange);
    }
  }
}

// ButtonsLEDMode the emulated module uses for its LEDs: the last value the CLU sent, its default 1 before that.
std::uint8_t panel_module_led_mode(int vm_slot)
{
  const PanelSlot *ps = get_panel_slot(vm_slot);
  return ps != nullptr ? ps->module_led_mode : kModuleDefaultLedMode;
}

// Returns true when `method_index` is a setter alias or has a handler in kPanelHandlerTable.
// Used by the test_smartpanel_panel coverage test to verify every XML "execute" entry is handled.
bool has_panel_handler(int method_index)
{
  return alias_feature(method_index) >= 0 || find_panel_handler(method_index) != nullptr;
}

// Wires execute, write_results and push_results callbacks into the ClassPlugin for PANEL (class 29).
void configure_panel_plugin(grenton::runtime::ClassPlugin &plugin)
{
  plugin.execute       = &execute_panel;
  plugin.write_results = &write_panel_results;
  plugin.push_results  = &read_panel_results;
}

} // namespace smartpanel

#pragma once

// PANEL (class 29) plugin interface.
// Provides configure_panel_plugin(), which wires the execute, setter (write_results), getter (push_results) and
// seed callbacks on the ClassPlugin for PANEL (class 29), like CLU 5.15.24.
//
// Host-API entry points (called by the grenton task in src/):
//   on_gesture()            – fires gesture events; with PageControlMode 1 also changes page.
//                             Skipped while cleaning mode is active.
//   on_touch_presence()     – fires ProximityDetect only (does not change display_on).
//                             Skipped while cleaning mode is active.
//   tick_all_panel_displays() – called each tick; mirrors the LCD state into display_on
//                               and fires OnDisplayOn / OnDisplayOff on changes.
//   tick_cleaning_mode()    – called each tick; expires cleaning_end_ms when the deadline passes.
//   reset_panel_state()     – called on script reload.
//   is_any_panel_cleaning_active() – called by apply_button_input_impl() to block presses.
//   register_panel_clock()  – injects the now_ms clock from src/ (for StartCleaningMode).
//   register_panel_display_hook() – injects the LCD wake callback for SwitchOnDisplay.
//   get_panel_slot()        – returns runtime state for snapshot publishing.
//
// Display model (operator decision 2026-10-12, Z-138):
//   display_on mirrors the LCD power state (Active = on, ScreenOff/other = off).
//   SwitchOnDisplay calls the injected display hook to wake the LCD (no "switch off" in the module XML);
//   the actual display_on change and events are driven by the LCD state change from src/.
//   ProximityTimeout is kept readable/settable but no longer turns the display off.
//
// Thread safety: all functions must be called from the grenton task only.

#include <cstdint>

#include "class_catalog.h"
#include "smartpanel_panel.h"

struct lua_State;

namespace smartpanel
{

// Per-slot PANEL runtime state.  Exposed here so that src/grenton/smartpanel_snap.cpp
// can read display state and the draw list directly (snapshot publishing).
// Members are written only from the grenton task; the ui task reads a snapshot copy.
struct PanelSlot
{
  bool          display_on      = false; // OLED is active
  std::uint32_t last_touch_ms   = 0u;   // last touch (proximity) timestamp
  std::uint32_t cleaning_end_ms = 0u;   // cleaning mode expiry (0 = not active)
  // Beep counter: incremented on every SetBeep call. The ui task starts a
  // FeedbackWindow on each counter change (edge detection replaces the old bool flag).
  // beep_duration_ms: duration of the latest SetBeep with a volume (uint16, at most 20000 ms like the module).
  std::uint32_t beep_counter    = 0u;   // monotonically increasing on each SetBeep
  std::uint32_t beep_duration_ms = 0u;  // Duration arg of the last SetBeep call
  std::uint8_t  display_mode    = 0u;   // 0 = buttons, 1 = freedraw
  std::uint8_t  vibra           = 0u;   // hidden feature 14 Vibra: 0 / 1, stored only (I-11)
  std::uint8_t  module_led_mode = 1u;   // ButtonsLEDMode of the module: its default 1 until the CLU sends one
  // FreeDraw runtime state.
  std::uint32_t freedraw_gen    = 0u;   // incremented on DisplayContent
  bool          freedraw_overflow = false; // true when drawing command list exceeded 512
  bool          freedraw_timeout  = false; // true when OnDraw timed out (2 s) without DisplayContent
  bool          freedraw_timeout_armed = false; // true while 2000 ms OnDraw window is running
  std::uint32_t freedraw_timeout_end_ms = 0u;   // deadline for FreeDraw drawing
  DrawCmdList  *drawing_list    = nullptr; // commands being recorded (PSRAM, 512 cmds)
  DrawCmdList  *shown_list      = nullptr; // commands published to screen (PSRAM, 512 cmds)
  // Page-change / gesture hint (Z-116).
  // hint_end_ms: monotonic ms when the hint expires (0 = no hint active).
  // Hint duration kPanelHintDurationMs in app_config.h (500 ms of the module, Z-192).
  PanelHintKind hint_kind        = PanelHintKind::None;
  std::uint8_t  hint_gesture_dir = 0u;  // 0=Up 1=Down 2=Left 3=Right
  // Page name for IconOrName mode; sized kPageNameMax+1 (15 chars + NUL, F-79).
  char          hint_text[kPageNameMax + 1u] = {};
  std::uint32_t hint_end_ms     = 0u;  // expiry timestamp (0 = not active)
};

// Wires execute, write_results, push_results and seed callbacks on `plugin` for PANEL (class 29).
// Called from register_plugin() when iterating kObjects.
void configure_panel_plugin(grenton::runtime::ClassPlugin &plugin);

// Injects the LCD wake callback used by SwitchOnDisplay: `hook(true)` wakes the LCD
// (power_manager::Action::Wake).  The bool keeps the hook generic; the plugin only passes true.
// When backlight_external is set the hook logs once and does nothing.
// Must be called from src/ at grenton task startup before any script loads.
void register_panel_display_hook(void (*hook)(bool on));

// Injects the monotonic clock callback used by StartCleaningMode and the hint timer.
// Must be called from src/ at grenton task startup before any script loads.
// Pattern: same as HostClock injection in class_catalog.h.
void register_panel_clock(std::uint32_t (*now_ms)());

// Injects the page-change / gesture hint display duration (in ms).
// The module value is 500 ms (Z-192); the panel passes kPanelHintDurationMs
// from app_config.h.  Must be called from src/ before any script loads.
void register_panel_hint_duration(std::uint32_t hint_ms);

// Returns a pointer to the PanelSlot for the given Vm slot, or nullptr.
// Called by src/grenton/smartpanel_snap.cpp to read display state and draw list.
// Only from the grenton task.
PanelSlot *get_panel_slot(int vm_slot);

// Fires OnGestureUp/Down/Left/Right when the gesture direction is allowed by GestureMode.
// With PageControlMode == 1, Left/Right also trigger page navigation.
// `panel_slot`: Vm slot of the PANEL object.  `dir`: 0=Up, 1=Down, 2=Left, 3=Right.
// Only from the grenton task.
void on_gesture(lua_State *state, int panel_slot, int dir);

// Called when a touch near the panel is detected (replaces the proximity sensor).
// Always fires OnProximityDetect. Does NOT change display_on (A1: display mirrors LCD state).
// `now_ms`: current monotonic time in milliseconds.
// Only from the grenton task.
void on_touch_presence(lua_State *state, int panel_slot, std::uint32_t now_ms);

// Called each grenton-task tick to synchronise display_on with the current LCD state.
// On a 0→1 change fires OnDisplayOn; on a 1→0 change fires OnDisplayOff.
// After a script load, called once with the current lcd_on so the initial state is set
// and OnDisplayOn is raised immediately when the LCD is on (operator 2026-10-12, Z-138).
// `lcd_on`: true when power_manager state is Active, false otherwise.
// Only from the grenton task.
void tick_panel_display(lua_State *state, int panel_slot, bool lcd_on);

// Called each grenton-task tick to clear the page-change / gesture hint when its
// display duration has elapsed.  Clears hint_kind to None when expired.
// `now_ms`: current monotonic time in milliseconds.
// Only from the grenton task.
void tick_panel_hint(int panel_slot, std::uint32_t now_ms);

// Ticks the hint timer for all known PANEL slots.
// Convenience wrapper over tick_panel_hint for the grenton task loop.
// `now_ms`: current monotonic time in milliseconds.
// Only from the grenton task.
void tick_all_panel_hints(std::uint32_t now_ms);

// Ends the FreeDraw drawing window when elapsed (2000 ms, manual 5.8): shows what was drawn so far and counts a
// 100 ms beep, as SmartPanel module 7.0.6 does with the CLU.
// `now_ms`: current monotonic time in milliseconds.
// Only from the grenton task.
void tick_panel_freedraw_timeout(int panel_slot, std::uint32_t now_ms);

// Ticks the FreeDraw timeout for all known PANEL slots.
// `now_ms`: current monotonic time in milliseconds.
// Only from the grenton task.
void tick_all_panel_freedraw_timeouts(std::uint32_t now_ms);

// Synchronises the display_on flag for all known PANEL slots with the LCD power state.
// Convenience wrapper over tick_panel_display for the grenton task loop.
// `lcd_on`: true when power_manager state is Active, false otherwise.
// Only from the grenton task.
void tick_all_panel_displays(lua_State *state, bool lcd_on);

// Resets all per-slot PANEL runtime state.  Called on script reload.
// Only from the grenton task.
void reset_panel_state();

// Returns true when any registered PANEL slot has a FreeDraw command overflow.
// Called by publish_status() to report on the dashboard.
// Only from the grenton task.
bool is_any_panel_freedraw_overflow();

// Returns true when cleaning mode is currently active for `vm_slot` at `now_ms`.
// Called by smartpanel_objects.cpp::apply_button_input_impl() to block button presses.
// Only from the grenton task.
bool is_panel_cleaning_active(int vm_slot, std::uint32_t now_ms);

// Returns true when any known PANEL slot is in cleaning mode at the clock time
// returned by the injected s_panel_now_ms() callback.
// Called by smartpanel_objects.cpp::apply_button_input_impl() where now_ms is not available.
// Returns false when no clock is injected (native-test fallback with no PSRAM).
// Only from the grenton task.
bool is_any_panel_cleaning_active();

// Expires cleaning_end_ms for all known PANEL slots when their deadline has passed.
// Must be called once per grenton-task tick so the snapshot reflects the correct state.
// `now_ms`: current monotonic time in milliseconds.
// Only from the grenton task.
void tick_cleaning_mode(std::uint32_t now_ms);

// Advances to the next active page (PageType != 0), wrapping around (PANEL method 27 SetNextPage).
// Called by PANEL execute method and by thermostat navigation arrow when only 1 thermostat is present.
// `slot`: Vm slot of the PANEL object.
// Returns true when the page was successfully changed.
// Only from the grenton task.
bool panel_set_next_page(lua_State *state, int slot);

// First page report of the emulated module: every PANEL whose PageNr is still 0 (after OBJECT:new) gets the
// module's start page 1 and OnPageChange.  Called on every plugin tick; only from the grenton task.
void panel_module_page_reports(lua_State *state);

// ButtonsLEDMode the emulated module shows for the PANEL at `vm_slot`: the last value the CLU sent, else the
// module default 1.  For the snapshot; only from the grenton task.
std::uint8_t panel_module_led_mode(int vm_slot);

// Returns true when the execute method index is a setter alias or has a handler in kPanelHandlerTable.
// Used by test_smartpanel_panel coverage tests to verify every kFw0Obj1Methods "execute" entry is handled.
// Safe to call from any context (reads only the constexpr table; no Lua or hardware).
bool has_panel_handler(int method_index);

} // namespace smartpanel

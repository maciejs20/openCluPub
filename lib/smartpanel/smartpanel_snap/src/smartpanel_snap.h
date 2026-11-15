#pragma once

// SmartPanel snapshot data structures shared between the grenton task (src/) and the
// ui task (src/ui/).  Kept in lib/ so native tests can include it without a Lua VM.
//
// snap_should_publish() compares a freshly built staging snapshot against the currently
// held one (FreeDraw list by its generation counter) and returns true when they differ (i.e.
// the held copy must be updated and the sequence counter must be incremented).  snap_copy()
// copies a snapshot and moves the FreeDraw list only when its generation changed.  Only the
// fields that the UI renders are included in the structs; internal timing counters must not be
// stored here.
//
// SmartPanelSnap now includes PANEL (class 29) runtime state:
//   page_nr, display_on, display_mode, draw_list, gesture_icon_names[4],
//   buttons_led_mode, page_ctrl_mode, cleaning_mode, beep_counter, beep_duration_ms,
//   gesture_sens.
// The DrawCmdList type comes from lib/smartpanel/smartpanel_panel/.
//
// PanelButtonSnap.button_nr holds the 1-based button number (1..16, Z-118) set as
// slot_number + 1.  The renderer resolves PANEL_PAGE.object_id[obj] against button_nr
// to pick the right PANEL_BUTTON snapshot for each button area.  The Object_X_Id field
// stores what OM shows as "Serial number" (1..16).

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

// Draw command list (for freedraw mode snapshot).
#include "smartpanel_panel.h"
// Sentinels of the thermostat page values (kThermValueUnknown, kThermModeUnknown).
#include "therm_page.h"

namespace smartpanel
{

// Maximum buttons and pages in fwApiVer 07: 16 PANEL_BUTTON, 4 PANEL_PAGE (F-79).
constexpr int kSmartPanelMaxButtons = 16;
constexpr int kSmartPanelMaxPages   = 4;

// LED state of one PANEL_BUTTON (mirrors smartpanel::LedState, F-78).
// Defined here independently of smartpanel_button.h so that grenton.h consumers do not
// need to pull in the plugin headers; values must match smartpanel::LedState exactly
// (both originate from F-78).
enum class PanelLed : std::uint8_t
{
  Off        = 0,
  Green      = 1,
  Red        = 2,
  BlinkOk    = 3,
  BlinkError = 4,
};

// Buffer lengths for PANEL_BUTTON string features (from XML range= attributes, F-79).
// Sized as max_chars + 1 for the NUL terminator.
constexpr std::size_t kPanelLabelLen = 15u + 1u; // Label, range "0-15"
constexpr std::size_t kPanelIconLen  = 9u + 1u;  // IconA/IconB, range "0-9"

// Buffer lengths for PANEL_PAGE string features (from XML range= attributes, F-79).
constexpr std::size_t kPageNameLen       = 15u + 1u; // PageName, range "0-15"
constexpr std::size_t kPageObjectIdLen   = 23u + 1u; // Object_X_Id, range "0-23"
constexpr std::size_t kPageObjectNameLen = 15u + 1u; // Object_X_Name, range "0-15"
constexpr std::size_t kPageIconLen       = 9u + 1u;  // Object_X_CustomIcon, range "0-9"

// Snapshot of one PANEL_BUTTON slot: features read from the Lua VM plus LED state from
// the plugin's per-slot array.  All fields are plain data (no pointers, no padding gaps
// between arrays) so memcmp over the whole struct is a valid equality check.
struct PanelButtonSnap
{
  char         label[kPanelLabelLen]  = {}; // feature 4 (Label, ≤ 15 chars)
  char         icon_a[kPanelIconLen]  = {}; // feature 5 (IconA, ≤ 9 chars)
  char         icon_b[kPanelIconLen]  = {}; // feature 6 (IconB, ≤ 9 chars)
  std::uint8_t mode           = 0;          // feature 1: 0=mono, 1=bistable, 2=locked
  std::uint8_t value          = 0;          // feature 0: 0 or 1 (read-only)
  PanelLed     led            = PanelLed::Off; // LED colour/blink driven by execute() (F-78, F-79)
  bool         led_on         = false;      // true when the LED is currently lit (blink phase)
  std::uint32_t blink_phase_ms = 0;         // current phase within the 500 ms blink period
  // Button number: third OBJECT:new(30, sn, nr) argument + 1, 1-based (1–16, Z-118).
  // Used by the renderer to match object_id[x] strings in PANEL_PAGE against the
  // correct PANEL_BUTTON slot.
  std::uint8_t button_nr      = 0;
};

// Snapshot of one PANEL_PAGE slot: all features stored by the page object.
// Object_X_* arrays are indexed 0–3 (Object_1 … Object_4).
// DistributedLogicGroup_X is not included (stored-only, not rendered by the screen).
struct PanelPageSnap
{
  std::uint8_t page_type = 0;               // feature 0: 0=Inactive,1=Buttons,2=Thermostats,3=FreeDraw
  char         page_name[kPageNameLen] = {}; // feature 1 (PageName, ≤ 15 chars)
  // Per-object configuration (index 0 = Object_1, … index 3 = Object_4).
  char object_id[4][kPageObjectIdLen]    = {}; // features 3/5/7/9
  char object_name[4][kPageObjectNameLen] = {}; // features 4/6/8/10
  char object_icon[4][kPageIconLen]      = {}; // features 15/16/17/18
};

// Page-change hint kind: what the renderer should show during the hint window.
// Source: PANEL feature PageDisplayMode (feature 18, manual ch. 5 "Set Page Display Mode").
enum class PageHintKind : std::uint8_t
{
  None        = 0, // no hint active; show normal content
  IconOrName  = 1, // show the page name or icon (PageDisplayMode = 1)
  GestureIcon = 2, // show the gesture icon that triggered the change (PageDisplayMode = 2)
};

// PANEL (class 29) snapshot: runtime state published to the ui task.
// gesture_icon_names[4] holds GestureIconUp/Down/Left/Right feature strings
// (indices 0=Up, 1=Down, 2=Left, 3=Right; source: kFw0Obj1Features 4–7).
struct PanelSnap
{
  std::uint8_t  page_nr          = 1u;   // current page (1–4), feature 17
  bool          display_on       = false; // mirrors LCD power state (Z-138)
  std::uint8_t  display_mode     = 0u;   // 0=buttons, 1=freedraw (runtime state)
  std::uint8_t  buttons_led_mode = 1u;   // feature 19: ButtonsLEDMode (OM initValue 1)
  std::uint8_t  page_ctrl_mode   = 0u;   // feature 20: PageControlMode
  bool          cleaning_mode    = false; // cleaning mode active (runtime state)
  // Beep counter: incremented on each SetBeep call.  The ui task starts a FeedbackWindow
  // on each counter increment (edge detection replaces the old boolean flag).
  // beep_duration_ms: Duration param of the latest SetBeep call (at most 20000 ms).
  std::uint32_t beep_counter     = 0u;   // SetBeep call counter
  std::uint32_t beep_duration_ms = 0u;   // Duration argument of the last SetBeep
  // GestureSens feature (16): mapped to the swipe threshold in the ui task.
  // Values: 1=Low (120 px), 2=Mid (80 px), 3=High (50 px); hypothesis Z-144.
  // 0 or out-of-range: Mid (80 px) is used.  Source: kFw0Obj1Features GestureSens.
  std::uint8_t  gesture_sens     = 2u;   // feature 16: GestureSens (default 2 per XML)
  // Page-change hint: when hint_kind != None the renderer shows the hint instead
  // of the normal page content.  hint_text holds the page name (IconOrName mode);
  // hint_gesture_dir holds the gesture direction index (0=Up 1=Down 2=Left 3=Right)
  // for GestureIcon mode.  Timing (how long to show the hint) is managed in the PANEL
  // plugin and is not stored here – the renderer only reads hint_kind.
  PageHintKind  hint_kind         = PageHintKind::None;
  std::uint8_t  hint_gesture_dir  = 0u;  // used when hint_kind == GestureIcon (0–3)
  // hint_text holds the page name (up to kPageNameLen−1 chars); sized kPageNameLen
  // because it holds PageName (feature 1, ≤ 15 chars + NUL) or a gesture-icon name.
  // Previously sized kGestureIconMax+1 – corrected here (Z-116).
  char          hint_text[kPageNameLen] = {}; // page name or icon name for IconOrName
  // Gesture icon names (kFw0Obj1Features 4–7, max kGestureIconMax chars + NUL).
  char gesture_icon[4][smartpanel::kGestureIconMax + 1u] = {};
  // FreeDraw runtime state.
  std::uint32_t freedraw_gen      = 0u;   // generation counter bumped when the shown list changes
  bool          freedraw_overflow = false;// true when command list overflowed (512 limit)
  bool          freedraw_window_open = false;  // the 2000 ms OnDraw window runs (no DisplayContent, not expired)
  std::uint32_t freedraw_window_end_ms = 0u;   // end of that window (grenton clock = millis())
  // Free-draw command list (DisplayContent publishes it; ClearScreen resets it).
  smartpanel::DrawCmdList draw_list;
};

// Snapshot of the thermostat page as the emulated module shows it (SmartPanel firmware 7.0.6 page, A-38):
// the shown object and the values the module received from the CLU (tenths, as the CLU sends them).
// Nothing is known until a reply arrived (no invented values).
struct ThermostatSnap
{
  bool          valid = false;                    // a thermostat page is the shown page
  char          name[kPageObjectNameLen] = {};    // Object_X_Name of the shown slot ("" = no named object)
  char          custom_icon[kPageIconLen] = {};   // Object_X_CustomIcon of the shown slot
  std::uint8_t  slot_nr = 0;                      // Object slot number 1..4 of the shown thermostat
  bool          show_dots = false;                // two or more named objects: slot_nr dots are drawn
  bool          complete = false;                 // Mode, CurrentTemp and the set point received (module flag)
  bool          state_on = false;                 // State (feature 6) != 0 (the module has no "unknown")
  std::uint8_t  mode = smartpanel::kThermModeUnknown;      // Mode (feature 8)
  std::int16_t  curr = smartpanel::kThermValueUnknown;     // CurrentTemp, tenths (or hidden)
  std::int16_t  setpoint = smartpanel::kThermValueUnknown; // set point, tenths (or hidden)
  std::uint8_t  ac_icon = 0;                      // heat/cool byte of the group reply (10 heat, 20 cool)
};

// Full SmartPanel snapshot: present when the grenton task has loaded a script that
// contains at least one PANEL_BUTTON.  Lives in PSRAM (allocated once in
// ensure_smart_panel_snap()).
struct SmartPanelSnap
{
  bool          valid        = false; // true when at least one PANEL_BUTTON was found
  std::uint8_t  button_count = 0;    // number of filled button slots (1–16)
  std::uint8_t  page_count   = 0;    // number of filled page slots (0–4)
  PanelButtonSnap buttons[kSmartPanelMaxButtons];
  PanelPageSnap   pages[kSmartPanelMaxPages];
  PanelSnap       panel;             // PANEL (class 29) runtime state
  ThermostatSnap  active_thermostat; // thermostat page view of the module
  bool            no_clu_sign = false; // true if Grenton task or Lua VM is not running (crossed CLU)
  bool            no_clu_blink = false; // blink phase of the small crossed CLU on the thermostat page (ui task)
  bool            freedraw_no_clu_screen = false; // FreeDraw window ended with the link lost: timeout screen (ui task)
  // Pin state of the four key LEDs of the SMART_PANEL_FM_4 module model (tfbus image, `led_pin_set_state` 0xe1cc:
  // 0 off, 1 dim, 2 colour 2, 3 colour 3), quarter 0..3 = screen field 0..3; the CLU image leaves them 0 and draws
  // the LEDs of the PANEL buttons.
  std::uint8_t    quarter_led[4] = {};
};

// Byte range of the FreeDraw command list inside SmartPanelSnap.  The list (~20 KB) changes only
// together with panel.freedraw_gen, so comparisons and copies skip it and look at the counter.
static_assert(std::is_standard_layout_v<SmartPanelSnap>, "SmartPanelSnap: offsetof needs standard layout");
constexpr std::size_t kSnapDrawListBegin = offsetof(SmartPanelSnap, panel) + offsetof(PanelSnap, draw_list);
constexpr std::size_t kSnapDrawListEnd   = kSnapDrawListBegin + sizeof(smartpanel::DrawCmdList);

// Byte range of the FreeDraw command list inside PanelSnap.
static_assert(std::is_standard_layout_v<PanelSnap>, "PanelSnap: offsetof needs standard layout");
constexpr std::size_t kPanelDrawListBegin = offsetof(PanelSnap, draw_list);
constexpr std::size_t kPanelDrawListEnd   = kPanelDrawListBegin + sizeof(smartpanel::DrawCmdList);

// Returns every field of `p` to its default except draw_list and freedraw_gen, which the staging
// buffer keeps between builds: the list is copied again only when the PANEL slot's generation differs
// from the kept one (a default-assigned PanelSnap would zero ~20 KB and force that copy on every build).
// All bytes outside the list are cleared first (also padding and any field added later, so a byte-wise
// comparison stays deterministic); then the fields whose default is not zero get it back.  A new field
// with a non-zero default must be added here (the native test compares every byte with PanelSnap{}).
inline void panel_snap_reset_keep_draw(PanelSnap &p)
{
  const std::uint32_t gen = p.freedraw_gen;
  auto *bytes = reinterpret_cast<unsigned char *>(&p);
  std::memset(bytes, 0, kPanelDrawListBegin);
  std::memset(bytes + kPanelDrawListEnd, 0, sizeof(PanelSnap) - kPanelDrawListEnd);
  p.page_nr = 1u;
  p.buttons_led_mode = 1u;
  p.gesture_sens = 2u;
  p.hint_kind = PageHintKind::None;
  p.freedraw_gen = gen;
}

// Returns true when the staging snapshot `stage` differs from the currently held snapshot
// `held` in any field — meaning the held copy must be overwritten and the sequence counter
// must be incremented to signal a visible change to the ui task.  The draw list itself is not
// compared: the producer bumps panel.freedraw_gen whenever the shown list changes.
// Both structs must be fully value-initialised (no uninitialised padding) so that a
// byte-wise comparison is deterministic.
inline bool snap_should_publish(const SmartPanelSnap &stage, const SmartPanelSnap &held)
{
  const auto *a = reinterpret_cast<const unsigned char *>(&stage);
  const auto *b = reinterpret_cast<const unsigned char *>(&held);
  return std::memcmp(a, b, kSnapDrawListBegin) != 0 ||
         std::memcmp(a + kSnapDrawListEnd, b + kSnapDrawListEnd, sizeof(SmartPanelSnap) - kSnapDrawListEnd) != 0;
}

// Copies `src` into `dst`.  The FreeDraw command list is copied (its used part) only when
// panel.freedraw_gen differs, so an unchanged picture does not move ~20 KB over the PSRAM bus on
// every publish.  The caller holds whatever lock protects `src`.
inline void snap_copy(SmartPanelSnap &dst, const SmartPanelSnap &src)
{
  const bool list_changed = dst.panel.freedraw_gen != src.panel.freedraw_gen;
  auto *d = reinterpret_cast<unsigned char *>(&dst);
  const auto *s = reinterpret_cast<const unsigned char *>(&src);
  std::memcpy(d, s, kSnapDrawListBegin);
  std::memcpy(d + kSnapDrawListEnd, s + kSnapDrawListEnd, sizeof(SmartPanelSnap) - kSnapDrawListEnd);
  if (list_changed)
  {
    smartpanel::draw_list_copy(dst.panel.draw_list, src.panel.draw_list);
  }
}

// snap_copy for the ui task's own copy (UI-5): the no-CLU sign, its blink phase and the FreeDraw timeout screen of
// `dst` are kept, because the ui task decides them from grenton::status() (refresh_no_clu_state) and the producer
// never sets the last two; a plain copy would flip them back until the next 1 s refresh.
inline void snap_copy_keep_ui(SmartPanelSnap &dst, const SmartPanelSnap &src)
{
  const bool sign = dst.no_clu_sign;
  const bool blink = dst.no_clu_blink;
  const bool timeout_screen = dst.freedraw_no_clu_screen;
  snap_copy(dst, src);
  dst.no_clu_sign = sign;
  dst.no_clu_blink = blink;
  dst.freedraw_no_clu_screen = timeout_screen;
}

} // namespace smartpanel

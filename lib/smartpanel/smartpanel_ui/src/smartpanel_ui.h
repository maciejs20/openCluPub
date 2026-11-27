#pragma once

// Purpose: pure UI logic for the SmartPanel screen simulation.
// Handles touch event classification (tap vs swipe), button mapping resolution,
// LED color selection based on snapshot states and skin options,
// SmartPanel geometry, field separator bands, field index, and press-flash LED colour with its feedback window.
// Pure C++ logic, completely decoupled from hardware and LVGL; testable natively.
//
// Display model (operator 2026-10-12, Z-138): the virtual OLED is lit whenever the LCD is on.
// The panel has no proximity sensor; touches are never classified as "wake-only".
// classify_touch() and handle_pressed() take no display_on argument.
//
// Thread safety: all functions are stateless pure functions unless noted otherwise.
// TouchStateMachine and FeedbackWindow hold mutable data; call only from the ui task.

#include <cstddef>
#include <cstdint>

#include "smartpanel_skins.h"
#include "smartpanel_panel.h"
#include "smartpanel_snap.h"
#include "oled_renderer.h"
#include "ms_clock.h"

namespace smartpanel_ui
{

// ---------------------------------------------------------------------------
// SmartPanel screen geometry (Z-137)
//
// Photo facts (Z-130): LED about 3:1 and about 4 % of the panel width, at the outer side edge;
// its top at about 85 % of the field height in the top fields and 87 % in the bottom fields.
// The cross gap between the four fields is interrupted by the OLED frame.
// All values in pixels; fields are the four screen quarters.
struct Geometry
{
  int screen_w;
  int screen_h;
  int oled_frame_w;
  int oled_frame_h;
  int led_w;
  int led_h;
  int led_side_margin; // gap between the LED and the outer screen edge
  int led_top_y;       // top edge of the LEDs in the top fields
  int led_bot_y;       // top edge of the LEDs in the bottom fields
  int sep_left_w;      // horizontal gap line: screen left edge .. OLED frame left edge
  int sep_right_x;     // horizontal gap line: OLED frame right edge .. screen right edge
  int sep_top_h;       // vertical gap line: screen top .. OLED frame top
  int sep_bot_y;       // vertical gap line: OLED frame bottom .. screen bottom
};

// Computes the screen geometry from the screen and OLED frame size with the photo percentages.
// LED height = 4 % of the width / 3 (integer), width = 3 x height, so the ratio is exactly 3:1.
constexpr Geometry make_geometry(int screen_w, int screen_h, int oled_frame_w, int oled_frame_h)
{
  const int half_h = screen_h / 2;
  const int led_h = screen_w * 4 / 100 / 3;
  return Geometry{
      screen_w, screen_h, oled_frame_w, oled_frame_h,
      3 * led_h, led_h,
      led_h, // margin: one LED height from the edge (photo: LED at the outer edge)
      half_h * 85 / 100,
      half_h + half_h * 87 / 100,
      (screen_w - oled_frame_w) / 2,
      (screen_w + oled_frame_w) / 2,
      (screen_h - oled_frame_h) / 2,
      (screen_h + oled_frame_h) / 2,
  };
}

// Returns true when the geometry holds its invariants: LED ratio 3:1; every LED inside its own
// field (horizontally and vertically); the four gap lines end exactly at the OLED frame edges.
constexpr bool geometry_valid(const Geometry &g)
{
  const int half_w = g.screen_w / 2;
  const int half_h = g.screen_h / 2;
  const bool ratio_ok = g.led_h > 0 && g.led_w == 3 * g.led_h;
  const bool leds_x_ok = g.led_side_margin >= 0 && g.led_side_margin + g.led_w <= half_w;
  const bool top_ok = g.led_top_y >= 0 && g.led_top_y + g.led_h <= half_h;
  const bool bot_ok = g.led_bot_y >= half_h && g.led_bot_y + g.led_h <= g.screen_h;
  const bool sep_ok = g.sep_left_w == (g.screen_w - g.oled_frame_w) / 2 &&
                      g.sep_right_x == g.sep_left_w + g.oled_frame_w &&
                      g.sep_top_h == (g.screen_h - g.oled_frame_h) / 2 &&
                      g.sep_bot_y == g.sep_top_h + g.oled_frame_h;
  return ratio_ok && leds_x_ok && top_ok && bot_ok && sep_ok;
}

// ---------------------------------------------------------------------------
// Field separators (operator 2026-10-16): a centre line plus a soft shade on both sides of it, so the four fields
// look slightly raised. The cross is interrupted by the OLED frame (Z-130): two horizontal segments left and right
// of it, two vertical segments above and below it.

// Role of one separator band.
enum class SepBandKind : std::uint8_t
{
  Line,        // solid centre line (skin.separator)
  ShadeBefore, // shade above / left of the line: transparent at the far edge, skin.sep_shade_opa at the line
  ShadeAfter,  // shade below / right of the line: skin.sep_shade_opa at the line, transparent at the far edge
};

// One rectangle of the separators in screen pixels. `vertical` = part of a vertical segment (its shade runs along x).
struct SepBand
{
  std::int16_t x;
  std::int16_t y;
  std::int16_t w;
  std::int16_t h;
  SepBandKind kind;
  bool vertical;
};

// Bands per segment (line, shade before, shade after) and in total (four segments).
constexpr int kSepBandsPerSegment = 3;
constexpr int kSepBandCount = 4 * kSepBandsPerSegment;

// Fills `out` with the separator bands of geometry `g`: segments in the order left, right (horizontal), top, bottom
// (vertical), each as line, shade before, shade after. The line is `line_w` px thick, centred like the 1 px line of
// Z-130 (starts at half - line_w / 2). A shade band is `shade_w` + 1 px thick: a two-stop gradient of n px reaches
// its end value only in the last pixel, which is fully transparent, so `shade_w` pixels stay visible. `shade_w` 0
// gives shade bands of thickness 0 (nothing to draw).
void separator_bands(const Geometry &g, int line_w, int shade_w, SepBand (&out)[kSepBandCount]);

// Returns the field index (row * 2 + col, 0 = top-left .. 3 = bottom-right) of a point.
// The one quadrant rule for touches, LEDs and press feedback.
constexpr int field_index_at(int x, int y, int screen_w, int screen_h)
{
  return ((y >= screen_h / 2) ? 2 : 0) + ((x >= screen_w / 2) ? 1 : 0);
}

// One-shot feedback window (press flash, field shade, beep frame), wrap-safe over millis().
// Starts closed: a deadline that was never set must not read as "open" once millis() passes
// 2^31 (the signed difference to 0 turns positive). Not thread-safe; ui task only.
class FeedbackWindow
{
public:
  // Opens the window for `duration_ms` from `now_ms`.
  void start(std::uint32_t now_ms, std::uint32_t duration_ms)
  {
    until_ms_ = now_ms + duration_ms;
    open_ = true;
  }

  // Returns true while the window is open; closes it on the first call after the deadline, so a
  // stale deadline never reopens when millis() wraps.
  bool active(std::uint32_t now_ms)
  {
    if (open_ && static_cast<std::int32_t>(until_ms_ - now_ms) > 0)
    {
      return true;
    }
    open_ = false;
    return false;
  }

  // Closes the window (screen re-creation).
  void reset() { open_ = false; }

private:
  std::uint32_t until_ms_ = 0;
  bool open_ = false;
};

// Red error frame of the SmartPanel view (own addition, operator 2026-10-15, docs/odstepstwa.md): shown for
// `duration_ms` after each new key failure, restarted by the next one.  Failures are a sequence number kept by the
// grenton module; the frame follows its changes.
class ErrorFrame
{
public:
  // Takes over the current failure sequence without showing the frame (view created: older failures stay hidden).
  void sync(std::uint32_t seq)
  {
    seen_seq_ = seq;
    window_.reset();
  }

  // Returns whether the frame is visible at `now_ms`: a sequence different from the last one seen (re)starts the
  // window of `duration_ms`; the frame hides when the window closes.
  bool update(std::uint32_t now_ms, std::uint32_t seq, std::uint32_t duration_ms)
  {
    if (seq != seen_seq_)
    {
      seen_seq_ = seq;
      window_.start(now_ms, duration_ms);
    }
    return window_.active(now_ms);
  }

private:
  std::uint32_t seen_seq_ = 0;
  FeedbackWindow window_;
};

// Classification of a touch gesture or button press on the screen.
// WakeDisplay is removed: touches on the SmartPanel view are never wake-only
// (operator 2026-10-12, Z-138; the LCD is always on while the view is shown).
enum class TouchActionKind : std::uint8_t
{
  None = 0,
  Gesture,
  Button
};

// Result of touch classification containing the decided action and parameters.
struct TouchClassification
{
  TouchActionKind kind = TouchActionKind::None;
  smartpanel::GestureDir gesture_dir = smartpanel::GestureDir::Up;
  int field_index = -1; // 0..3 (0=top-left, 1=top-right, 2=bottom-left, 3=bottom-right)
};

// Classifies a touch gesture based on start and release coordinates and swipe threshold.
// If travel along either axis is >= swipe_threshold_px, returns Gesture with the predominant direction.
// Otherwise, returns Button with the corresponding quadrant field_index (0..3).
// display_on removed (Z-138): touches on the SmartPanel view are never wake-only.
TouchClassification classify_touch(int start_x, int start_y, int end_x, int end_y,
                                   int swipe_threshold_px,
                                   int screen_w, int screen_h);

// Maps PANEL feature GestureSens (feature 16, values 1–3) to a swipe threshold in pixels.
// sens=1 → low_px (large threshold, harder to trigger a swipe).
// sens=2 → mid_px  (medium threshold, default).
// sens=3 → high_px (small threshold, easier to trigger a swipe).
// Any value outside 1–3 returns mid_px (hypothesis Z-144).
// Caller passes the three threshold constants (from app_config.h) so no constants are
// duplicated in lib/.
int map_gesture_sens_to_threshold(int sens, int low_px, int mid_px, int high_px);

// Robust touch decision state machine (Z-127).
// Distinguishes tap vs hold vs swipe, ensures buttons are pressed on touch-down (after the decision delay or release)
// and released on touch-up.  A touch whose finger moved more than the slop from the touch-down is no tap candidate:
// it never becomes a press, and at the release it is a gesture when it covered the swipe threshold, else nothing.
// The press LED follows the decided press only (A-39): held_led_field() is the touched field while a decided
// press is held, and the release of a decided press names that field in Output::flash_field.
class TouchStateMachine
{
public:
  struct Output
  {
    bool send_touch_presence = false;
    bool send_press = false;
    bool send_release = false;
    bool send_gesture = false;
    std::uint8_t button_nr = 0;
    smartpanel::GestureDir gesture_dir = smartpanel::GestureDir::Up;
    int flash_field = -1; // field whose LED starts the after-release flash (-1: none)
  };

  // Returns all touch tracking state to idle.
  void reset();

  // Records the touch start; always resolves the button number (Z-138: display always on).  `led_field` is the
  // field (0..3) whose LED lights once the press is decided, -1 when no LED may light (no button, cleaning).
  Output handle_pressed(int start_x, int start_y, std::uint32_t start_ms,
                        std::uint8_t mapped_button_nr, int led_field = -1);
  // Finger still down: marks a move beyond `slop` (no tap candidate any more), a swipe from `swipe_threshold`,
  // and decides the press after `tap_decision_ms` for a touch that stayed within the slop.
  Output handle_pressing(int curr_x, int curr_y, std::uint32_t curr_ms,
                         int swipe_threshold, std::uint32_t tap_decision_ms, int slop);
  // Finger lifted: release of a decided press, press + release of a tap, gesture of a swipe, nothing for a
  // moved touch shorter than the swipe threshold.
  Output handle_released(int end_x, int end_y, std::uint32_t curr_ms, int swipe_threshold, int slop);
  // Touch ended without a finger-up because the view is torn down: the release of a decided press (no flash, no
  // gesture, nothing for an undecided touch or a swipe), then idle state (R09-06).
  Output abandon();

  bool is_touch_active() const { return m_touch_active; }
  bool is_press_posted() const { return m_press_posted; }
  bool is_swipe_detected() const { return m_swipe_detected; }
  // Field whose LED is held bright now: the touched field while a decided press is held, else -1.
  int held_led_field() const { return (m_touch_active && m_press_posted) ? m_led_field : -1; }

private:
  // Larger axis travel from the touch-down to (x, y).
  int travel(int x, int y) const;

  bool m_touch_active = false;
  bool m_press_posted = false;
  bool m_swipe_detected = false;
  bool m_moved = false;
  int m_start_x = 0;
  int m_start_y = 0;
  std::uint32_t m_start_ms = 0;
  std::uint8_t m_button_nr = 0;
  int m_led_field = -1;
};

// Button releases the input queue of the grenton task did not take (queue full, Z-155).  A lost
// release would leave the button pressed in the script, so the ui task keeps it here and posts it
// again on its next loop.  Holds each button number once, in the order of the failures.  Ui task only.
class PendingReleases
{
public:
  static constexpr std::size_t kCapacity = 8;

  // Records the release of `button_nr` (> 0) for a retry; a number already waiting is not added twice.
  // false when the list is full or `button_nr` is 0 (the release is lost then).
  bool add(std::uint8_t button_nr);
  // Posts the waiting releases in order through `post(button_nr)` (true = queued) and stops at the
  // first one the queue refuses, so a later release never overtakes an earlier one.  Returns the
  // number posted.
  template <class Post>
  std::size_t flush(Post post)
  {
    std::size_t done = 0;
    while (done < count_ && post(buttons_[done]))
    {
      ++done;
    }
    drop_front(done);
    return done;
  }
  // Number of waiting releases.
  std::size_t size() const { return count_; }

private:
  // Removes the first `n` entries.
  void drop_front(std::size_t n);

  std::uint8_t buttons_[kCapacity] = {};
  std::size_t count_ = 0;
};

// Kind of a SmartPanel input the ui task failed to post (Z-155).
enum class PostedInput : std::uint8_t
{
  Press,    // button press
  Release,  // button release
  Gesture,  // swipe
  Presence, // touch presence
};

// Handles a refused post of `kind` for `button_nr`: a release goes to `pending` for a retry.  Returns
// true when the input is lost and counts as a drop on the dashboard (every refused input except a
// release that `pending` took).
bool post_failed(PendingReleases &pending, PostedInput kind, std::uint8_t button_nr);

// True when an input of `kind` that did not reach the script (refused by the queue, or dropped by the grenton task)
// is a failed key action that raises the red error frame: only a button press; a release, a gesture and a touch
// presence never raise it (operator 2026-10-15).
constexpr bool key_failure_raises_frame(PostedInput kind)
{
  return kind == PostedInput::Press;
}

// True when a key input of `kind` must not be posted directly because `pending` releases still wait after the flush
// (A6-06): a new press or release would overtake them.  The caller treats it as a refused post (post_failed: a
// release joins the list, a press is a failed key action).  Gestures and touch presence are not key events of the
// script and go out directly.
constexpr bool key_post_must_wait(std::size_t pending, PostedInput kind)
{
  return pending != 0 && (kind == PostedInput::Press || kind == PostedInput::Release);
}

// Resolves the 1-based button number (1..16) assigned to field_index (0..3) on the given page.
// Returns 0 if the field is empty, invalid, or out of range.
// For Buttons pages (page_type == 1) only; Thermostats pages use resolve_thermostat_button_nr().
std::uint8_t resolve_button_nr(const smartpanel::PanelPageSnap &page, int field_index);

// Named virtual button numbers for Thermostats page (page_type == 2).
// Virtual buttons 101–104 correspond to touch quadrants 0–3.
constexpr std::uint8_t kThermostatButtonBase  = 101u;
constexpr std::uint8_t kThermostatButtonMode  = 101u; // Top-left (field 0)
constexpr std::uint8_t kThermostatButtonArrow = 102u; // Top-right (field 1)
constexpr std::uint8_t kThermostatButtonMinus = 103u; // Bottom-left (field 2)
constexpr std::uint8_t kThermostatButtonPlus  = 104u; // Bottom-right (field 3)

// Returns the virtual button number for a Thermostats page (page_type == 2) touch.
// Maps field_index (0..3) to virtual buttons 101..104 (kThermostatButtonMode..kThermostatButtonPlus).
// Returns 0 for field_index out of range [0, 3].
// The caller selects this function when PanelPageSnap.page_type == 2.
inline std::uint8_t resolve_thermostat_button_nr(int field_index)
{
  if (field_index < 0 || field_index >= 4)
  {
    return 0u;
  }
  // 0=top-left→101, 1=top-right→102, 2=bottom-left→103, 3=bottom-right→104
  return static_cast<std::uint8_t>(kThermostatButtonBase + field_index);
}

// What the SmartPanel screen does with its background image on a refresh (Z-200: the background covers the
// whole screen, so every set or clear of its source redraws all 384000 px).
enum class BgStep : uint8_t
{
  Keep,  // nothing to do (also when the background state could not be read)
  Apply, // show the ready buffer of a new generation
  Clear, // the background buffer is gone (skin released): remove the shown source
};

// Background decision from one read of the background loader: `read_ok` false = its lock timed out (the
// state is unknown, never a reason to clear); `has_buffer` = a buffer exists; `ready_gen`/`req_gen` = its
// ready and requested generations; `applied_gen` = generation now shown; `shown` = the image has a source.
BgStep background_step(bool read_ok, bool has_buffer, uint32_t ready_gen, uint32_t req_gen, uint32_t applied_gen,
                       bool shown);

// Returns true when the crossed-CLU "no CLU" sign should be displayed on the OLED screen.
// Shown when the Grenton module is not running or the Lua VM has not loaded scripts (Z-136).
inline bool show_no_clu_sign(bool running, bool lua_loaded)
{
  return !running || !lua_loaded;
}

// Blink period of the module's crossed "CLU" (SmartPanel 7.0.6: toggled at each redraw, every 1000 ms).
constexpr std::uint32_t kNoCluBlinkPeriodMs = 1000u;

// Blink phase of the crossed "CLU" at `now_ms`: on for one period, off for the next.
inline bool no_clu_blink_on(std::uint32_t now_ms)
{
  return (now_ms / kNoCluBlinkPeriodMs) % 2u == 0u;
}

// FreeDraw timeout screen of the module (7.0.6 ui_task, page state 5): shown when the 2000 ms OnDraw window
// (`window_open`, ending at `window_end_ms`) reaches its end while the link is lost (`no_clu`).  A window that
// ended or got DisplayContent before the link was lost keeps the drawn content.  Wrap-safe in `now_ms`.
inline bool freedraw_no_clu_screen(bool no_clu, bool window_open, std::uint32_t window_end_ms,
                                   std::uint32_t now_ms)
{
  return no_clu && window_open && ms_clock::reached(now_ms, window_end_ms);
}

// Resolves the 24-bit RGB LED color for a button based on its snapshot state, active page binding,
// location light mode (ButtonsLEDMode 0=off, 1=all on, 2=active only), and the active skin specification.
smartpanel_skins::Color24 resolve_led_color(const smartpanel::PanelButtonSnap &button,
                                       bool button_active_on_page,
                                       std::uint8_t buttons_led_mode,
                                       const smartpanel_skins::SkinSpec &skin);

// Colour of a key LED of the SMART_PANEL_FM_4 module model (tfbus image, A-117) from its pin state
// (`led_pin_set_state` 0xe1cc): 0 off -> skin.led_off, 1 dim -> skin.led_location, 2 colour 2 (red) ->
// skin.led_red, 3 colour 3 (green) -> skin.led_green (behaviour.md ch. 2 LEDs); any other value is off.
smartpanel_skins::Color24 quarter_led_color(std::uint8_t pin_state, const smartpanel_skins::SkinSpec &skin);

// ---------------------------------------------------------------------------
// Press-flash LED colour

// Returns the LED colour while a press flash may be running: skin.led_press while
// `flash_active` (bright flash on press, operator observation 2026-10-12, Z-139), otherwise
// `resolved_color` from resolve_led_color(), so the script's colour wins after the flash.
smartpanel_skins::Color24 resolve_led_color_with_flash(smartpanel_skins::Color24 resolved_color,
                                                  bool flash_active,
                                                  const smartpanel_skins::SkinSpec &skin);

// Press flash rule (operator 2026-10-12, Z-139; A-39): the LED of a field is bright while a decided press on a
// configured button is held (held_field from TouchStateMachine::held_led_field(), -1 = none) and for a window
// after its release.  Returns true when `field`'s LED shows the flash.
bool press_led_on(int field, int held_field, bool after_release_active);

// Start-up service hold (operator 2026-10-16): a touch that starts within `window_ms` of the SmartPanel view's first
// start is not a key press; held for `hold_ms` it opens the service view (the way to the IP-mode rescue when the
// panel is on a network but unreachable).  What the touch handler does with the current touch.
enum class BootHold : uint8_t
{
  Pass,        // normal touch: SmartPanel keys and gestures
  Swallow,     // inside the window: no key event, keep waiting
  OpenService, // held long enough: open the service view
};

// Decision for a touch that started at `press_start_ms`, now `now_ms`, the view first started at `view_start_ms`.
BootHold boot_hold_step(uint32_t press_start_ms, uint32_t now_ms, uint32_t view_start_ms, uint32_t window_ms,
                        uint32_t hold_ms);

} // namespace smartpanel_ui

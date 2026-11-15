// Purpose: pure UI logic for the SmartPanel screen simulation.
// Implements touch event classification (tap vs swipe), button mapping resolution,
// LED color resolution, 3x OLED scaling, press-flash LED colour resolution and the field separator bands.
//
// Display model (operator 2026-10-12, Z-138): touches are never wake-only on the
// SmartPanel view; display_on removed from classify_touch() and handle_pressed().

#include "smartpanel_ui.h"
#include <cstdlib>
#include <cstring>

namespace smartpanel_ui
{

// Classifies a touch gesture based on start and release coordinates and swipe threshold.
// display_on removed (Z-138): touches on the SmartPanel view are never wake-only.
TouchClassification classify_touch(int start_x, int start_y, int end_x, int end_y,
                                   int swipe_threshold_px,
                                   int screen_w, int screen_h)
{
  using smartpanel::GestureDir;

  const int dx = end_x - start_x;
  const int dy = end_y - start_y;
  const int abs_dx = dx < 0 ? -dx : dx;
  const int abs_dy = dy < 0 ? -dy : dy;

  if (abs_dx >= swipe_threshold_px || abs_dy >= swipe_threshold_px)
  {
    TouchClassification res;
    res.kind = TouchActionKind::Gesture;
    if (abs_dx >= abs_dy)
    {
      res.gesture_dir = (dx > 0) ? GestureDir::Right : GestureDir::Left;
    }
    else
    {
      res.gesture_dir = (dy > 0) ? GestureDir::Down : GestureDir::Up;
    }
    return res;
  }

  TouchClassification res;
  res.kind = TouchActionKind::Button;
  res.field_index = field_index_at(start_x, start_y, screen_w, screen_h);
  return res;
}

// Maps PANEL feature GestureSens (16) to a swipe threshold in pixels.
// sens=1 → low_px, sens=2 → mid_px, sens=3 → high_px; anything else → mid_px.
// Hypothesis Z-144: actual thresholds unknown; caller supplies the three constants.
int map_gesture_sens_to_threshold(int sens, int low_px, int mid_px, int high_px)
{
  if (sens == 1) { return low_px; }
  if (sens == 3) { return high_px; }
  return mid_px; // 2 (default) or out-of-range
}

// Resets all touch tracking state to idle.  Called on screen creation and mode switches.
void TouchStateMachine::reset()
{
  m_touch_active = false;
  m_press_posted = false;
  m_swipe_detected = false;
  m_moved = false;
  m_button_nr = 0;
  m_led_field = -1;
}

// Larger of the x and y travel from the touch-down to (x, y), in pixels.
int TouchStateMachine::travel(int x, int y) const
{
  const int dx = std::abs(x - m_start_x);
  const int dy = std::abs(y - m_start_y);
  return dx > dy ? dx : dy;
}

// Records the touch start position, time, button number and LED field.
// Sends touch_presence; always resolves the button (Z-138: display always on).  No LED lights here: a touch-down
// may still become a swipe.
TouchStateMachine::Output TouchStateMachine::handle_pressed(
    int start_x, int start_y, std::uint32_t start_ms,
    std::uint8_t mapped_button_nr, int led_field)
{
  reset();
  m_touch_active = true;
  m_start_x = start_x;
  m_start_y = start_y;
  m_start_ms = start_ms;
  m_button_nr = mapped_button_nr;
  m_led_field = led_field;

  Output out;
  out.send_touch_presence = true;
  return out;
}

// Called while the finger is still down.  A move beyond the slop ends the tap candidate, the swipe threshold
// marks a swipe; a touch held within the slop for tap_decision_ms posts the press early so hold/long-press
// logic can fire.
TouchStateMachine::Output TouchStateMachine::handle_pressing(
    int curr_x, int curr_y, std::uint32_t curr_ms,
    int swipe_threshold, std::uint32_t tap_decision_ms, int slop)
{
  Output out;
  if (!m_touch_active || m_press_posted)
  {
    return out;
  }

  const int moved = travel(curr_x, curr_y);
  // A finger that slid away from the touch-down is a (possibly slow) swipe, never a press.
  if (moved > slop)
  {
    m_moved = true;
  }
  if (moved >= swipe_threshold)
  {
    m_swipe_detected = true;
  }

  if (!m_moved && !m_swipe_detected && curr_ms - m_start_ms >= tap_decision_ms)
  {
    m_press_posted = true;
    out.send_press = true;
    out.button_nr = m_button_nr;
  }
  return out;
}

// Called when the view goes while a touch may be active: a decided press gets its release so the script never keeps
// the key held (R09-06); everything else is dropped.  Leaves the machine idle.
TouchStateMachine::Output TouchStateMachine::abandon()
{
  Output out;
  if (m_touch_active && m_press_posted && !m_swipe_detected)
  {
    out.send_release = true;
    out.button_nr = m_button_nr;
  }
  reset();
  return out;
}

// Called when the finger lifts.  Posts release for a press that was already sent; posts press +
// release for a tap that never crossed the decision time; posts gesture for a swipe; nothing for a touch that
// moved beyond the slop but stayed short of the swipe threshold.
TouchStateMachine::Output TouchStateMachine::handle_released(
    int end_x, int end_y, std::uint32_t curr_ms, int swipe_threshold, int slop)
{
  (void)curr_ms;
  Output out;
  if (!m_touch_active)
  {
    return out;
  }
  m_touch_active = false;

  if (m_press_posted)
  {
    // A decided press ends with its release, wherever the finger is now.
    out.send_release = true;
    out.button_nr = m_button_nr;
    out.flash_field = m_led_field;
    return out;
  }

  const int moved = travel(end_x, end_y);
  if (moved >= swipe_threshold)
  {
    m_swipe_detected = true;
  }
  if (moved > slop)
  {
    m_moved = true;
  }

  if (m_swipe_detected)
  {
    using smartpanel::GestureDir;
    const int dx = end_x - m_start_x;
    const int dy = end_y - m_start_y;
    out.send_gesture = true;
    if (std::abs(dx) >= std::abs(dy))
    {
      out.gesture_dir = (dx > 0) ? GestureDir::Right : GestureDir::Left;
    }
    else
    {
      out.gesture_dir = (dy > 0) ? GestureDir::Down : GestureDir::Up;
    }
    return out;
  }
  if (m_moved)
  {
    return out;
  }

  // A quick tap: press and release together, the LED flashes after it.
  m_press_posted = true;
  out.send_press = true;
  out.send_release = true;
  out.button_nr = m_button_nr;
  out.flash_field = m_led_field;
  return out;
}

namespace
{
// Writes the line and its two shades of one horizontal segment (x0 .. x1) to out[0..2]; shade_t = shade thickness.
void horizontal_segment(SepBand *out, int x0, int x1, int line_y, int line_w, int shade_t)
{
  const auto i16 = [](int v) { return static_cast<std::int16_t>(v); };
  out[0] = SepBand{ i16(x0), i16(line_y), i16(x1 - x0), i16(line_w), SepBandKind::Line, false };
  out[1] = SepBand{ i16(x0), i16(line_y - shade_t), i16(x1 - x0), i16(shade_t), SepBandKind::ShadeBefore, false };
  out[2] = SepBand{ i16(x0), i16(line_y + line_w), i16(x1 - x0), i16(shade_t), SepBandKind::ShadeAfter, false };
}

// Writes the line and its two shades of one vertical segment (y0 .. y1) to out[0..2]; shade_t = shade thickness.
void vertical_segment(SepBand *out, int y0, int y1, int line_x, int line_w, int shade_t)
{
  const auto i16 = [](int v) { return static_cast<std::int16_t>(v); };
  out[0] = SepBand{ i16(line_x), i16(y0), i16(line_w), i16(y1 - y0), SepBandKind::Line, true };
  out[1] = SepBand{ i16(line_x - shade_t), i16(y0), i16(shade_t), i16(y1 - y0), SepBandKind::ShadeBefore, true };
  out[2] = SepBand{ i16(line_x + line_w), i16(y0), i16(shade_t), i16(y1 - y0), SepBandKind::ShadeAfter, true };
}
} // namespace

// Fills the twelve separator bands of `g` (see the header): left, right, top, bottom segment, each line + shades.
void separator_bands(const Geometry &g, int line_w, int shade_w, SepBand (&out)[kSepBandCount])
{
  // One extra pixel for the transparent end of the gradient; no shade at all when shade_w is 0.
  const int shade_t = shade_w > 0 ? shade_w + 1 : 0;
  const int line_y = g.screen_h / 2 - line_w / 2;
  const int line_x = g.screen_w / 2 - line_w / 2;
  horizontal_segment(&out[0], 0, g.sep_left_w, line_y, line_w, shade_t);
  horizontal_segment(&out[kSepBandsPerSegment], g.sep_right_x, g.screen_w, line_y, line_w, shade_t);
  vertical_segment(&out[2 * kSepBandsPerSegment], 0, g.sep_top_h, line_x, line_w, shade_t);
  vertical_segment(&out[3 * kSepBandsPerSegment], g.sep_bot_y, g.screen_h, line_x, line_w, shade_t);
}

// Resolves the 1-based button number (1..16) assigned to field_index (0..3) on the given page.
std::uint8_t resolve_button_nr(const smartpanel::PanelPageSnap &page, int field_index)
{
  if (field_index < 0 || field_index >= 4)
  {
    return 0;
  }

  const char *str = page.object_id[field_index];
  const int val = smartpanel_oled::parse_button_nr(str);
  if (val < 1 || val > 16)
  {
    return 0;
  }
  return static_cast<std::uint8_t>(val);
}

// Resolves the 24-bit RGB LED color for a button based on its snapshot state and skin settings.
smartpanel_skins::Color24 resolve_led_color(const smartpanel::PanelButtonSnap &button,
                                       bool button_active_on_page,
                                       std::uint8_t buttons_led_mode,
                                       const smartpanel_skins::SkinSpec &skin)
{
  // ButtonsLEDMode 2 lights only buttons whose mode is 0 or 1 (locked = off)
  const bool loc_on = (buttons_led_mode == 1) ||
                      (buttons_led_mode == 2 && button_active_on_page && (button.mode == 0 || button.mode == 1));
  const smartpanel_skins::Color24 unlit_col = loc_on ? skin.led_location : skin.led_off;

  switch (button.led)
  {
    case smartpanel::PanelLed::Green:
    case smartpanel::PanelLed::BlinkOk:
      return button.led_on ? skin.led_green : unlit_col;

    case smartpanel::PanelLed::Red:
    case smartpanel::PanelLed::BlinkError:
      return button.led_on ? skin.led_red : unlit_col;

    case smartpanel::PanelLed::Off:
    default:
      return unlit_col;
  }
}

// One skin colour per pin state.
smartpanel_skins::Color24 quarter_led_color(std::uint8_t pin_state, const smartpanel_skins::SkinSpec &skin)
{
  switch (pin_state)
  {
    case 1:
      return skin.led_location;
    case 2:
      return skin.led_red;
    case 3:
      return skin.led_green;
    default:
      return skin.led_off;
  }
}

// Returns skin.led_press while the press flash is active, else the resolved colour (Z-139).
smartpanel_skins::Color24 resolve_led_color_with_flash(smartpanel_skins::Color24 resolved_color,
                                                  bool flash_active,
                                                  const smartpanel_skins::SkinSpec &skin)
{
  return flash_active ? skin.led_press : resolved_color;
}

// True when the LED of `field` shows the press flash: a decided press on a configured button holds the field, or
// its after-release window is still open (Z-139, A-39).
bool press_led_on(int field, int held_field, bool after_release_active)
{
  return field == held_field || after_release_active;
}

// Appends a new button number; refuses 0, a full list, and keeps a number already waiting once.
bool PendingReleases::add(std::uint8_t button_nr)
{
  if (button_nr == 0)
  {
    return false;
  }
  for (std::size_t i = 0; i < count_; ++i)
  {
    if (buttons_[i] == button_nr)
    {
      return true;
    }
  }
  if (count_ >= kCapacity)
  {
    return false;
  }
  buttons_[count_++] = button_nr;
  return true;
}

// Shifts the remaining entries to the front.
void PendingReleases::drop_front(std::size_t n)
{
  for (std::size_t i = n; i < count_; ++i)
  {
    buttons_[i - n] = buttons_[i];
  }
  count_ -= n;
}

// A release taken by the retry list is not lost; everything else refused is a drop.
bool post_failed(PendingReleases &pending, PostedInput kind, std::uint8_t button_nr)
{
  if (kind == PostedInput::Release)
  {
    return !pending.add(button_nr);
  }
  return true;
}

// Apply only a complete new generation; clear only when a read saw no buffer; an unread state keeps the image.
BgStep background_step(bool read_ok, bool has_buffer, uint32_t ready_gen, uint32_t req_gen, uint32_t applied_gen,
                       bool shown)
{
  if (!read_ok)
  {
    return BgStep::Keep;
  }
  if (has_buffer && ready_gen == req_gen && ready_gen != applied_gen)
  {
    return BgStep::Apply;
  }
  if (!has_buffer && shown)
  {
    return BgStep::Clear;
  }
  return BgStep::Keep;
}

// Pass after the start-up window, OpenService once the touch is held `hold_ms`, Swallow in between.
BootHold boot_hold_step(uint32_t press_start_ms, uint32_t now_ms, uint32_t view_start_ms, uint32_t window_ms,
                        uint32_t hold_ms)
{
  if (press_start_ms - view_start_ms > window_ms)
  {
    return BootHold::Pass;
  }
  return now_ms - press_start_ms >= hold_ms ? BootHold::OpenService : BootHold::Swallow;
}

} // namespace smartpanel_ui

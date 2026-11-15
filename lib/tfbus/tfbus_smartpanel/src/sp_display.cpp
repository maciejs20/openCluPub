// SmartPanel display power and redraw (tfbus_smartpanel.h; SMART_PANEL_FM_4 7.0.6 `display.c` `disp_wake` 0x7e3c and
// the display time-out and redraw parts of `ui_task` 0x7464).  The model draws no pixels: a redraw clears the frame
// buffer (u8g2_FirstPage), makes the OLED show a page view instead of free-draw content and toggles the crossed
// "CLU" when the redraw reaches the sign; the screen itself is rendered from the snapshot (sp_snapshot.cpp).
#include "tfbus_smartpanel.h"

namespace tfbus::smartpanel
{

namespace
{

// Gesture bits that `ui_draw_gesture` 0x6ee0 shows (LEFT, RIGHT, UP, DOWN; not the proximity bit).
constexpr uint8_t kShownGestures = 0x1E;

}  // namespace

// `disp_wake` 0x7e3c: from off, the page is told (thermostat poll, deferred OnDraw) and OnDisplayOn queued; the
// display-off time restarts with ProximityTimeout.
void Model::disp_wake(uint32_t now_ms) noexcept
{
  if (display_off_)
  {
    page_on_display_power(false, now_ms);
    queue_display_event(1);
  }
  display_off_ = false;
  display_timer_.start_ms(now_ms, cfg_.proximity_timeout_ms);
}

// The display time-out of `ui_task`: a held momentary key keeps the display on (a wake), else the OLED goes off,
// the proximity report is re-armed, the page is told and OnDisplayOff queued.  Returns true when it went off.
bool Model::display_timeout(uint32_t now_ms) noexcept
{
  for (uint8_t q = 0; q < detail::kQuarters; ++q)
  {
    if (key_value(q) == 1 && keys_[q].mode == 0)
    {
      disp_wake(now_ms);
      return false;
    }
  }
  oled_on_ = false;
  display_off_ = true;
  prox_reported_ = false;
  page_on_display_power(true, now_ms);
  queue_display_event(0);
  return true;
}

// The redraw of `ui_task` (on request): drawn for a shown page 0 or buttons page, the time-out screen (state 5), a
// hint (state 2) and a type-4 page.  The crossed "CLU" toggles, and its 1000 ms timer restarts, when the link is
// lost and the redraw reaches the sign: not on the time-out screen, a shown gesture, PAGE ERROR, the page name hint
// or a status screen (modes other than 0, 4 and 9).
void Model::redraw(uint32_t now_ms) noexcept
{
  if (!redraw_)
  {
    return;
  }
  redraw_ = false;
  const uint8_t t = cur_type();
  const bool shown = page_state_ == detail::kStateShown;
  const bool drawn = (t == detail::kPageInactive && shown) || (t == detail::kPageButtons && shown) ||
                     page_state_ == detail::kStateTimeout || page_state_ == detail::kStateHint ||
                     t == detail::kPageUnset;
  if (!drawn)
  {
    return;
  }
  draw_clear();
  shown_free_draw_ = false;
  if (redraw_reaches_sign(t) && clu_lost_)
  {
    noclu_blink_ = !noclu_blink_;
    blink_timer_.start_ms(now_ms, detail::kNoCluBlinkMs);
  }
}

// True when a drawn redraw of a page of type `t` ends at the crossed-"CLU" sign.
bool Model::redraw_reaches_sign(uint8_t t) const noexcept
{
  if (page_state_ == detail::kStateTimeout || (gesture_flags_ & kShownGestures) != 0 || t == detail::kPageUnset)
  {
    return false;
  }
  if (page_state_ == detail::kStateHint && cfg_.page_display_mode == 1)
  {
    return false;
  }
  return net_state_ == detail::kNetNone || net_state_ == detail::kNetConnected ||
         net_state_ == detail::kNetFreeDrawAny;
}

}  // namespace tfbus::smartpanel

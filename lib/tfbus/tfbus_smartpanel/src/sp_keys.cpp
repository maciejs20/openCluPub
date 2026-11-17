// SmartPanel keys (tfbus_smartpanel.h; SMART_PANEL_FM_4 7.0.6 `touch.c`, `button.c`): the touch key of each quarter
// (mode, value, bistable edge: `touch_process` 0xb95c, `touch_key_set_value` 0xb8d0, `touch_key_set_mode` 0xb9f2),
// the key change handler `btn_on_quarter_change` 0x82ea with its event dispatch `btn_dispatch_event` 0x7f20 (block A
// values, DistributedLogic, the thermostat page), the key refresh of a shown page `btn_refresh_quarters` 0x8222 and
// the mode mask of 0x17 `btn_set_mode_mask` 0x8858.
#include "tfbus_smartpanel.h"

namespace tfbus::smartpanel
{

namespace
{

// Key modes and the values a locked key gives (`touch_key_value` 0xba28: 2 while locked; 3 after leaving locked).
constexpr uint8_t kMomentary = 0;
constexpr uint8_t kBistable = 1;
constexpr uint8_t kLocked = 2;
constexpr uint8_t kValueLocked = 2;
constexpr uint8_t kValueUnlocked = 3;
// LED colours of the key feedback (`led_feedback_on` colour 3, `led_feedback_off` 0).
constexpr uint8_t kColourOn = 3;
constexpr uint8_t kColourOff = 0;

}  // namespace

// Input: a widget pressed or released.  It counts as a touch (no proximity measurement for 500 ms); while cleaning
// the module does not scan the keys, so only the widget state is kept for the scan after the cleaning.
void Model::key(uint8_t quarter, bool pressed, uint32_t now_ms) noexcept
{
  if (quarter >= detail::kQuarters)
  {
    return;
  }
  phys_[quarter] = pressed;
  touch(now_ms);
  if (clean_cnt_ != 0)
  {
    return;
  }
  scan_key(quarter, now_ms);
}

// `touch_process` for one widget: momentary follows the touch (a key left locked keeps 3 until touched), bistable
// toggles on the press edge (0 -> 1, 1 -> 0, 3 -> 1), locked does nothing.
void Model::scan_key(uint8_t q, uint32_t now_ms) noexcept
{
  detail::TouchKey &k = keys_[q];
  const bool active = phys_[q];
  if (k.mode == kMomentary)
  {
    if (k.value != kValueUnlocked || active)
    {
      key_set_value(q, active ? 1 : 0, now_ms);
    }
    return;
  }
  if (k.mode != kBistable)
  {
    return;
  }
  if (!active)
  {
    k.edge = false;
    return;
  }
  if (k.edge)
  {
    return;
  }
  k.edge = true;
  if (k.value == 0 || k.value == kValueUnlocked)
  {
    key_set_value(q, 1, now_ms);
  }
  else if (k.value == 1)
  {
    key_set_value(q, 0, now_ms);
  }
}

// `touch_key_set_value` 0xb8d0: a changed value is stored and handled.
void Model::key_set_value(uint8_t q, uint8_t v, uint32_t now_ms) noexcept
{
  if (q >= detail::kQuarters || keys_[q].value == v)
  {
    return;
  }
  keys_[q].value = v;
  on_quarter_change(q, now_ms);
}

// `touch_key_set_mode` 0xb9f2: locked sets value 2, leaving locked sets value 3 (both handled as a change).
void Model::key_set_mode(uint8_t q, uint8_t m, uint32_t now_ms) noexcept
{
  if (q >= detail::kQuarters)
  {
    return;
  }
  const uint8_t old = keys_[q].mode;
  keys_[q].mode = m;
  if (m == kLocked)
  {
    key_set_value(q, kValueLocked, now_ms);
  }
  else if (old == kLocked)
  {
    key_set_value(q, kValueUnlocked, now_ms);
  }
}

// `touch_key_set` 0xb9d0: mode and value without a change report.
void Model::key_set(uint8_t q, uint8_t m, uint8_t v) noexcept
{
  keys_[q].value = v;
  keys_[q].mode = m;
}

// `touch_key_value` 0xba28: the value, 2 while locked.
uint8_t Model::key_value(uint8_t q) const noexcept
{
  return q < detail::kQuarters ? key_value_of(keys_[q]) : kValueLocked;
}

// The value of one key, 2 while locked (`touch_key_value` 0xba28 without the index check).
uint8_t Model::key_value_of(const detail::TouchKey &k) noexcept
{
  return k.mode != kLocked ? k.value : kValueLocked;
}

// `btn_on_quarter_change` 0x82ea: wake / redraw by the key mode, the event dispatch with the click feedback and the
// LED feedback; a buttons-page event stores the value in the button and refreshes the quarters without LED codes.
// `q` is 0..3, checked by every caller (key input, value set, all quarters); the key is read without a second index
// check, so GCC sees no out-of-range path (-Warray-bounds, 1.10.1).
void Model::on_quarter_change(uint8_t q, uint32_t now_ms) noexcept
{
  const detail::TouchKey &k = keys_[q];
  const uint8_t v = key_value_of(k);
  const uint8_t m = k.mode;
  if (m <= kBistable)
  {
    disp_wake(now_ms);
  }
  redraw_ = redraw_ || m == kBistable || m == kLocked;
  bool store = true;
  if (v == 1)
  {
    if (dispatch_event(q, 1, store, now_ms))
    {
      click_feedback(now_ms);
      led_set_if_idle(q, kColourOn);
    }
  }
  else if (v == kValueLocked || v == kValueUnlocked)
  {
    if (dispatch_event(q, v, store, now_ms))
    {
      led_set_if_idle(q, kColourOff);
    }
  }
  else if (dispatch_event(q, v, store, now_ms))
  {
    if (k.mode == kBistable)
    {
      click_feedback(now_ms);
    }
    led_set_if_idle(q, kColourOff);
  }
  if (!store)
  {
    const uint8_t b = quarter_button(static_cast<uint8_t>(q + 1));
    if (b >= 1 && b <= detail::kButtons)
    {
      buttons_[b - 1].value = v;
    }
    refresh_quarters(true);
  }
}

// `btn_dispatch_event` 0x7f20: suppressed while the cleaning ends; only in page states 3, 6 and 7 and not on page 0
// without a CLU; the thermostat page takes the key; else events 0/1 go to block A and the DL tracking and the value
// is stored by the caller (`store` false).  Returns false when the event is ignored.
bool Model::dispatch_event(uint8_t q, uint8_t ev, bool &store, uint32_t now_ms) noexcept
{
  store = true;
  if (suppress_)
  {
    return true;
  }
  const bool state_ok = page_state_ == detail::kStateDrawing || page_state_ == detail::kStateShown ||
                        page_state_ == detail::kStateContent;
  if (!state_ok || (cur_type() == detail::kPageInactive && clu_lost_))
  {
    return false;
  }
  if (cur_type() == detail::kPageThermostat)
  {
    return therm_on_key(q, ev, now_ms);
  }
  store = false;
  if (ev > 1)
  {
    return true;
  }
  queue_button_state(quarter_button(static_cast<uint8_t>(q + 1)), ev);
  dl_track_key(q, ev, now_ms);
  return true;
}

// `btn_click_feedback` 0x8200: the click beep when BuzzerValue != 0 (no buzzer, A-116) and a display wake.
void Model::click_feedback(uint32_t now_ms) noexcept
{
  disp_wake(now_ms);
}

// `btn_refresh_quarters` 0x8222: nothing on a type-4 page; the thermostat page clears keys and LEDs (full refresh
// only); else every quarter gets the mode and value of its button (a momentary key released in a full refresh),
// in a full refresh also its stored LED code (2 -> colour 3 steady, 4 -> colour 2 steady), and the press LED.
void Model::refresh_quarters(bool partial) noexcept
{
  const uint8_t t = cur_type();
  if (t == detail::kPageUnset)
  {
    return;
  }
  if (t == detail::kPageThermostat)
  {
    if (partial)
    {
      return;
    }
    for (uint8_t q = 0; q < detail::kQuarters; ++q)
    {
      key_set(q, 0, 0);
      led_apply_cmd(q, 0);
      led_set_if_idle(q, kColourOff);
    }
    return;
  }
  for (uint8_t q = 1; q <= detail::kQuarters; ++q)
  {
    const uint8_t mode = quarter_mode(q);
    const uint8_t value = (!partial && mode == kMomentary) ? 0 : quarter_value(q);
    if (!partial || mode != kMomentary)
    {
      key_set(static_cast<uint8_t>(q - 1), mode, value);
    }
    if (!partial)
    {
      const uint8_t code = quarter_led(q);
      led_apply_cmd(static_cast<uint8_t>(q - 1), (code & 2) != 0 ? 2 : ((code & 4) != 0 ? 4 : 0));
    }
    led_set_if_idle(static_cast<uint8_t>(q - 1), value == 1 ? kColourOn : kColourOff);
  }
}

// `btn_process_all_quarters` 0x82d6: the change handler for every quarter.
void Model::process_all_quarters(uint32_t now_ms) noexcept
{
  for (uint8_t q = 0; q < detail::kQuarters; ++q)
  {
    on_quarter_change(q, now_ms);
  }
}

// `btn_set_mode_mask` 0x8858: every button of the mask gets the mode, and every quarter of the shown page that holds
// it the key mode.
void Model::set_mode_mask(uint16_t mask, uint8_t mode, uint32_t now_ms) noexcept
{
  for (uint8_t i = 0; i < detail::kButtons; ++i)
  {
    if (((mask >> i) & 1U) == 0)
    {
      continue;
    }
    buttons_[i].mode = mode;
    for (uint8_t q = 1; q <= detail::kQuarters; ++q)
    {
      if (quarter_is_button(q, static_cast<uint8_t>(i + 1)))
      {
        key_set_mode(static_cast<uint8_t>(q - 1), mode, now_ms);
      }
    }
  }
}

}  // namespace tfbus::smartpanel

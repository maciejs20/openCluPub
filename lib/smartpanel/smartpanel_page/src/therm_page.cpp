// Thermostat page state machine of the emulated SmartPanel module (7.0.6 behaviour, A-38): implementation of
// therm_page.h.  Pure logic, no hardware, no Lua; the caller executes the returned requests and events.
// Source: docs/non-free/smartpanel-firmware/code/therm.c (therm_on_value, therm_activate, therm_step_setpoint,
// therm_key_press, therm_key_long, therm_key_release, therm_tick, therm_thread), page.c (key timer).

#include "therm_page.h"

namespace smartpanel
{

namespace
{

// True once `at` has been reached by `now` (wrap-safe for intervals below 2^31 ms).
bool reached(std::uint32_t now, std::uint32_t at)
{
  return static_cast<std::int32_t>(now - at) >= 0;
}

// Appends one request to `out` (bounded by kThermMaxRequests).
void push(ThermOutput &out, PanelReqKind kind, std::uint8_t obj_nr, std::uint16_t feature, std::uint32_t value)
{
  if (out.req_count >= kThermMaxRequests)
  {
    return;
  }
  ThermRequest &r = out.req[out.req_count++];
  r.kind = kind;
  r.obj_nr = obj_nr;
  r.feature = feature;
  r.value = value;
}

// Object slot number 1..4 of the shown thermostat (frame byte 3 and the X of OnThermXModeButtonClick).
std::uint8_t obj_nr_of(const ThermPage &p)
{
  return static_cast<std::uint8_t>(p.slot + 1u);
}

// therm_dirty_mark: 4 stays 4 ("send now"); otherwise 1 from idle, 3 from any other state.
void dirty_mark(ThermPending &flag, ThermPending to)
{
  if (to == ThermPending::SendNow)
  {
    flag = to;
    return;
  }
  flag = flag == ThermPending::Idle ? ThermPending::ToSend : ThermPending::ChangedWhileSent;
}

// therm_dirty_advance: 3 -> 4, 2 -> 0; true when the flag is still set afterwards.
bool dirty_advance(ThermPending &flag)
{
  if (flag == ThermPending::ChangedWhileSent)
  {
    flag = ThermPending::SendNow;
  }
  else if (flag == ThermPending::Sent)
  {
    flag = ThermPending::Idle;
  }
  return flag != ThermPending::Idle;
}

// True for the flags the thread sends (1 to send, 4 send now).
bool to_send(ThermPending flag)
{
  return flag == ThermPending::ToSend || flag == ThermPending::SendNow;
}

// After a send: 1 -> 2 (sent), 4 -> 0.
void after_send(ThermPending &flag)
{
  flag = flag == ThermPending::ToSend ? ThermPending::Sent : ThermPending::Idle;
}

// A reply may overwrite the set point / Mode only while its flag is 0 or 2.
bool reply_may_set(ThermPending flag)
{
  return flag == ThermPending::Idle || flag == ThermPending::Sent;
}

// therm_activate(2): values unknown (State and the heat/cool byte stay), flags cleared, read at once.
void activate(ThermPage &p, std::uint32_t now)
{
  p.v.mode = kThermModeUnknown;
  p.v.curr = kThermValueUnknown;
  p.v.setpoint = kThermValueUnknown;
  p.complete = false;
  p.pend_point = ThermPending::Idle;
  p.pend_mode = ThermPending::Idle;
  p.pend_state = ThermPending::Idle;
  p.group_armed = false;
  p.group_sent = false;
  p.group_failed = false;
  p.cycle_armed = true;
  p.cycle_at = now;
  p.reply_seen = true;
}

// Data complete (drawn values) once Mode, CurrentTemp and the set point are not unknown; stays set until the
// next activate (a stale cycle does not clear it).
void update_complete(ThermPage &p)
{
  if (p.v.mode < kThermModeUnknown && p.v.curr != kThermValueUnknown && p.v.setpoint != kThermValueUnknown)
  {
    p.complete = true;
  }
}

// Value of a single reply as the module reads it: the low 16 bits as int16.
std::int16_t reply_int16(std::uint32_t value)
{
  return static_cast<std::int16_t>(static_cast<std::uint16_t>(value & 0xFFFFu));
}

// One feature of a single reply (therm_on_value): 3 and 12 both set the set point, 6 State, 8 Mode, 14
// CurrentTemp; another feature clears "reply seen".
void apply_single(ThermPage &p, std::uint16_t feature, std::int16_t v)
{
  switch (feature)
  {
    case kThermFeatPointValue:
    case kThermFeatTargetTemp:
      if (reply_may_set(p.pend_point))
      {
        p.v.setpoint = v;
      }
      break;
    case kThermFeatState:
      if (p.pend_state == ThermPending::Idle)
      {
        p.v.state_on = v != 0;
      }
      break;
    case kThermFeatMode:
      if (reply_may_set(p.pend_mode))
      {
        p.v.mode = static_cast<std::uint8_t>(v / 10);
      }
      break;
    case kThermFeatCurrentTemp:
      p.v.curr = v;
      break;
    default:
      p.reply_seen = false;
      break;
  }
}

// The sends of the thread (0xC2C0): set point (feature 3, only when not unknown/hidden), Mode, State.
void send_changes(ThermPage &p, ThermOutput &out)
{
  if (to_send(p.pend_point))
  {
    if (p.v.setpoint > kThermValueHidden)
    {
      push(out, PanelReqKind::Set, obj_nr_of(p), kThermFeatPointValue,
           static_cast<std::uint32_t>(static_cast<std::int32_t>(p.v.setpoint)));
    }
    after_send(p.pend_point);
  }
  if (to_send(p.pend_mode))
  {
    push(out, PanelReqKind::Set, obj_nr_of(p), kThermFeatMode, p.v.mode * 10u);
    after_send(p.pend_mode);
  }
  if (p.pend_state == ThermPending::SendNow)
  {
    push(out, PanelReqKind::Set, obj_nr_of(p), kThermFeatState, p.v.state_on ? 10u : 0u);
    p.pend_state = ThermPending::Idle;
  }
}

// Feature of the set point by Mode: PointValue in Manual, TargetTemp otherwise.
std::uint16_t setpoint_feature(const ThermPage &p)
{
  return p.v.mode == kThermModeManual ? kThermFeatPointValue : kThermFeatTargetTemp;
}

// Start of a poll cycle: a cycle without any reply makes Mode, CurrentTemp and the set point unknown, then the
// group get.
void start_cycle(ThermPage &p, std::uint32_t now, ThermOutput &out)
{
  if (!p.reply_seen)
  {
    p.v.curr = kThermValueUnknown;
    p.v.setpoint = kThermValueUnknown;
    p.v.mode = kThermModeUnknown;
  }
  p.reply_seen = false;
  p.cycle_armed = false;
  p.group_armed = true;
  p.group_since = now;
  p.group_sent = false;
  p.group_failed = false;
  push(out, PanelReqKind::Get, obj_nr_of(p), kThermFeatGroup, 0u);
}

// End of a cycle: next one t.cycle_ms later; a shown object that lost its name is left (next named object).
void end_cycle(ThermPage &p, std::uint32_t now, const ThermTiming &t)
{
  p.group_armed = false;
  p.cycle_armed = true;
  p.cycle_at = now + t.cycle_ms;
  if (((p.named_mask >> p.slot) & 1u) == 0u)
  {
    const int next = therm_next_named(p.named_mask, p.slot);
    if (next >= 0)
    {
      p.slot = static_cast<std::uint8_t>(next);
      activate(p, now);
    }
  }
}

// No group reply within the wait: the four single gets Mode, CurrentTemp, State, set point.
void send_single_gets(ThermPage &p, std::uint32_t now, const ThermTiming &t, ThermOutput &out)
{
  const std::uint8_t nr = obj_nr_of(p);
  push(out, PanelReqKind::Get, nr, kThermFeatMode, 0u);
  push(out, PanelReqKind::Get, nr, kThermFeatCurrentTemp, 0u);
  push(out, PanelReqKind::Get, nr, kThermFeatState, 0u);
  push(out, PanelReqKind::Get, nr, setpoint_feature(p), 0u);
  end_cycle(p, now, t);
}

// Thread pass outside the group wait: sends, then a due cycle, else the set-point re-read when it is unknown
// (get 3/12, the set point hidden until the reply).
void thread_pass(ThermPage &p, std::uint32_t now, bool poll_allowed, ThermOutput &out)
{
  send_changes(p, out);
  if (poll_allowed && p.cycle_armed && reached(now, p.cycle_at))
  {
    start_cycle(p, now, out);
    return;
  }
  if (p.v.setpoint == kThermValueUnknown)
  {
    push(out, PanelReqKind::Get, obj_nr_of(p), setpoint_feature(p), 0u);
    p.v.setpoint = kThermValueHidden;
  }
}

// Mode hold (0xBDB6): refused while a set-point change is pending (the advance may send it); Off -> on (in Auto
// when Mode < 7), Manual -> Auto, Mode 1..6 -> Off, other Mode -> Mode sent again and the poll restarted.
void hold_mode(ThermPage &p, std::uint32_t now, const ThermTiming &t)
{
  if (dirty_advance(p.pend_point))
  {
    return;
  }
  const bool to_auto = (!p.v.state_on || p.v.mode == kThermModeManual) && p.v.mode < kThermModeFirstOther;
  if (!p.v.state_on)
  {
    p.v.state_on = true;
    dirty_mark(p.pend_state, ThermPending::SendNow);
  }
  else if (p.v.mode < kThermModeFirstOther && !to_auto)
  {
    p.v.state_on = false;
    dirty_mark(p.pend_state, ThermPending::SendNow);
    p.v.setpoint = kThermValueHidden;
  }
  else if (p.v.mode >= kThermModeFirstOther)
  {
    dirty_mark(p.pend_mode, ThermPending::SendNow);
    p.cycle_armed = true;
    p.cycle_at = now + t.cycle_ms;
  }
  if (to_auto)
  {
    p.v.mode = kThermModeAuto;
    dirty_mark(p.pend_mode, ThermPending::SendNow);
    p.v.setpoint = kThermValueUnknown;
  }
}

// Hold handler of the pressed field (once, at t.hold_ms): mode hold, or the next page for the next field.
void on_hold(ThermPage &p, std::uint32_t now, const ThermTiming &t)
{
  if (p.btn_big_icon)
  {
    return;
  }
  if (p.btn == ThermButton::Mode)
  {
    hold_mode(p, now, t);
  }
  else if (p.btn == ThermButton::Next)
  {
    p.next_page_req = true;
  }
}

// Idle tick (therm_tick): set-point and Mode flags advance; a requested next page is done.
void on_idle(ThermPage &p, ThermOutput &out)
{
  if (p.btn_big_icon)
  {
    return;
  }
  dirty_advance(p.pend_point);
  dirty_advance(p.pend_mode);
  if (p.next_page_req)
  {
    p.next_page_req = false;
    out.next_page = true;
  }
}

// End of the group wait: a failed group reply at once; else t.group_wait_ms after the request, or after it was
// sent (wait_from_send; nothing before that).
bool group_wait_over(const ThermPage &p, std::uint32_t now, const ThermTiming &t)
{
  if (p.group_failed)
  {
    return true;
  }
  if (t.wait_from_send && !p.group_sent)
  {
    return false;
  }
  return now - p.group_since >= t.group_wait_ms;
}

// -/+ press (therm_step_setpoint): refused with an unknown or hidden set point; with State off accepted without a
// change; with State on a schedule mode (1..6) switches to Manual (sent at once) and the set point steps.
bool press_step(ThermPage &p, bool up)
{
  if (!therm_value_known(p.v.setpoint))
  {
    return false;
  }
  if (!p.v.state_on)
  {
    return true;
  }
  if (p.v.mode != kThermModeManual && p.v.mode < kThermModeFirstOther)
  {
    p.v.mode = kThermModeManual;
    dirty_mark(p.pend_mode, ThermPending::SendNow);
  }
  p.v.setpoint = therm_step_setpoint(p.v.setpoint, p.v.curr, up);
  dirty_mark(p.pend_point, ThermPending::ToSend);
  return true;
}

// Next-field press: refused while a set-point change is pending (the two advances may send it); with two or
// more named objects the next one is shown at once, with one the page changes at the idle tick.  Returns false when
// refused.
bool press_next(ThermPage &p, std::uint32_t now)
{
  const bool first_clear = !dirty_advance(p.pend_point);
  if (dirty_advance(p.pend_point) || !first_clear)
  {
    return false;
  }
  if (therm_named_count(p.named_mask) < 2)
  {
    p.next_page_req = true;
    return true;
  }
  p.slot = static_cast<std::uint8_t>(therm_next_named(p.named_mask, p.slot));
  activate(p, now);
  return true;
}

} // namespace

// Number of named Object slots in `named_mask` (bits 0..3).
int therm_named_count(std::uint8_t named_mask)
{
  int n = 0;
  for (int i = 0; i < kThermSlots; ++i)
  {
    n += (named_mask >> i) & 1u;
  }
  return n;
}

// Lowest named slot (0..3), or -1 when no slot is named.
int therm_first_named(std::uint8_t named_mask)
{
  for (int i = 0; i < kThermSlots; ++i)
  {
    if (((named_mask >> i) & 1u) != 0u)
    {
      return i;
    }
  }
  return -1;
}

// Next named slot after `slot` with wrap-around, or -1 when no slot is named.
int therm_next_named(std::uint8_t named_mask, int slot)
{
  for (int step = 1; step <= kThermSlots; ++step)
  {
    const int i = (slot + step) % kThermSlots;
    if (((named_mask >> i) & 1u) != 0u)
    {
      return i;
    }
  }
  return -1;
}

// True when `v` is neither unknown nor hidden.
bool therm_value_known(std::int16_t v)
{
  return v != kThermValueUnknown && v != kThermValueHidden;
}

// New set point after a -/+ press.
std::int16_t therm_step_setpoint(std::int16_t setpoint, std::int16_t current, bool up)
{
  const int base = setpoint == 0 ? current : setpoint;
  const int grid = base / static_cast<int>(kThermSetPointStepTenths) * static_cast<int>(kThermSetPointStepTenths);
  if (!up)
  {
    const int next = grid - static_cast<int>(kThermSetPointStepTenths);
    return static_cast<std::int16_t>(next < 0 ? 0 : next);
  }
  const int next = grid + static_cast<int>(kThermSetPointStepTenths);
  const int max = static_cast<int>(kThermSetPointMaxTenths);
  return static_cast<std::int16_t>(next > max ? max : next);
}

// Shows thermostat page `page_idx` with the named slots `named_mask`.
void therm_page_show(ThermPage &p, std::uint8_t page_idx, std::uint8_t named_mask, std::uint32_t now)
{
  if (p.shown && p.page_idx == page_idx)
  {
    p.named_mask = named_mask;
    return;
  }
  // State and the heat/cool byte survive in the module across page changes.
  const ThermValues keep = p.v;
  therm_page_hide(p);
  p.v.state_on = keep.state_on;
  p.v.ac_icon = keep.ac_icon;
  p.shown = true;
  p.page_idx = page_idx;
  p.named_mask = named_mask;
  const int first = therm_first_named(named_mask);
  p.slot = static_cast<std::uint8_t>(first < 0 ? 0 : first);
  activate(p, now);
}

// No thermostat page shown: drop the page state (State and the heat/cool byte stay, as in the module).
void therm_page_hide(ThermPage &p)
{
  const ThermValues keep = p.v;
  p = ThermPage{};
  p.v.state_on = keep.state_on;
  p.v.ac_icon = keep.ac_icon;
}

// Time step of the page.
void therm_page_tick(ThermPage &p, std::uint32_t now, bool poll_allowed, const ThermTiming &t, ThermOutput &out)
{
  if (!p.shown)
  {
    return;
  }
  if (p.btn_down && !p.btn_hold_done && now - p.btn_press_ms >= t.hold_ms)
  {
    p.btn_hold_done = true;
    on_hold(p, now, t);
  }
  if (p.idle_armed && reached(now, p.idle_at))
  {
    p.idle_armed = false;
    on_idle(p, out);
  }
  // Display power on: poll now (therm_poll_ctl(0)).
  if (poll_allowed && !p.poll_was_allowed)
  {
    p.cycle_armed = true;
    p.cycle_at = now;
  }
  p.poll_was_allowed = poll_allowed;
  // No named object: no requests.
  if (p.named_mask == 0u)
  {
    return;
  }
  if (p.group_armed)
  {
    if (group_wait_over(p, now, t))
    {
      send_single_gets(p, now, t, out);
    }
    return;
  }
  thread_pass(p, now, poll_allowed, out);
}

// Touch on field `b`; a refused next / -/+ press sets out.refused (therm_key_press 0xbd42).
void therm_page_press(ThermPage &p, ThermButton b, bool big_icon, std::uint32_t now, ThermOutput &out)
{
  if (!p.shown)
  {
    return;
  }
  p.btn_down = true;
  p.btn = b;
  p.btn_big_icon = big_icon;
  p.btn_hold_done = false;
  p.btn_press_ms = now;
  p.idle_armed = false;
  if (big_icon)
  {
    return;
  }
  if (b == ThermButton::Next)
  {
    out.refused = !press_next(p, now);
  }
  else if (b == ThermButton::Minus || b == ThermButton::Plus)
  {
    out.refused = !press_step(p, b == ThermButton::Plus);
  }
}

// The group get of the running cycle was sent: its wait starts.
void therm_page_request_sent(ThermPage &p, const ThermRequest &r, std::uint32_t now)
{
  if (p.group_armed && !p.group_sent && r.kind == PanelReqKind::Get && r.feature == kThermFeatGroup)
  {
    p.group_sent = true;
    p.group_since = now;
  }
}

// A group reply without the 7: the wait ends at the next tick; it counts as a reply.
void therm_page_group_failed(ThermPage &p)
{
  p.reply_seen = true;
  if (p.group_armed)
  {
    p.group_failed = true;
  }
}

// Release of field `b`: click before t.click_ms, then the idle tick t.idle_ms later.
void therm_page_release(ThermPage &p, ThermButton b, std::uint32_t now, const ThermTiming &t, ThermOutput &out)
{
  if (!p.shown || !p.btn_down || p.btn != b)
  {
    return;
  }
  p.btn_down = false;
  const bool click = !p.btn_hold_done && now - p.btn_press_ms < t.click_ms;
  if (click && (p.btn_big_icon || b == ThermButton::Mode))
  {
    out.mode_click = true;
    out.mode_click_nr = obj_nr_of(p);
  }
  p.idle_armed = true;
  p.idle_at = now + t.idle_ms;
}

// Reply to a single get.
void therm_page_reply(ThermPage &p, std::uint8_t page_idx, std::uint8_t obj_nr, std::uint16_t feature,
                      std::uint32_t value)
{
  if (!p.shown || page_idx != p.page_idx || obj_nr != obj_nr_of(p))
  {
    return;
  }
  p.reply_seen = true;
  apply_single(p, feature, reply_int16(value));
  update_complete(p);
}

// Group reply with the 7 values in kThermGroupFeatures order.
void therm_page_group_reply(ThermPage &p, std::uint8_t page_idx, std::uint8_t obj_nr,
                            const std::int16_t (&values)[kThermGroupCount], std::uint32_t now,
                            const ThermTiming &t)
{
  if (!p.shown || page_idx != p.page_idx || obj_nr != obj_nr_of(p))
  {
    return;
  }
  p.reply_seen = true;
  if (reply_may_set(p.pend_mode))
  {
    p.v.mode = static_cast<std::uint8_t>(values[0] / 10);
  }
  if (p.pend_state == ThermPending::Idle)
  {
    p.v.state_on = values[1] != 0;
  }
  if (reply_may_set(p.pend_point))
  {
    p.v.setpoint = p.v.mode == kThermModeManual ? values[4] : values[3];
  }
  p.v.ac_icon = static_cast<std::uint8_t>(values[5] & 0xFF);
  p.v.curr = values[2];
  update_complete(p);
  if (p.group_armed)
  {
    end_cycle(p, now, t);
  }
}

} // namespace smartpanel

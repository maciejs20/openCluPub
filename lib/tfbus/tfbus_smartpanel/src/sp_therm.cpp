// SmartPanel thermostat page glue (tfbus_smartpanel.h): the module's thermostat thread (`therm.c` `therm_thread`
// 0xbed0, `therm_activate` 0xbbd4, `therm_on_key` 0x7e6c, `therm_on_value` 0xba92, `therm_on_display` 0xbbb8) on top
// of lib/smartpanel/smartpanel_page therm_page (the 7.0.6 page state machine).  therm_page returns its requests as a
// list; the module puts them into block C one at a time, each when block C is free (`tfb_event_block_busy`), so the
// glue keeps them in a queue and tells therm_page when the CLU took one (the group wait starts then, as in the
// module's state 0x421).  A get carries the current Mode as its value (the register the module passes, seen as
// 02 / 04 on the house bus, docs/tf-bus/README.md §4.2).
#include "tfbus_smartpanel.h"

namespace tfbus::smartpanel
{

namespace
{

// Activation kinds of `therm_activate`: 0 stop, 1 select object 1, 2 start.
constexpr uint8_t kStop = 0;
constexpr uint8_t kStart = 2;
// DL "armed" value of the thermostat page (`therm_activate(2)`: dl_set_enabled(3), i.e. not the buttons page 1).
constexpr uint8_t kDlThermostat = 3;
// Group reply: byte 0 = 7 (`therm_on_value`); feature 0xFE; value bytes from payload byte 7.
constexpr uint8_t kGroupMarker = 7;
constexpr uint8_t kFeatureGroup = 0xFE;
constexpr std::size_t kFeatureAt = 5;
constexpr std::size_t kValueAt = 7;
// Block B kind of the mode-key click (OnThermXModeButtonClick).
constexpr uint8_t kKindThermClick = 5;
// Widest custom icon with the normal keys (`therm_key_press`: g_therm_icon_w < 0x41).
constexpr uint8_t kThermIconMaxPx = 64;

// LE16 at p as int16.
int16_t le16s(const uint8_t *p) noexcept
{
  return static_cast<int16_t>(static_cast<uint16_t>(p[0] | (p[1] << 8)));
}

// Milliseconds until the deadline `at` (0 when reached; wrap-safe below 2^31).
uint32_t until(uint32_t at, uint32_t now) noexcept
{
  const auto d = static_cast<int32_t>(at - now);
  return d <= 0 ? 0 : static_cast<uint32_t>(d);
}

}  // namespace

// `therm_activate`: 0 stops the page (its queued requests are dropped with the thread), 2 starts it with every
// value unknown; a start on the shown page keeps the shown object (the module keeps g_therm_obj while active).
void Model::therm_activate(uint8_t how, uint32_t now_ms) noexcept
{
  if (how == kStop)
  {
    ::smartpanel::therm_page_hide(therm_);
    therm_req_count_ = 0;
    therm_inflight_set_ = false;
    therm_lost_timer_.stop();
    return;
  }
  if (how != kStart || page_nr_ == 0)
  {
    return;
  }
  const auto idx = static_cast<uint8_t>(page_nr_ - 1);
  const bool same = therm_.shown && therm_.page_idx == idx;
  const uint8_t slot = therm_.slot;
  ::smartpanel::therm_page_hide(therm_);
  ::smartpanel::therm_page_show(therm_, idx, therm_named_mask(), now_ms);
  if (same)
  {
    therm_.slot = slot;
  }
  therm_req_count_ = 0;
  therm_inflight_set_ = false;
  dl_armed_ = kDlThermostat;
}

// `therm_on_display(1)` from the NO CLU change: State off, the page redraws at once (and every 1000 ms with the
// blinking crossed "CLU").
void Model::therm_on_display_lost(uint32_t now_ms) noexcept
{
  therm_.v.state_on = false;
  therm_lost_timer_.start_ms(now_ms, 0);
}

// One pass of the thermostat thread: the request in block C reported as sent once block C is free, the page's time
// step (polling while the display is on), in NO CLU only the redraw timer (no requests), then the next queued
// request into block C when it is free.
void Model::therm_thread(uint32_t now_ms) noexcept
{
  if (!therm_.shown)
  {
    return;
  }
  if (therm_inflight_set_ && event_block_busy() == 0)
  {
    therm_inflight_set_ = false;
    ::smartpanel::therm_page_request_sent(therm_, therm_inflight_, now_ms);
  }
  ::smartpanel::ThermOutput out;
  ::smartpanel::therm_page_tick(therm_, now_ms, !display_off_, therm_timing_, out);
  if (clu_lost_)
  {
    out.req_count = 0;
    if (therm_lost_timer_.expired(now_ms))
    {
      noclu_blink_ = !noclu_blink_;
      therm_lost_timer_.start_ms(now_ms, detail::kThermNoCluRedrawMs);
    }
  }
  therm_take(out, now_ms);
  if (clu_lost_ || therm_req_count_ == 0 || event_block_busy() != 0)
  {
    return;
  }
  const ::smartpanel::ThermRequest r = therm_req_[0];
  const uint32_t value = r.kind == ::smartpanel::PanelReqKind::Get ? therm_.v.mode : r.value;
  if (queue_event(static_cast<uint8_t>(r.kind), page_nr_, r.obj_nr, static_cast<uint8_t>(r.feature), value))
  {
    therm_inflight_ = r;
    therm_inflight_set_ = true;
    for (uint8_t i = 1; i < therm_req_count_; ++i)
    {
      therm_req_[i - 1] = therm_req_[i];
    }
    --therm_req_count_;
  }
}

// What a therm_page call returned: requests into the queue (beyond its size dropped), the mode-key click as block B
// kind 5 (page, object), the next page.
void Model::therm_take(const ::smartpanel::ThermOutput &out, uint32_t now_ms) noexcept
{
  for (uint8_t i = 0; i < out.req_count && therm_req_count_ < therm_req_.size(); ++i)
  {
    therm_req_[therm_req_count_++] = out.req[i];
  }
  if (out.mode_click)
  {
    queue_page_event(page_nr_, out.mode_click_nr, kKindThermClick);
  }
  if (out.next_page)
  {
    page_change_by_cmd(true, now_ms);
  }
}

// `therm_on_key`: press / release of quarter q on the thermostat page (keys 1 mode, 2 next, 3 minus, 4 plus), with
// the big-icon keys when the drawn custom icon is wider than 64 px.  A refused press lights the key LED in colour 2
// (`led_feedback_press`) and returns false (no click feedback).
bool Model::therm_on_key(uint8_t q, uint8_t ev, uint32_t now_ms) noexcept
{
  ::smartpanel::ThermOutput out;
  const auto b = static_cast<::smartpanel::ThermButton>(q % detail::kQuarters);
  if (ev == 1)
  {
    ::smartpanel::therm_page_press(therm_, b, therm_icon_w_ > kThermIconMaxPx, now_ms, out);
  }
  else
  {
    ::smartpanel::therm_page_release(therm_, b, now_ms, therm_timing_, out);
  }
  therm_take(out, now_ms);
  if (out.refused)
  {
    led_set_if_idle(q, 2);
    return false;
  }
  return true;
}

// `therm_on_value` (0x31 sub 0x13: [5] feature, [7..8] LE16 value; page and object bytes are not compared): a
// single feature, or the group reply 0xFE starting with 7 ([8..9] Mode x 10, [10..11] State, [12..13] CurrentTemp,
// [14..15] TargetTemp, [16..17] PointValue, [18] heat/cool code); a group reply without the 7 only marks a reply.
void Model::therm_on_value(const uint8_t *p, uint32_t now_ms) noexcept
{
  const uint8_t feature = p[kFeatureAt];
  const uint8_t *v = p + kValueAt;
  const auto obj = static_cast<uint8_t>(therm_.slot + 1);
  if (feature != kFeatureGroup)
  {
    ::smartpanel::therm_page_reply(therm_, therm_.page_idx, obj, feature, static_cast<uint16_t>(v[0] | (v[1] << 8)));
    return;
  }
  if (v[0] != kGroupMarker)
  {
    ::smartpanel::therm_page_group_failed(therm_);
    return;
  }
  const int16_t values[::smartpanel::kThermGroupCount] = {le16s(v + 1), le16s(v + 3), le16s(v + 5), le16s(v + 7),
                                                          le16s(v + 9), static_cast<int16_t>(v[11]), 0};
  ::smartpanel::therm_page_group_reply(therm_, therm_.page_idx, obj, values, now_ms, therm_timing_);
}

// Bits of the objects of the shown page with a name (therm_page named slots).
uint8_t Model::therm_named_mask() const noexcept
{
  uint8_t mask = 0;
  if (page_nr_ == 0)
  {
    return 0;
  }
  for (uint8_t i = 0; i < detail::kObjects; ++i)
  {
    if (pages_[page_nr_ - 1].obj[i].name[0] != 0)
    {
      mask = static_cast<uint8_t>(mask | (1U << i));
    }
  }
  return mask;
}

// Milliseconds until the thermostat glue has work: a request into a free block C, a change to send, the poll start
// after a wake, the set-point re-read, and the page's deadlines (hold, idle tick, group wait, next cycle).
uint32_t Model::therm_ms_left(uint32_t now_ms) const noexcept
{
  if (!therm_.shown)
  {
    return UINT32_MAX;
  }
  if (therm_work_now())
  {
    return 0;
  }
  const bool named = therm_.named_mask != 0;
  uint32_t m = therm_lost_timer_.ms_left(now_ms);
  // Keeps the earlier of the deadline so far and v.
  const auto take = [&m](uint32_t v) noexcept { m = v < m ? v : m; };
  if (therm_.btn_down && !therm_.btn_hold_done)
  {
    take(until(therm_.btn_press_ms + therm_timing_.hold_ms, now_ms));
  }
  if (therm_.idle_armed)
  {
    take(until(therm_.idle_at, now_ms));
  }
  if (named && therm_.group_armed)
  {
    if (therm_.group_sent || !therm_timing_.wait_from_send)
    {
      take(until(therm_.group_since + therm_timing_.group_wait_ms, now_ms));
    }
  }
  else if (named && therm_.cycle_armed && !display_off_)
  {
    take(until(therm_.cycle_at, now_ms));
  }
  return m;
}

// True when the next thermostat pass has work at once: a queued request and a free block C, a change to send (not
// during the group wait, where therm_page sends nothing), the poll start after a display change, the set-point
// re-read.
bool Model::therm_work_now() const noexcept
{
  const bool named = therm_.named_mask != 0;
  if ((!clu_lost_ && therm_req_count_ != 0 && event_block_busy() == 0) ||
      (therm_inflight_set_ && event_block_busy() == 0) || (therm_.group_armed && therm_.group_failed))
  {
    return true;
  }
  if (named && therm_sends_pending() && !therm_.group_armed)
  {
    return true;
  }
  return therm_.poll_was_allowed != !display_off_ ||
         (named && !therm_.group_armed && therm_.v.setpoint == ::smartpanel::kThermValueUnknown);
}

// True when a set-point, Mode or State change waits to be sent (therm_page sends 1 "to send" and 4 "send now").
bool Model::therm_sends_pending() const noexcept
{
  using ::smartpanel::ThermPending;
  // A flag the thread sends.
  const auto send = [](ThermPending f) noexcept { return f == ThermPending::ToSend || f == ThermPending::SendNow; };
  return send(therm_.pend_point) || send(therm_.pend_mode) || therm_.pend_state == ThermPending::SendNow;
}

}  // namespace tfbus::smartpanel

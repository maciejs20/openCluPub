// Tests of the SmartPanel thermostat page state machine (therm_page.h, 7.0.6 behaviour) and of the CLU
// request ring that serves it (panel_req_queue.h, CLU 5.15.24): page entry, poll cycle with the group get
// and the single-get fallback, stale data, buttons (click, hold, idle tick), pending sets, set-point step,
// value conversion, ring overflow, re-run on "error" and the group reply.
// Run: bash .claude/skills/openclu-coding/test.sh test_smartpanel_therm

#include "panel_req_queue.h"
#include "therm_page.h"

#include <unity.h>

using namespace smartpanel;

namespace
{

// 7.0.6 timing (cfg::kSmartPanelTherm* use the same values).
const ThermTiming kT{};

// Named slots Object_1 and Object_2.
constexpr std::uint8_t kTwoNamed = 0x03u;

// Group reply values in kThermGroupFeatures order: Mode, State, CurrentTemp, TargetTemp, PointValue,
// ControlOut code, ControlDirection.
void group_values(std::int16_t (&v)[kThermGroupCount], std::int16_t mode, std::int16_t state, std::int16_t curr,
                  std::int16_t target, std::int16_t point)
{
  v[0] = mode;
  v[1] = state;
  v[2] = curr;
  v[3] = target;
  v[4] = point;
  v[5] = 0;
  v[6] = 0;
}

// Page 0 shown at 1000 ms with `mask`, first cycle sent; returns the page.
ThermPage shown_page(std::uint8_t mask)
{
  ThermPage p;
  therm_page_show(p, 0u, mask, 1000u);
  ThermOutput out;
  therm_page_tick(p, 1000u, true, kT, out);
  return p;
}

// Shown page with complete data: Manual, on, 21.4 °C, PointValue 22.0, TargetTemp 19.0.
ThermPage complete_page(std::int16_t mode = 0, std::int16_t state = 10)
{
  ThermPage p = shown_page(0x01u);
  std::int16_t v[kThermGroupCount];
  group_values(v, mode, state, 214, 190, 220);
  therm_page_group_reply(p, 0u, 1u, v, 1100u, kT);
  return p;
}

} // namespace

// With wait_from_send the group wait starts when the group get is reported sent: no single gets before that, then
// 300 ms after the send; another request reported sent does not start it.
void test_group_wait_from_send()
{
  ThermTiming t{};
  t.wait_from_send = true;
  ThermPage p;
  therm_page_show(p, 0u, 0x01u, 1000u);
  ThermOutput out;
  therm_page_tick(p, 1000u, true, t, out);
  TEST_ASSERT_EQUAL_UINT8(1u, out.req_count);
  const ThermRequest group = out.req[0];
  ThermRequest other = group;
  other.feature = kThermFeatMode;
  ThermOutput out2;
  therm_page_tick(p, 2000u, true, t, out2);
  TEST_ASSERT_EQUAL_UINT8(0u, out2.req_count);
  therm_page_request_sent(p, other, 2000u);
  therm_page_tick(p, 2400u, true, t, out2);
  TEST_ASSERT_EQUAL_UINT8(0u, out2.req_count);
  therm_page_request_sent(p, group, 2500u);
  therm_page_tick(p, 2799u, true, t, out2);
  TEST_ASSERT_EQUAL_UINT8(0u, out2.req_count);
  therm_page_tick(p, 2800u, true, t, out2);
  TEST_ASSERT_EQUAL_UINT8(4u, out2.req_count);
}

// A group reply without the 7 ends the wait at the next tick (single gets) and counts as a reply.
void test_group_failed_ends_wait()
{
  ThermPage p = shown_page(0x01u);
  p.reply_seen = false;
  therm_page_group_failed(p);
  TEST_ASSERT_TRUE(p.reply_seen);
  ThermOutput out;
  therm_page_tick(p, 1010u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT8(4u, out.req_count);
  ThermPage q;
  therm_page_group_failed(q);
  TEST_ASSERT_FALSE(q.group_failed);
}

// Refused presses (therm_key_press returns 0): -/+ with an unknown set point, next while a set-point change is
// pending; -/+ with State off and a known set point is not refused; the mode key is never refused.
void test_press_refused()
{
  ThermPage p = shown_page(0x01u);
  ThermOutput out;
  therm_page_press(p, ThermButton::Plus, false, 2000u, out);
  TEST_ASSERT_TRUE(out.refused);
  ThermPage c = complete_page();
  ThermOutput out2;
  therm_page_press(c, ThermButton::Plus, false, 2000u, out2);
  TEST_ASSERT_FALSE(out2.refused);
  therm_page_release(c, ThermButton::Plus, 2050u, kT, out2);
  ThermOutput out3;
  therm_page_press(c, ThermButton::Next, false, 2100u, out3);
  TEST_ASSERT_TRUE(out3.refused);
  ThermPage off = complete_page(0, 0);
  ThermOutput out4;
  therm_page_press(off, ThermButton::Minus, false, 2000u, out4);
  TEST_ASSERT_FALSE(out4.refused);
  ThermOutput out5;
  therm_page_press(off, ThermButton::Mode, false, 3000u, out5);
  TEST_ASSERT_FALSE(out5.refused);
}

// Unity hooks: nothing to set up.
void setUp()
{
}

// Unity hooks: nothing to tear down.
void tearDown()
{
}

// ---------------------------------------------------------------------------
// Slot helpers

// Named slot count, first named and wrap-around of the next named slot.
void test_named_slot_helpers()
{
  TEST_ASSERT_EQUAL(0, therm_named_count(0u));
  TEST_ASSERT_EQUAL(3, therm_named_count(0x0Bu));
  TEST_ASSERT_EQUAL(-1, therm_first_named(0u));
  TEST_ASSERT_EQUAL(1, therm_first_named(0x0Au));
  TEST_ASSERT_EQUAL(3, therm_next_named(0x0Au, 1));
  TEST_ASSERT_EQUAL(1, therm_next_named(0x0Au, 3));
  TEST_ASSERT_EQUAL(-1, therm_next_named(0u, 0));
}

// ---------------------------------------------------------------------------
// Page entry and poll cycle

// Entering the page selects the first named object (Object_2 when Object_1 is empty) and sends the group get
// at once.
void test_entry_first_named_and_group_get_at_once()
{
  ThermPage p;
  therm_page_show(p, 1u, 0x06u, 500u);
  TEST_ASSERT_EQUAL_UINT8(1u, p.slot);
  ThermOutput out;
  therm_page_tick(p, 500u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT8(1u, out.req_count);
  TEST_ASSERT_EQUAL(PanelReqKind::Get, out.req[0].kind);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatGroup, out.req[0].feature);
  TEST_ASSERT_EQUAL_UINT8(2u, out.req[0].obj_nr);
}

// Re-entering the page (another page in between) starts again at the first named object; State and the
// heat/cool byte survive, the other values are unknown again.
void test_reentry_starts_at_first_named_state_kept()
{
  ThermPage p = complete_page();
  p.named_mask = kTwoNamed;
  ThermOutput out;
  therm_page_press(p, ThermButton::Next, false, 1200u, out);
  TEST_ASSERT_EQUAL_UINT8(1u, p.slot);
  therm_page_hide(p);
  therm_page_show(p, 0u, kTwoNamed, 2000u);
  TEST_ASSERT_EQUAL_UINT8(0u, p.slot);
  TEST_ASSERT_TRUE(p.v.state_on);
  TEST_ASSERT_EQUAL_UINT8(kThermModeUnknown, p.v.mode);
  TEST_ASSERT_EQUAL_INT16(kThermValueUnknown, p.v.curr);
}

// A shown object that lost its name is left only at the end of the next poll cycle.
void test_lost_name_left_at_cycle_end()
{
  ThermPage p = shown_page(kTwoNamed);
  therm_page_show(p, 0u, 0x02u, 1100u);
  TEST_ASSERT_EQUAL_UINT8(0u, p.slot);
  ThermOutput out;
  therm_page_tick(p, 1300u, true, kT, out); // fallback gets end the cycle
  TEST_ASSERT_EQUAL_UINT8(1u, p.slot);
}

// No group reply within 300 ms: the four single gets Mode, CurrentTemp, State, TargetTemp (Mode unknown)
// at 300 ms, not at 299 ms.
void test_group_timeout_sends_single_gets_at_300ms()
{
  ThermPage p = shown_page(0x01u);
  ThermOutput out;
  therm_page_tick(p, 1299u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT8(0u, out.req_count);
  therm_page_tick(p, 1300u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT8(4u, out.req_count);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatMode, out.req[0].feature);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatCurrentTemp, out.req[1].feature);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatState, out.req[2].feature);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatTargetTemp, out.req[3].feature);
}

// After the fallback the unknown set point is asked again at once and hidden until its reply (therm_thread
// 0x44C); in Manual the get is PointValue.
void test_unknown_setpoint_reread_and_hidden()
{
  ThermPage p = shown_page(0x01u);
  therm_page_reply(p, 0u, 1u, kThermFeatMode, 0u);
  ThermOutput out;
  therm_page_tick(p, 1300u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatPointValue, out.req[3].feature);
  ThermOutput out2;
  therm_page_tick(p, 1310u, true, kT, out2);
  TEST_ASSERT_EQUAL_UINT8(1u, out2.req_count);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatPointValue, out2.req[0].feature);
  TEST_ASSERT_EQUAL_INT16(kThermValueHidden, p.v.setpoint);
  ThermOutput out3;
  therm_page_tick(p, 1320u, true, kT, out3);
  TEST_ASSERT_EQUAL_UINT8(0u, out3.req_count);
}

// Next cycle 3000 ms after the fallback gets (not earlier).
void test_cycle_3000ms_after_fallback()
{
  ThermPage p = complete_page();
  ThermOutput out;
  therm_page_tick(p, 4100u, true, kT, out);
  therm_page_tick(p, 4400u, true, kT, out);
  ThermOutput out2;
  therm_page_tick(p, 7399u, true, kT, out2);
  TEST_ASSERT_EQUAL_UINT8(0u, out2.req_count);
  therm_page_tick(p, 7400u, true, kT, out2);
  TEST_ASSERT_EQUAL_UINT8(1u, out2.req_count);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatGroup, out2.req[0].feature);
}

// Group reply in time: no single gets, next cycle 3000 ms after the reply.
void test_group_reply_in_time_next_cycle_after_reply()
{
  ThermPage p = complete_page();
  ThermOutput out;
  therm_page_tick(p, 1300u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT8(0u, out.req_count);
  therm_page_tick(p, 4099u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT8(0u, out.req_count);
  therm_page_tick(p, 4100u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT8(1u, out.req_count);
}

// The group reply fills the values: set point = TargetTemp outside Manual, heat/cool byte kept.
void test_group_reply_fills_values()
{
  ThermPage p = shown_page(0x01u);
  std::int16_t v[kThermGroupCount];
  group_values(v, 20, 10, 214, 190, 220);
  v[5] = kThermOutCodeCool;
  therm_page_group_reply(p, 0u, 1u, v, 1100u, kT);
  TEST_ASSERT_TRUE(p.complete);
  TEST_ASSERT_EQUAL_UINT8(2u, p.v.mode);
  TEST_ASSERT_TRUE(p.v.state_on);
  TEST_ASSERT_EQUAL_INT16(214, p.v.curr);
  TEST_ASSERT_EQUAL_INT16(190, p.v.setpoint);
  TEST_ASSERT_EQUAL_UINT8(20u, p.v.ac_icon);
}

// Single replies: 3 and 12 both set the set point; complete once Mode, CurrentTemp and the set point came.
void test_single_replies_and_complete()
{
  ThermPage p = shown_page(0x01u);
  therm_page_reply(p, 0u, 1u, kThermFeatMode, 20u);
  therm_page_reply(p, 0u, 1u, kThermFeatCurrentTemp, 214u);
  TEST_ASSERT_FALSE(p.complete);
  therm_page_reply(p, 0u, 1u, kThermFeatPointValue, 220u);
  TEST_ASSERT_TRUE(p.complete);
  TEST_ASSERT_EQUAL_INT16(220, p.v.setpoint);
  therm_page_reply(p, 0u, 1u, kThermFeatTargetTemp, 190u);
  TEST_ASSERT_EQUAL_INT16(190, p.v.setpoint);
}

// A reply for another object slot or page is ignored.
void test_reply_for_other_object_ignored()
{
  ThermPage p = shown_page(kTwoNamed);
  therm_page_reply(p, 0u, 2u, kThermFeatCurrentTemp, 214u);
  therm_page_reply(p, 1u, 1u, kThermFeatCurrentTemp, 214u);
  TEST_ASSERT_EQUAL_INT16(kThermValueUnknown, p.v.curr);
}

// A cycle start with no reply in the previous cycle makes Mode, CurrentTemp and the set point unknown; State
// and the "complete" flag stay.
void test_stale_after_cycle_without_reply()
{
  ThermPage p = complete_page();
  ThermOutput out;
  therm_page_tick(p, 4100u, true, kT, out);
  therm_page_tick(p, 4400u, true, kT, out);
  therm_page_reply(p, 0u, 1u, kThermFeatPointValue, 220u); // the re-read answered in this cycle
  p.reply_seen = false;
  therm_page_tick(p, 7400u, true, kT, out);
  TEST_ASSERT_EQUAL_INT16(kThermValueUnknown, p.v.curr);
  TEST_ASSERT_EQUAL_UINT8(kThermModeUnknown, p.v.mode);
  TEST_ASSERT_EQUAL_INT16(kThermValueUnknown, p.v.setpoint);
  TEST_ASSERT_TRUE(p.v.state_on);
  TEST_ASSERT_TRUE(p.complete);
}

// A reply with a feature the page does not know clears "reply seen".
void test_unknown_feature_reply_clears_seen()
{
  ThermPage p = shown_page(0x01u);
  therm_page_reply(p, 0u, 1u, kThermFeatCurrentTemp, 214u);
  TEST_ASSERT_TRUE(p.reply_seen);
  therm_page_reply(p, 0u, 1u, 99u, 1u);
  TEST_ASSERT_FALSE(p.reply_seen);
}

// Screen off: no poll cycle; switched on again it polls at once.
void test_no_poll_while_screen_off()
{
  ThermPage p;
  therm_page_show(p, 0u, 0x01u, 1000u);
  ThermOutput out;
  therm_page_tick(p, 1000u, false, kT, out);
  therm_page_tick(p, 9000u, false, kT, out);
  for (int i = 0; i < out.req_count; ++i)
  {
    TEST_ASSERT_NOT_EQUAL(kThermFeatGroup, out.req[i].feature);
  }
  ThermOutput out2;
  therm_page_tick(p, 9001u, true, kT, out2);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatGroup, out2.req[0].feature);
}

// No named object: no request.
void test_no_named_object_no_requests()
{
  ThermPage p;
  therm_page_show(p, 0u, 0u, 1000u);
  ThermOutput out;
  therm_page_tick(p, 1000u, true, kT, out);
  therm_page_tick(p, 5000u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT8(0u, out.req_count);
}

// ---------------------------------------------------------------------------
// Buttons

// Mode click (release before 400 ms) raises OnThermXModeButtonClick with X = Object slot number.
void test_mode_click_raises_event_with_slot_number()
{
  ThermPage p;
  therm_page_show(p, 0u, 0x04u, 1000u);
  ThermOutput out;
  therm_page_press(p, ThermButton::Mode, false, 2000u, out);
  therm_page_release(p, ThermButton::Mode, 2399u, kT, out);
  TEST_ASSERT_TRUE(out.mode_click);
  TEST_ASSERT_EQUAL_UINT8(3u, out.mode_click_nr);
}

// Release at 400 ms is no click.
void test_mode_release_at_400ms_no_click()
{
  ThermPage p = complete_page();
  ThermOutput out;
  therm_page_press(p, ThermButton::Mode, false, 2000u, out);
  therm_page_release(p, ThermButton::Mode, 2400u, kT, out);
  TEST_ASSERT_FALSE(out.mode_click);
}

// Mode hold fires at 900 ms (not at 899): Manual -> Auto, set 8 = 20, then the set point is asked (get 12).
void test_mode_hold_manual_to_auto_at_900ms()
{
  ThermPage p = complete_page(0);
  ThermOutput out;
  therm_page_press(p, ThermButton::Mode, false, 2000u, out);
  therm_page_tick(p, 2899u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT8(0u, out.req_count);
  therm_page_tick(p, 2900u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT8(2u, out.req_count);
  TEST_ASSERT_EQUAL(PanelReqKind::Set, out.req[0].kind);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatMode, out.req[0].feature);
  TEST_ASSERT_EQUAL_UINT32(20u, out.req[0].value);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatTargetTemp, out.req[1].feature);
  TEST_ASSERT_EQUAL_INT16(kThermValueHidden, p.v.setpoint);
  therm_page_release(p, ThermButton::Mode, 3000u, kT, out);
  TEST_ASSERT_FALSE(out.mode_click);
}

// Mode hold from Off: set 8 = 20 then set 6 = 10 (on in Auto).
void test_mode_hold_off_turns_on_in_auto()
{
  ThermPage p = complete_page(0, 0);
  ThermOutput out;
  therm_page_press(p, ThermButton::Mode, false, 2000u, out);
  therm_page_tick(p, 2900u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatMode, out.req[0].feature);
  TEST_ASSERT_EQUAL_UINT32(20u, out.req[0].value);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatState, out.req[1].feature);
  TEST_ASSERT_EQUAL_UINT32(10u, out.req[1].value);
  TEST_ASSERT_TRUE(p.v.state_on);
}

// Mode hold in Auto: set 6 = 0 (Off), set point hidden.
void test_mode_hold_auto_turns_off()
{
  ThermPage p = complete_page(20);
  ThermOutput out;
  therm_page_press(p, ThermButton::Mode, false, 2000u, out);
  therm_page_tick(p, 2900u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT8(1u, out.req_count);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatState, out.req[0].feature);
  TEST_ASSERT_EQUAL_UINT32(0u, out.req[0].value);
  TEST_ASSERT_FALSE(p.v.state_on);
  TEST_ASSERT_EQUAL_INT16(kThermValueHidden, p.v.setpoint);
}

// Mode hold with Mode unknown (13) and State on: Mode sent again (130), nothing else changes.
void test_mode_hold_unknown_mode_resends_mode()
{
  ThermPage p = complete_page(0);
  p.v.mode = kThermModeUnknown;
  ThermOutput out;
  therm_page_press(p, ThermButton::Mode, false, 2000u, out);
  therm_page_tick(p, 2900u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatMode, out.req[0].feature);
  TEST_ASSERT_EQUAL_UINT32(130u, out.req[0].value);
  TEST_ASSERT_TRUE(p.v.state_on);
}

// Mode hold while a changed set point waits (flag 3): refused, and the set point goes out at once.
void test_mode_hold_refused_while_setpoint_pending()
{
  ThermPage p = complete_page(0);
  ThermOutput out;
  therm_page_press(p, ThermButton::Plus, false, 2000u, out);
  therm_page_tick(p, 2000u, true, kT, out); // first value sent (flag 2)
  therm_page_release(p, ThermButton::Plus, 2100u, kT, out);
  therm_page_press(p, ThermButton::Plus, false, 2200u, out); // changed while sent (flag 3)
  therm_page_release(p, ThermButton::Plus, 2250u, kT, out);
  ThermOutput out2;
  therm_page_press(p, ThermButton::Mode, false, 2300u, out2);
  therm_page_tick(p, 3200u, true, kT, out2);
  TEST_ASSERT_EQUAL_UINT8(1u, out2.req_count);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatPointValue, out2.req[0].feature);
  TEST_ASSERT_EQUAL_UINT32(230u, out2.req[0].value);
  TEST_ASSERT_EQUAL_UINT8(0u, p.v.mode);
}

// Next press with two named objects switches at once and reads at once.
void test_next_press_switches_thermostat_at_once()
{
  ThermPage p = complete_page();
  p.named_mask = kTwoNamed;
  ThermOutput out;
  therm_page_press(p, ThermButton::Next, false, 2000u, out);
  TEST_ASSERT_EQUAL_UINT8(1u, p.slot);
  TEST_ASSERT_FALSE(p.complete);
  therm_page_tick(p, 2000u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT8(1u, out.req_count);
  TEST_ASSERT_EQUAL_UINT8(2u, out.req[0].obj_nr);
}

// Next press is refused while a set-point change is still to be sent.
void test_next_refused_while_setpoint_pending()
{
  ThermPage p = complete_page();
  p.named_mask = kTwoNamed;
  ThermOutput out;
  therm_page_press(p, ThermButton::Plus, false, 2000u, out); // flag 1, not sent yet
  therm_page_release(p, ThermButton::Plus, 2050u, kT, out);
  therm_page_press(p, ThermButton::Next, false, 2100u, out);
  TEST_ASSERT_EQUAL_UINT8(0u, p.slot);
}

// Next press with one named object: next page at the idle tick 500 ms after the release.
void test_next_single_object_next_page_at_idle_tick()
{
  ThermPage p = complete_page();
  ThermOutput out;
  therm_page_press(p, ThermButton::Next, false, 2000u, out);
  therm_page_release(p, ThermButton::Next, 2100u, kT, out);
  therm_page_tick(p, 2599u, true, kT, out);
  TEST_ASSERT_FALSE(out.next_page);
  therm_page_tick(p, 2600u, true, kT, out);
  TEST_ASSERT_TRUE(out.next_page);
}

// Next hold with two objects: the press switched the thermostat and the hold also asks the next page.
void test_next_hold_requests_next_page()
{
  ThermPage p = shown_page(kTwoNamed);
  ThermOutput out;
  therm_page_press(p, ThermButton::Next, false, 2000u, out);
  therm_page_tick(p, 2900u, true, kT, out);
  therm_page_release(p, ThermButton::Next, 3000u, kT, out);
  therm_page_tick(p, 3500u, true, kT, out);
  TEST_ASSERT_TRUE(out.next_page);
  TEST_ASSERT_EQUAL_UINT8(1u, p.slot);
}

// Plus in Auto: base = shown TargetTemp 19.0 -> 19.5; the thread sends set 3 = 195 then set 8 = 0.
void test_plus_in_auto_steps_target_and_sets_manual()
{
  ThermPage p = complete_page(20);
  ThermOutput out;
  therm_page_press(p, ThermButton::Plus, false, 2000u, out);
  TEST_ASSERT_EQUAL_INT16(195, p.v.setpoint);
  TEST_ASSERT_EQUAL_UINT8(0u, p.v.mode);
  therm_page_tick(p, 2000u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT8(2u, out.req_count);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatPointValue, out.req[0].feature);
  TEST_ASSERT_EQUAL_UINT32(195u, out.req[0].value);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatMode, out.req[1].feature);
  TEST_ASSERT_EQUAL_UINT32(0u, out.req[1].value);
}

// -/+ do nothing when State is off or the set point is unknown/hidden.
void test_step_ignored_off_or_setpoint_unknown()
{
  ThermPage p = complete_page(0, 0);
  ThermOutput out;
  therm_page_press(p, ThermButton::Plus, false, 2000u, out);
  TEST_ASSERT_EQUAL_INT16(220, p.v.setpoint);
  ThermPage q = complete_page(0);
  q.v.setpoint = kThermValueHidden;
  therm_page_press(q, ThermButton::Plus, false, 2000u, out);
  TEST_ASSERT_EQUAL_INT16(kThermValueHidden, q.v.setpoint);
  TEST_ASSERT_EQUAL(ThermPending::Idle, q.pend_point);
}

// Holding -/+ changes the set point once (no repeat).
void test_step_hold_no_repeat()
{
  ThermPage p = complete_page(0);
  ThermOutput out;
  therm_page_press(p, ThermButton::Plus, false, 2000u, out);
  therm_page_tick(p, 2900u, true, kT, out);
  therm_page_tick(p, 5000u, true, kT, out);
  TEST_ASSERT_EQUAL_INT16(225, p.v.setpoint);
}

// Set-point step: 0.5 grid (C division), current temperature when the set point is 0, clamp 0.0 .. 60.0.
void test_step_setpoint_grid_and_clamp()
{
  TEST_ASSERT_EQUAL_INT16(225, therm_step_setpoint(223, 0, true));
  TEST_ASSERT_EQUAL_INT16(215, therm_step_setpoint(223, 0, false));
  TEST_ASSERT_EQUAL_INT16(215, therm_step_setpoint(0, 214, true));
  TEST_ASSERT_EQUAL_INT16(600, therm_step_setpoint(598, 0, true));
  TEST_ASSERT_EQUAL_INT16(600, therm_step_setpoint(600, 0, true));
  TEST_ASSERT_EQUAL_INT16(595, therm_step_setpoint(600, 0, false));
  TEST_ASSERT_EQUAL_INT16(0, therm_step_setpoint(4, 0, false));
}

// Two presses: the first value goes out at once, the second (flag 3) at the idle tick 500 ms after the release.
void test_second_press_coalesced_sent_at_idle_tick()
{
  ThermPage p = complete_page(0);
  ThermOutput out;
  therm_page_press(p, ThermButton::Plus, false, 2000u, out);
  therm_page_tick(p, 2000u, true, kT, out);
  TEST_ASSERT_EQUAL_UINT32(225u, out.req[0].value);
  therm_page_release(p, ThermButton::Plus, 2100u, kT, out);
  ThermOutput out2;
  therm_page_press(p, ThermButton::Plus, false, 2200u, out2);
  therm_page_tick(p, 2200u, true, kT, out2);
  TEST_ASSERT_EQUAL_UINT8(0u, out2.req_count);
  TEST_ASSERT_EQUAL(ThermPending::ChangedWhileSent, p.pend_point);
  therm_page_release(p, ThermButton::Plus, 2300u, kT, out2);
  therm_page_tick(p, 2799u, true, kT, out2);
  TEST_ASSERT_EQUAL_UINT8(0u, out2.req_count);
  ThermOutput out3;
  therm_page_tick(p, 2800u, false, kT, out3);
  TEST_ASSERT_EQUAL_UINT8(1u, out3.req_count);
  TEST_ASSERT_EQUAL_UINT32(230u, out3.req[0].value);
  TEST_ASSERT_EQUAL(ThermPending::Idle, p.pend_point);
}

// A set-point reply is ignored while the flag is 1, 3 or 4 and taken while it is 0 or 2.
void test_reply_ignored_while_change_not_sent()
{
  ThermPage p = complete_page(0);
  ThermOutput out;
  therm_page_press(p, ThermButton::Plus, false, 2000u, out); // flag 1
  therm_page_reply(p, 0u, 1u, kThermFeatPointValue, 220u);
  TEST_ASSERT_EQUAL_INT16(225, p.v.setpoint);
  therm_page_tick(p, 2000u, true, kT, out); // sent, flag 2
  therm_page_reply(p, 0u, 1u, kThermFeatPointValue, 240u);
  TEST_ASSERT_EQUAL_INT16(240, p.v.setpoint);
}

// Big icon: press and hold do nothing, every click raises OnThermXModeButtonClick.
void test_big_icon_every_click_raises_mode_click()
{
  ThermPage p = complete_page(0);
  ThermOutput out;
  therm_page_press(p, ThermButton::Plus, true, 2000u, out);
  TEST_ASSERT_EQUAL_INT16(220, p.v.setpoint);
  therm_page_release(p, ThermButton::Plus, 2100u, kT, out);
  TEST_ASSERT_TRUE(out.mode_click);
  TEST_ASSERT_EQUAL_UINT8(1u, out.mode_click_nr);
  ThermPage q = complete_page(20);
  ThermOutput out2;
  therm_page_press(q, ThermButton::Mode, true, 3000u, out2);
  therm_page_tick(q, 3900u, false, kT, out2);
  TEST_ASSERT_TRUE(q.v.state_on);
}

// ---------------------------------------------------------------------------
// CLU side: value conversion and the request ring

// (uint32)(atof x 10): truncation, negative -> 0, "nil" -> 0, NaN -> 0.
void test_result_tenths_truncates_like_clu()
{
  TEST_ASSERT_EQUAL_UINT32(234u, panel_result_tenths("23.47"));
  TEST_ASSERT_EQUAL_UINT32(0u, panel_result_tenths("-2.5"));
  TEST_ASSERT_EQUAL_UINT32(0u, panel_result_tenths("nil"));
  TEST_ASSERT_EQUAL_UINT32(0u, panel_result_tenths("nan"));
  TEST_ASSERT_EQUAL_UINT32(20u, panel_result_tenths("2"));
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, panel_result_tenths("1e12"));
}

// "error" anywhere in the result is a failed call.
void test_result_error_detection()
{
  TEST_ASSERT_TRUE(panel_result_is_error("error"));
  TEST_ASSERT_TRUE(panel_result_is_error("xx error: timeout"));
  TEST_ASSERT_FALSE(panel_result_is_error("21.5"));
  TEST_ASSERT_FALSE(panel_result_is_error(nullptr));
}

// A get runs in queue order; its value goes back as a single reply and the slot is freed.
void test_queue_get_reply_and_free()
{
  PanelReqQueue q;
  ThermRequest r;
  r.obj_nr = 2u;
  r.feature = kThermFeatCurrentTemp;
  TEST_ASSERT_EQUAL(0, panel_queue_add(q, 1u, r));
  const int idx = panel_queue_next(q);
  TEST_ASSERT_EQUAL(0, idx);
  TEST_ASSERT_EQUAL(-1, panel_queue_next(q));
  PanelReply reply;
  TEST_ASSERT_EQUAL(PanelCallEnd::Freed, panel_queue_complete(q, idx, true, "21.47", reply));
  TEST_ASSERT_TRUE(reply.send);
  TEST_ASSERT_FALSE(reply.group);
  TEST_ASSERT_EQUAL_UINT8(1u, reply.page_idx);
  TEST_ASSERT_EQUAL_UINT8(2u, reply.obj_nr);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatCurrentTemp, reply.feature);
  TEST_ASSERT_EQUAL_UINT32(214u, reply.value);
  TEST_ASSERT_EQUAL(PanelSlotState::Free, q.slot[idx].state);
}

// A set gives no reply.
void test_queue_set_no_reply()
{
  PanelReqQueue q;
  ThermRequest r;
  r.kind = PanelReqKind::Set;
  r.obj_nr = 1u;
  r.feature = kThermFeatPointValue;
  r.value = 225u;
  panel_queue_add(q, 0u, r);
  PanelReply reply;
  panel_queue_complete(q, panel_queue_next(q), true, "nil", reply);
  TEST_ASSERT_FALSE(reply.send);
}

// "error" result: one re-run (5.15.24), then the slot is dropped without a reply.
void test_queue_error_recall_once_then_drop()
{
  PanelReqQueue q;
  ThermRequest r;
  r.feature = kThermFeatMode;
  r.obj_nr = 1u;
  panel_queue_add(q, 0u, r);
  const int idx = panel_queue_next(q);
  PanelReply reply;
  TEST_ASSERT_EQUAL(PanelCallEnd::Recall, panel_queue_complete(q, idx, true, "error", reply));
  TEST_ASSERT_EQUAL(PanelSlotState::Running, q.slot[idx].state);
  TEST_ASSERT_EQUAL(PanelCallEnd::Freed, panel_queue_complete(q, idx, true, "error", reply));
  TEST_ASSERT_FALSE(reply.send);
  TEST_ASSERT_EQUAL(PanelSlotState::Free, q.slot[idx].state);
}

// A call that did not finish with a result frees the slot without a re-run or reply.
void test_queue_lua_failure_frees_without_reply()
{
  PanelReqQueue q;
  ThermRequest r;
  r.feature = kThermFeatMode;
  panel_queue_add(q, 0u, r);
  const int idx = panel_queue_next(q);
  PanelReply reply;
  TEST_ASSERT_EQUAL(PanelCallEnd::Freed, panel_queue_complete(q, idx, false, "", reply));
  TEST_ASSERT_FALSE(reply.send);
}

// Most ring slots in use at once while page 0 (two named objects) polls a remote thermostat for 30 s.  Every
// call ends `call_ms` after it started with `result` ("21.5" = a reply came, "error" = the remote session
// expired); an "error" end re-runs the call once, as the CLU does.  Replies are not passed to the page, so
// every cycle also sends the single-get fallback (worst case: 7 + 4 calls per 3 s cycle).  `set_dropped` is
// set when a set queued at 7150 ms (inside a poll cycle) finds no free slot.
struct RingSim
{
  int max_busy = 0;
  bool set_dropped = false;
};

// Runs the simulation in 10 ms steps (grenton task loop order: page tick, queue, run, finish).
RingSim simulate_ring(std::uint32_t call_ms, const char *result)
{
  RingSim sim;
  ThermPage p = shown_page(kTwoNamed);
  PanelReqQueue q{};
  std::uint32_t started[kPanelReqQueueLen] = {};
  for (std::uint32_t now = 1000u; now <= 31000u; now += 10u)
  {
    ThermOutput out;
    therm_page_tick(p, now, true, kT, out);
    if (now == 7150u)
    {
      out.req[out.req_count++] = ThermRequest{PanelReqKind::Set, 1u, 3u, 225u};
    }
    for (int i = 0; i < out.req_count; ++i)
    {
      const int dropped = panel_queue_add(q, 0u, out.req[i]);
      sim.set_dropped = sim.set_dropped || (dropped != 0 && out.req[i].kind == PanelReqKind::Set);
    }
    for (int idx = panel_queue_next(q); idx >= 0; idx = panel_queue_next(q))
    {
      started[idx] = now;
    }
    int busy = 0;
    for (int i = 0; i < kPanelReqQueueLen; ++i)
    {
      if (q.slot[i].state == PanelSlotState::Running && now - started[i] >= call_ms)
      {
        PanelReply reply;
        if (panel_queue_complete(q, i, true, result, reply) == PanelCallEnd::Recall)
        {
          started[i] = now;
        }
      }
      busy += q.slot[i].state != PanelSlotState::Free ? 1 : 0;
    }
    sim.max_busy = busy > sim.max_busy ? busy : sim.max_busy;
  }
  return sim;
}

// Remote thermostat with the CLU session life: replies after ~100 ms, or none and the 410 ms read session
// expires (twice with the re-run).  Busy at most: 7 with replies (the group of one cycle), 13 without (the
// cycle's calls, their re-runs overlapping the fallback, and the set); the set in a cycle gets a slot.
void test_queue_remote_timing_leaves_room_for_set()
{
  const RingSim replies = simulate_ring(100u, "21.5");
  TEST_ASSERT_FALSE(replies.set_dropped);
  TEST_ASSERT_EQUAL_INT(7, replies.max_busy);
  const RingSim silent = simulate_ring(410u, "error");
  TEST_ASSERT_FALSE(silent.set_dropped);
  TEST_ASSERT_EQUAL_INT(13, silent.max_busy);
}

// The former 5000 ms openClu's limit with a silent remote CLU fills the 15 slots and drops the set (0.2.0 log).
void test_queue_5000_ms_calls_fill_ring()
{
  const RingSim sim = simulate_ring(5000u, "error");
  TEST_ASSERT_EQUAL_INT(kPanelReqQueueLen, sim.max_busy);
  TEST_ASSERT_TRUE(sim.set_dropped);
}

// The ring holds 15 requests; the 16th is dropped while the next slot is still busy.
void test_queue_overflow_at_16th()
{
  PanelReqQueue q;
  ThermRequest r;
  r.feature = kThermFeatMode;
  for (int i = 0; i < kPanelReqQueueLen; ++i)
  {
    TEST_ASSERT_EQUAL(0, panel_queue_add(q, 0u, r));
  }
  TEST_ASSERT_EQUAL(1, panel_queue_add(q, 0u, r));
  PanelReply reply;
  panel_queue_complete(q, panel_queue_next(q), true, "1", reply);
  TEST_ASSERT_EQUAL(0, panel_queue_add(q, 0u, r));
}

// A group get becomes 7 gets 8, 6, 14, 12, 3, 13, 7 and one group reply once all arrived.
void test_queue_group_expands_and_replies_once()
{
  PanelReqQueue q;
  ThermRequest r;
  r.obj_nr = 1u;
  r.feature = kThermFeatGroup;
  TEST_ASSERT_EQUAL(0, panel_queue_add(q, 0u, r));
  const std::uint16_t order[kThermGroupCount] = {8, 6, 14, 12, 3, 13, 7};
  const char *results[kThermGroupCount] = {"2", "1", "21.47", "19", "22", "1", "0"};
  PanelReply reply;
  for (int i = 0; i < kThermGroupCount; ++i)
  {
    const int idx = panel_queue_next(q);
    TEST_ASSERT_EQUAL_UINT16(order[i], q.slot[idx].req.feature);
    panel_queue_complete(q, idx, true, results[i], reply);
    TEST_ASSERT_EQUAL(i == kThermGroupCount - 1, reply.send);
  }
  TEST_ASSERT_TRUE(reply.group);
  TEST_ASSERT_EQUAL_UINT16(kThermFeatGroup, reply.feature);
  TEST_ASSERT_EQUAL_INT16(20, reply.values[0]);
  TEST_ASSERT_EQUAL_INT16(214, reply.values[2]);
  TEST_ASSERT_EQUAL_INT16(kThermOutCodeHeat, reply.values[5]);
}

// Group reply: ControlDirection 1.0 and ControlOutValue 1.0 give the cooling code 20.
void test_queue_group_cooling_code()
{
  PanelReqQueue q;
  ThermRequest r;
  r.obj_nr = 1u;
  r.feature = kThermFeatGroup;
  panel_queue_add(q, 0u, r);
  const char *results[kThermGroupCount] = {"2", "1", "21", "19", "22", "1", "1"};
  PanelReply reply;
  for (int i = 0; i < kThermGroupCount; ++i)
  {
    panel_queue_complete(q, panel_queue_next(q), true, results[i], reply);
  }
  TEST_ASSERT_EQUAL_INT16(kThermOutCodeCool, reply.values[5]);
}

// A failed group member: no group reply (the module falls back to single gets).
void test_queue_group_member_failure_no_reply()
{
  PanelReqQueue q;
  ThermRequest r;
  r.obj_nr = 1u;
  r.feature = kThermFeatGroup;
  panel_queue_add(q, 0u, r);
  PanelReply reply;
  bool any = false;
  for (int i = 0; i < kThermGroupCount; ++i)
  {
    panel_queue_complete(q, panel_queue_next(q), i != 3, "5", reply);
    any = any || reply.send;
  }
  TEST_ASSERT_FALSE(any);
}

// The running slot is found by its session; reset frees everything.
void test_queue_find_session_and_reset()
{
  PanelReqQueue q;
  ThermRequest r;
  panel_queue_add(q, 0u, r);
  const int idx = panel_queue_next(q);
  q.slot[idx].session = 77u;
  TEST_ASSERT_EQUAL(idx, panel_queue_find_session(q, 77u));
  TEST_ASSERT_EQUAL(-1, panel_queue_find_session(q, 0u));
  panel_queue_reset(q);
  TEST_ASSERT_EQUAL(-1, panel_queue_find_session(q, 77u));
  TEST_ASSERT_EQUAL_UINT8(0u, q.add_p);
}

// The id refusal is reported once per object; another object, and the same one after the mask was cleared
// (script reload), report again.
void test_id_refused_once_per_object()
{
  std::uint16_t mask = 0;
  TEST_ASSERT_TRUE(panel_note_id_refused(mask, 0u, 1u));
  TEST_ASSERT_FALSE(panel_note_id_refused(mask, 0u, 1u));
  TEST_ASSERT_TRUE(panel_note_id_refused(mask, 3u, 4u));
  TEST_ASSERT_FALSE(panel_note_id_refused(mask, 4u, 1u));
  TEST_ASSERT_FALSE(panel_note_id_refused(mask, 0u, 0u));
  mask = 0;
  TEST_ASSERT_TRUE(panel_note_id_refused(mask, 0u, 1u));
}

// Entry point.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_named_slot_helpers);
  RUN_TEST(test_entry_first_named_and_group_get_at_once);
  RUN_TEST(test_reentry_starts_at_first_named_state_kept);
  RUN_TEST(test_lost_name_left_at_cycle_end);
  RUN_TEST(test_group_timeout_sends_single_gets_at_300ms);
  RUN_TEST(test_unknown_setpoint_reread_and_hidden);
  RUN_TEST(test_cycle_3000ms_after_fallback);
  RUN_TEST(test_group_reply_in_time_next_cycle_after_reply);
  RUN_TEST(test_group_reply_fills_values);
  RUN_TEST(test_single_replies_and_complete);
  RUN_TEST(test_reply_for_other_object_ignored);
  RUN_TEST(test_stale_after_cycle_without_reply);
  RUN_TEST(test_unknown_feature_reply_clears_seen);
  RUN_TEST(test_no_poll_while_screen_off);
  RUN_TEST(test_no_named_object_no_requests);
  RUN_TEST(test_mode_click_raises_event_with_slot_number);
  RUN_TEST(test_mode_release_at_400ms_no_click);
  RUN_TEST(test_mode_hold_manual_to_auto_at_900ms);
  RUN_TEST(test_mode_hold_off_turns_on_in_auto);
  RUN_TEST(test_mode_hold_auto_turns_off);
  RUN_TEST(test_mode_hold_unknown_mode_resends_mode);
  RUN_TEST(test_mode_hold_refused_while_setpoint_pending);
  RUN_TEST(test_next_press_switches_thermostat_at_once);
  RUN_TEST(test_next_refused_while_setpoint_pending);
  RUN_TEST(test_next_single_object_next_page_at_idle_tick);
  RUN_TEST(test_next_hold_requests_next_page);
  RUN_TEST(test_plus_in_auto_steps_target_and_sets_manual);
  RUN_TEST(test_step_ignored_off_or_setpoint_unknown);
  RUN_TEST(test_step_hold_no_repeat);
  RUN_TEST(test_step_setpoint_grid_and_clamp);
  RUN_TEST(test_second_press_coalesced_sent_at_idle_tick);
  RUN_TEST(test_reply_ignored_while_change_not_sent);
  RUN_TEST(test_big_icon_every_click_raises_mode_click);
  RUN_TEST(test_result_tenths_truncates_like_clu);
  RUN_TEST(test_result_error_detection);
  RUN_TEST(test_queue_get_reply_and_free);
  RUN_TEST(test_queue_set_no_reply);
  RUN_TEST(test_queue_error_recall_once_then_drop);
  RUN_TEST(test_queue_lua_failure_frees_without_reply);
  RUN_TEST(test_queue_overflow_at_16th);
  RUN_TEST(test_queue_remote_timing_leaves_room_for_set);
  RUN_TEST(test_queue_5000_ms_calls_fill_ring);
  RUN_TEST(test_queue_group_expands_and_replies_once);
  RUN_TEST(test_queue_group_cooling_code);
  RUN_TEST(test_queue_group_member_failure_no_reply);
  RUN_TEST(test_queue_find_session_and_reset);
  RUN_TEST(test_id_refused_once_per_object);
  RUN_TEST(test_group_wait_from_send);
  RUN_TEST(test_group_failed_ends_wait);
  RUN_TEST(test_press_refused);
  return UNITY_END();
}

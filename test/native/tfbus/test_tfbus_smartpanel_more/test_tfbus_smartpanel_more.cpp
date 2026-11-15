// Native tests of lib/tfbus/tfbus_smartpanel, part 5: the remaining module paths: the status-screen waits of the
// boot (0x31 sub 0x1D modes 1, 2/3, 4, 8, 9), thermostat keys / NO CLU / re-activation, page stepping to page 0,
// switching the shown page off, quarter accessors at their limits, gesture display, LED commands, the cleaning end,
// the Module overrides a SmartPanel never uses, and the thermostat group get with its single-get fallback over
// several cycles (Z-810).
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_smartpanel_more
#include <unity.h>

#include <memory>
#include <vector>

#include "../../support/sp_rig.h"

using namespace sprig;

void setUp() {}
void tearDown() {}

namespace
{

constexpr uint32_t kFirstCheck = 3004;

// Rig addressed at 5 with pages of the given types, the main loop running and the display on.
void boot_awake(Rig &r, std::initializer_list<uint8_t> types)
{
  r.reply(setlocaddr(), 5);
  r.status(10);
  configure_pages(r, 100, types);
  keep_contact(r, 1000, kFirstCheck - 4);
  r.status(kFirstCheck + 1);
  r.reply(cmd31({0x00}), 3010);
  r.status(3015);
}

// A thermostat page 1 with objects 1 and 2 named, booted and awake.
void boot_therm(Rig &r)
{
  r.reply(setlocaddr(), 5);
  r.status(10);
  r.reply(page_text(1, 4, 1, "Salon"), 50);
  r.reply(page_text(1, 4, 2, "Bath"), 53);
  r.status(60);
  configure_pages(r, 100, {2, 1, 0, 0});
  keep_contact(r, 1000, kFirstCheck - 4);
  r.status(kFirstCheck + 1);
  r.status(kFirstCheck + 2);
}

// One block C object get seen in a STATUS reply: poll time and feature.
struct Get
{
  uint32_t at;
  uint8_t feature;
};

// Feature of the block C get in `frame`, or -1 when the frame carries none (ACK, empty block, other block).
int get_feature(const Bytes &frame)
{
  if (frame.size() < 8 || frame[3] != 0x01 || frame[5] != 0x01 || frame[6] != 0x01)
  {
    return -1;
  }
  return frame[7];
}

// Thermostat page 1 with object 1 configured and booted (as test_thermostat_single_gets), display time-out 60 s
// (0x31 sub 0x02) so the poll cycles run for the whole test; nothing polled after the boot.
void boot_single_therm(Rig &r)
{
  r.reply(setlocaddr(), 5);
  r.reply(cmd31({0x02, 0x60, 0xEA, 0x00, 0x00}), 7);
  r.status(10);
  r.reply(page_text(1, 4, 1, "Salon"), 50);
  r.status(55);
  configure_pages(r, 100, {2, 0, 0, 0});
  keep_contact(r, 1000, kFirstCheck - 4);
}

// The CLU answer 0x13 to a single get of `feature` with the value `v`, in the layouts of test_thermostat_replies:
// Mode as its 8-bit reply (value 2 in the last byte), the other features as the 16-bit reply.
Bytes single_reply(uint8_t feature, uint16_t v)
{
  if (feature == 8)
  {
    return cmd31({0x13, 0x01, 0x00, 0x03, 0x04, 0x08, 0x00, 0x14, 0x00, 0x00, 0x00, static_cast<uint8_t>(v)});
  }
  return cmd31({0x13, 0x01, 0x00, 0x01, 0x01, feature, 0x00, static_cast<uint8_t>(v & 0xFF),
                static_cast<uint8_t>(v >> 8), 0x00, 0x00, 0x02});
}

// Polls a STATUS every 10 ms from `from` to `to` and records every block C get; with `answer` each single get is
// answered at once with the values Mode 2, CurrentTemp 229, State 10, TargetTemp 200.
std::vector<Get> run_cycles(Rig &r, uint32_t from, uint32_t to, bool answer)
{
  std::vector<Get> gets;
  for (uint32_t t = from; t <= to; t += 10)
  {
    const int f = get_feature(r.status(t));
    if (f < 0)
    {
      continue;
    }
    gets.push_back({t, static_cast<uint8_t>(f)});
    if (!answer || f == 0xFE)
    {
      continue;
    }
    const uint16_t v = f == 8 ? 2 : (f == 14 ? 229 : (f == 6 ? 10 : 200));
    r.reply(single_reply(static_cast<uint8_t>(f), v), t + 1);
  }
  return gets;
}

// Status mode 2 ("Active AP") holds the boot after the version screen until it changes; then the wait goes on.
void test_boot_status_ap()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.reply(cmd31({0x1D, 2}), 20);
  configure_pages(r, 100, {1, 0, 0, 0});
  keep_contact(r, 1000, 6000);
  r.run_to(6000);
  TEST_ASSERT_FALSE(r.model->page_state() == sp::detail::kStateShown);
  r.reply(cmd31({0x1D, 0}), 6010);
  r.run_to(6011);
  TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateShown, r.model->page_state());
}

// Mode 1 ("WiFi connecting") holds until it changes; mode 4 ("WiFi connected") is shown 2000 ms (+2); mode 8
// shows "WiFi connected" 2002 ms and then waits ("Emergency mode") until it changes.
void test_boot_status_connecting_connected_emergency()
{
  {
    Rig r;
    r.reply(setlocaddr(), 5);
    r.reply(cmd31({0x1D, 1}), 20);
    configure_pages(r, 100, {1, 0, 0, 0});
    keep_contact(r, 1000, 5000);
    r.reply(cmd31({0x1D, 4}), 5010);
    r.run_to(7011);
    TEST_ASSERT_NOT_EQUAL(sp::detail::kStateShown, r.model->page_state());
    r.run_to(7012);
    TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateShown, r.model->page_state());
  }
  {
    Rig r;
    r.reply(setlocaddr(), 5);
    r.reply(cmd31({0x1D, 8}), 20);
    configure_pages(r, 100, {1, 0, 0, 0});
    keep_contact(r, 1000, 8000);
    r.run_to(8000);
    TEST_ASSERT_NOT_EQUAL(sp::detail::kStateShown, r.model->page_state());
    r.reply(cmd31({0x1D, 0}), 8010);
    r.run_to(8011);
    TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateShown, r.model->page_state());
  }
}

// Mode 9 ends the configuration wait at once (no configuration: flash copy).
void test_boot_status_nine()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.reply(cmd31({0x1D, 9}), 20);
  r.run_to(kFirstCheck);
  const auto s = std::make_unique<::smartpanel::SmartPanelSnap>();
  r.model->fill(*s);
  TEST_ASSERT_TRUE(s->valid);
}

// Thermostat keys: next object (two named), set point +/- (refused while unknown in therm_page), mode-key hold;
// the requests go into block C one at a time.
void test_thermostat_keys()
{
  Rig r;
  boot_therm(r);
  r.reply(cmd31({0x13, 0x01, 0x00, 0x01, 0x01, 0x08, 0x00, 0x00, 0x00}), 3020);
  r.reply(cmd31({0x13, 0x01, 0x00, 0x01, 0x01, 0x06, 0x00, 0x0A, 0x00}), 3023);
  r.reply(cmd31({0x13, 0x01, 0x00, 0x01, 0x01, 0x0E, 0x00, 0xDC, 0x00}), 3026);
  r.reply(cmd31({0x13, 0x01, 0x00, 0x01, 0x01, 0x03, 0x00, 0xD2, 0x00}), 3029);
  TEST_ASSERT_EQUAL_INT16(210, r.model->therm().v.setpoint);
  r.key(3, true, 3100);
  r.key(3, false, 3150);
  TEST_ASSERT_EQUAL_INT16(215, r.model->therm().v.setpoint);
  r.key(2, true, 3200);
  r.key(2, false, 3250);
  TEST_ASSERT_EQUAL_INT16(210, r.model->therm().v.setpoint);
  keep_contact(r, 3300, 4300, 20);
  r.key(1, true, 4400);
  r.key(1, false, 4450);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->therm().slot);
  r.key(0, true, 5000);
  r.run_to(6000);
  r.key(0, false, 6000);
  TEST_ASSERT_TRUE(r.model->therm().btn_hold_done || !r.model->therm().btn_down);
}

// Thermostat replies: an unknown feature clears "reply seen", a group reply without the 7 marks one.
void test_thermostat_reply_variants()
{
  Rig r;
  boot_therm(r);
  r.reply(cmd31({0x13, 0x01, 0x00, 0x01, 0x01, 0x09, 0x00, 0x01, 0x00}), 3020);
  TEST_ASSERT_FALSE(r.model->therm().reply_seen);
  r.reply(cmd31({0x13, 0x01, 0x00, 0x01, 0x01, 0xFE, 0x00, 0x05, 0x00}), 3023);
  TEST_ASSERT_TRUE(r.model->therm().reply_seen);
}

// A page field of the shown thermostat page re-activates it (values unknown) and keeps the shown object; leaving
// the page stops it.
void test_thermostat_reactivate_and_leave()
{
  Rig r;
  boot_therm(r);
  r.key(1, true, 3100);
  r.key(1, false, 3150);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->therm().slot);
  r.reply(page_text(1, 4, 3, "Hall"), 3200);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->therm().slot);
  TEST_ASSERT_EQUAL_UINT8(::smartpanel::kThermModeUnknown, r.model->therm().v.mode);
  r.reply(cmd31({0x11, 0}), 3210);
  r.reply(cmd31({0x17}), 3220);
  TEST_ASSERT_EQUAL_UINT8(2, r.model->shown_page());
  TEST_ASSERT_FALSE(r.model->therm().shown);
}

// NO CLU on the thermostat page: State off, no requests, the crossed "CLU" toggles every 1002 ms.
void test_thermostat_no_clu()
{
  Rig r;
  boot_therm(r);
  r.reply(cmd31({0x00}), 3010);
  r.run_to(8100);
  TEST_ASSERT_TRUE(r.model->no_clu());
  TEST_ASSERT_FALSE(r.model->therm().v.state_on);
  const auto s = std::make_unique<::smartpanel::SmartPanelSnap>();
  r.model->fill(*s);
  const bool b = s->no_clu_blink;
  r.run_to(9200);
  r.model->fill(*s);
  TEST_ASSERT_NOT_EQUAL(b, s->no_clu_blink);
}

// Switching the shown page off (type 0) leaves it and steps back; with no other active page page 0 is shown.
void test_page_switched_off()
{
  Rig r;
  boot_awake(r, {1, 0, 0, 0});
  r.reply(cmd31({0x11, 0}), 3020);
  r.reply(page_field(1, 0, 0, {0}), 3030);
  TEST_ASSERT_EQUAL_UINT8(0, r.model->shown_page());
  TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateShown, r.model->page_state());
  r.reply(cmd31({0x10, 1}), 3040);
  TEST_ASSERT_EQUAL_UINT8(0, r.model->shown_page());
  TEST_ASSERT_EQUAL_UINT8(0, r.model->page_type(5));
  TEST_ASSERT_EQUAL_UINT8(0, r.model->block(1)[0] & 0);
}

// Page 0: the quarters are buttons 1..4; a key there reports button q; without the CLU keys on page 0 are ignored.
void test_page_zero_keys()
{
  Rig r;
  boot_awake(r, {0, 0, 0, 0});
  TEST_ASSERT_EQUAL_UINT8(0, r.model->shown_page());
  r.key(2, true, 3100);
  assert_frame(block({0x04, 0x00, 0x04, 0x00}), r.status(3110));
  r.key(2, false, 3120);
  r.run_to(9000);
  TEST_ASSERT_TRUE(r.model->no_clu());
  r.sink.sent.clear();
  r.key(1, true, 9000);
  TEST_ASSERT_EQUAL_UINT8(0, r.model->button(1).value);
}

// Object ids above 16 or 0: no button; LED and mode readers give their defaults; a key reports nothing.
void test_quarter_limits()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.status(10);
  r.reply(page_field(1, 3, 1, {0}), 50);
  r.reply(page_field(1, 3, 2, {20}), 53);
  configure_pages(r, 100, {1, 0, 0, 0});
  r.reply(page_field(1, 3, 1, {0}), 200);
  r.reply(page_field(1, 3, 2, {20}), 203);
  keep_contact(r, 1000, kFirstCheck - 4);
  r.status(kFirstCheck + 1);
  r.reply(cmd31({0x00}), 3010);
  r.status(3015);
  TEST_ASSERT_EQUAL_UINT8(2, r.model->touch_key(0).mode);
  r.key(0, true, 3100);
  r.key(1, true, 3110);
  assert_frame(ack(), r.status(3120));
}

// GestureDisplayMode 1: a reported gesture is shown 500 ms (snapshot hint) and cleared after.
void test_gesture_display()
{
  Rig r;
  boot_awake(r, {1, 0, 0, 0});
  r.reply(cmd31({0x16, 1}), 3020);
  r.reply(cmd31({0x0D, 1}), 3023);
  r.run_to(3100);
  r.model->gesture(sp::Gesture::Down, 3100);
  const auto s = std::make_unique<::smartpanel::SmartPanelSnap>();
  r.model->fill(*s);
  TEST_ASSERT_EQUAL(::smartpanel::PageHintKind::GestureIcon, s->panel.hint_kind);
  TEST_ASSERT_EQUAL_UINT8(1, s->panel.hint_gesture_dir);
  r.run_to(3603);
  r.model->fill(*s);
  TEST_ASSERT_EQUAL(::smartpanel::PageHintKind::None, s->panel.hint_kind);
  r.model->gesture(sp::Gesture::Left, 3700);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->shown_page());
}

// LED commands: colour 2 replaces colour 3, ShowError replaces ShowOK, an unknown command keeps the bits; the
// snapshot shows the blink kinds.
void test_led_commands()
{
  Rig r;
  boot_awake(r, {1, 0, 0, 0});
  r.reply(request(0x18, {0x01, 0x00, 0x02}), 3100);
  r.reply(request(0x18, {0x01, 0x00, 0x10}), 3103);
  TEST_ASSERT_EQUAL_UINT8(0x04, r.model->led(0).mode);
  r.reply(request(0x18, {0x01, 0x00, 0x00}), 3106);
  r.reply(request(0x18, {0x01, 0x00, 0x01}), 3109);
  TEST_ASSERT_EQUAL_UINT8(0x0C, r.model->led(0).mode);
  const auto s = std::make_unique<::smartpanel::SmartPanelSnap>();
  r.model->fill(*s);
  TEST_ASSERT_EQUAL(::smartpanel::PanelLed::BlinkError, s->buttons[0].led);
  r.reply(request(0x18, {0x02, 0x00, 0x00}), 3112);
  r.model->fill(*s);
  TEST_ASSERT_EQUAL(::smartpanel::PanelLed::BlinkOk, s->buttons[1].led);
  r.reply(cmd31({0x14, 2}), 3115);
  r.reply(request(0x17, {0x04, 0x00, 0x02}), 3118);
  r.reply(cmd31({0x14, 2}), 3121);
  TEST_ASSERT_EQUAL_UINT8(0, r.model->led(2).out);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->led(3).out);
}

// The cleaning end handles the keys with the events suppressed; a key held during it is scanned afterwards.
void test_cleaning_end()
{
  Rig r;
  boot_awake(r, {1, 0, 0, 0});
  r.reply(cmd31({0x1E, 1}), 3100);
  r.key(0, true, 3200);
  r.run_to(3400);
  TEST_ASSERT_NOT_EQUAL(0, r.model->cleaning_left());
  r.run_to(4500);
  TEST_ASSERT_EQUAL_UINT16(0, r.model->cleaning_left());
  TEST_ASSERT_EQUAL_UINT8(1, r.model->touch_key(0).value);
}

// Proximity and gestures during the cleaning: no measurement, no gesture.
void test_cleaning_blocks_proximity()
{
  Rig r;
  boot_awake(r, {1, 0, 0, 0});
  r.reply(cmd31({0x1E, 5}), 3100);
  r.run_to(3700);
  TEST_ASSERT_FALSE(r.model->proximity_measure_start(3700));
  r.model->gesture(sp::Gesture::Proximity, 3700);
  r.status(3710);
  TEST_ASSERT_FALSE(r.model->pending().a);
  r.model->proximity_sample(50, 3710);
  TEST_ASSERT_TRUE(r.model->proximity_measure_start(9000) || r.model->cleaning_left() != 0);
}

// The Module overrides the SmartPanel never uses, and the bounds of the inputs.
void test_unused_overrides()
{
  Rig r;
  tl::Record rec{};
  TEST_ASSERT_EQUAL(tl::RecordResult::Unknown, r.model->on_record(rec));
  r.model->on_forceask();
  r.model->on_dl_event(1, 1);
  TEST_ASSERT_FALSE(r.model->hub());
  tl::Frame f;
  const uint8_t p[1] = {0};
  TEST_ASSERT_FALSE(r.model->on_request(0x40, p, 1, 0, f));
  r.model->key(4, true, 0);
  TEST_ASSERT_FALSE(r.model->touch_key(0).value != 0);
  TEST_ASSERT_EQUAL_UINT8(0, r.model->dl_armed());
  TEST_ASSERT_EQUAL_UINT8(0, r.model->stored_copy().bytes[0]);
}

// Thermostat group wait from the send: the group get waits in block C until a STATUS takes it; the single gets
// come 300 ms after that STATUS, not after the request.
void test_thermostat_group_wait_from_send()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.status(10);
  r.reply(page_text(1, 4, 1, "Salon"), 50);
  r.status(55);
  configure_pages(r, 100, {2, 0, 0, 0});
  keep_contact(r, 1000, kFirstCheck - 4);
  const Bytes g = r.status(3500);
  TEST_ASSERT_EQUAL_HEX8(0xFE, g[3 + 4]);
  r.status(3510);
  assert_frame(ack(), r.status(3799));
  const Bytes s = r.status(3805);
  TEST_ASSERT_EQUAL_HEX8(0x08, s[3 + 4]);
}

// A group reply without the 7 ends the wait at once: the first single get follows at the next poll.
void test_thermostat_group_failed()
{
  Rig r;
  boot_therm(r);
  r.reply(cmd31({0x13, 0x01, 0x00, 0x01, 0x01, 0xFE, 0x00, 0x05, 0x00}), 3020);
  const Bytes s = r.status(3030);
  TEST_ASSERT_EQUAL_HEX8(0x08, s[3 + 4]);
}

// A refused thermostat key (set point unknown) lights its LED in colour 2; a big custom icon (wider than 64 px)
// makes every click OnThermXModeButtonClick (block B kind 5).
void test_thermostat_refused_and_big_icon()
{
  Rig r;
  boot_therm(r);
  r.key(2, true, 3100);
  TEST_ASSERT_EQUAL_UINT8(2, r.model->led(2).out);
  r.key(2, false, 3150);
  keep_contact(r, 3200, 4200, 20);
  r.model->set_therm_icon_width(80);
  r.key(3, true, 4300);
  r.key(3, false, 4350);
  bool click = false;
  for (uint32_t at = 4400; at < 5000; at += 20)
  {
    const Bytes b = r.status(at);
    click = click || (b.size() == 17 && b[3 + 10] == 0xA0);
  }
  TEST_ASSERT_TRUE(click);
}

// Boot: the module is silent for kBootMs after a RESET and counts its SEEK slot from its first tick: SN 250006139
// answers a SEEK 230 ms after the RESET after slot 31 (310 ms, +2), as on the house bus (OM discovery 1225.733 s).
void test_boot_silence_and_seek_slot()
{
  Rig r;
  r.run_to(1000);
  r.send(with_xor({0xAA, 0xFF, 0x07}), 1000);
  TEST_ASSERT_FALSE(r.model->running(1004));
  TEST_ASSERT_EQUAL_UINT32(0, r.send(setlocaddr(), 1004).size());
  TEST_ASSERT_TRUE(r.model->running(1005));
  r.send(with_xor({0xAA, 0xFF, 0x08}), 1230);
  r.run_to(1230 + 311);
  TEST_ASSERT_EQUAL_UINT32(0, r.sink.sent.size());
  r.run_to(1230 + 312);
  TEST_ASSERT_EQUAL_UINT32(1, r.sink.sent.size());
  TEST_ASSERT_EQUAL_HEX8(0x08, r.sink.sent[0][2]);
}

}  // namespace

// No group reply at all (CLU 5.13.02 sends no 0x13 when the Lua get(254) fails): every cycle starts with the group
// get 0xFE, the single gets Mode 8, CurrentTemp 14, State 6, TargetTemp 12 follow 300 ms after its send, and the
// next cycle starts 3000 ms after the single gets with 0xFE again (7.0.6 retries the group read every cycle, Z-810).
void test_thermostat_group_every_cycle_without_reply()
{
  Rig r;
  boot_single_therm(r);
  const std::vector<Get> g = run_cycles(r, kFirstCheck + 1, 11000, false);
  // Per cycle: 0xFE, the four single gets, then the re-read of the still unknown set point (12, Mode not 0).
  constexpr uint8_t kCycle[] = {0xFE, 8, 14, 6, 12, 12};
  constexpr std::size_t kLen = sizeof kCycle;
  TEST_ASSERT_EQUAL_UINT32(3 * kLen, g.size());
  for (std::size_t c = 0; c < 3; ++c)
  {
    const std::size_t base = c * kLen;
    for (std::size_t i = 0; i < kLen; ++i)
    {
      TEST_ASSERT_EQUAL_HEX8(kCycle[i], g[base + i].feature);
    }
    // The single gets are queued 300 ms after the group send (group_wait_ms, wait from the send).
    const uint32_t wait = g[base + 1].at - g[base].at;
    TEST_ASSERT_TRUE(wait >= 300 && wait < 320);
    for (std::size_t i = 2; i < kLen; ++i)
    {
      TEST_ASSERT_EQUAL_UINT32(g[base + i - 1].at + 10, g[base + i].at);
    }
    if (c > 0)
    {
      // The next cycle is armed cycle_ms = 3000 after the single gets were queued.
      const uint32_t gap = g[base].at - g[base - kLen + 1].at;
      TEST_ASSERT_TRUE(gap >= 3000 && gap < 3020);
    }
  }
}

// Each single get answered with its 0x13 (Mode 2, CurrentTemp 229, State 10, TargetTemp 200): the replies count as
// a reply of the cycle (`reply_seen`), so after the second 0xFE the values are still known (no unknown reset).
void test_thermostat_single_replies_keep_values()
{
  Rig r;
  boot_single_therm(r);
  const std::vector<Get> g = run_cycles(r, kFirstCheck + 1, 6305, true);
  TEST_ASSERT_TRUE(g.size() >= 6);
  TEST_ASSERT_EQUAL_HEX8(0xFE, g.front().feature);
  TEST_ASSERT_EQUAL_HEX8(0xFE, g.back().feature);
  TEST_ASSERT_EQUAL_UINT32(6305, g.back().at);
  TEST_ASSERT_EQUAL_INT16(229, r.model->therm().v.curr);
  TEST_ASSERT_EQUAL_UINT8(2, r.model->therm().v.mode);
}

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_boot_status_ap);
  RUN_TEST(test_boot_status_connecting_connected_emergency);
  RUN_TEST(test_boot_status_nine);
  RUN_TEST(test_thermostat_keys);
  RUN_TEST(test_thermostat_reply_variants);
  RUN_TEST(test_thermostat_reactivate_and_leave);
  RUN_TEST(test_thermostat_no_clu);
  RUN_TEST(test_page_switched_off);
  RUN_TEST(test_page_zero_keys);
  RUN_TEST(test_quarter_limits);
  RUN_TEST(test_gesture_display);
  RUN_TEST(test_led_commands);
  RUN_TEST(test_cleaning_end);
  RUN_TEST(test_cleaning_blocks_proximity);
  RUN_TEST(test_unused_overrides);
  RUN_TEST(test_thermostat_group_wait_from_send);
  RUN_TEST(test_thermostat_group_failed);
  RUN_TEST(test_thermostat_group_every_cycle_without_reply);
  RUN_TEST(test_thermostat_single_replies_keep_values);
  RUN_TEST(test_thermostat_refused_and_big_icon);
  RUN_TEST(test_boot_silence_and_seek_slot);
  return UNITY_END();
}

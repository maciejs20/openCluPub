// Native tests of lib/tfbus/tfbus_smartpanel, part 2: request 0x31 PANEL_SET_CMD, every sub-command 0x00..0x1E (SPP
// §2.2, `proto_req31_panel_cmd` 0xd7a4): settings, free draw (16-entry queue, page-type rule, execution into the
// snapshot draw list, the 2000 ms window), page number, page fields, page steps, Draw, status screen and cleaning.
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_smartpanel_cmd
#include <unity.h>

#include <memory>

#include "../../support/sp_rig.h"

using namespace sprig;

void setUp() {}
void tearDown() {}

namespace
{

constexpr uint32_t kFirstCheck = 3004;

// Snapshot on the heap (the draw lists are about 15 KB each).
std::unique_ptr<::smartpanel::SmartPanelSnap> snap_of(const Rig &r)
{
  auto s = std::make_unique<::smartpanel::SmartPanelSnap>();
  r.model->fill(*s);
  return s;
}

// Rig addressed at 5 with pages of the given types, the main loop running.
void boot(Rig &r, std::initializer_list<uint8_t> types)
{
  r.reply(setlocaddr(), 5);
  r.status(10);
  configure_pages(r, 100, types);
  keep_contact(r, 1000, kFirstCheck - 4);
  r.run_to(kFirstCheck);
}

// Settings subs store their value; 0x0B Vibra and a sub above 0x1E only ACK.
void test_settings()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  assert_frame(ack(), r.reply(cmd31({0x01, 12}), 10));
  assert_frame(ack(), r.reply(cmd31({0x02, 0x10, 0x27, 0x00, 0x00}), 13));
  assert_frame(ack(), r.reply(cmd31({0x0C, 0}), 16));
  assert_frame(ack(), r.reply(cmd31({0x0D, 3}), 19));
  assert_frame(ack(), r.reply(cmd31({0x0E, 1}), 22));
  assert_frame(ack(), r.reply(cmd31({0x11, 2}), 25));
  assert_frame(ack(), r.reply(cmd31({0x15, 0}), 28));
  assert_frame(ack(), r.reply(cmd31({0x16, 1}), 31));
  assert_frame(ack(), r.reply(cmd31({0x1C, 0xFB}), 34));
  assert_frame(ack(), r.reply(cmd31({0x0B, 1}), 37));
  assert_frame(ack(), r.reply(cmd31({0x1F, 1}), 40));
  const auto &c = r.model->config();
  TEST_ASSERT_EQUAL_UINT8(12, c.proximity_sens);
  TEST_ASSERT_EQUAL_UINT32(10000, c.proximity_timeout_ms);
  TEST_ASSERT_EQUAL_UINT8(0, c.buzzer_value);
  TEST_ASSERT_EQUAL_UINT8(3, c.gesture_mode);
  TEST_ASSERT_EQUAL_UINT8(1, c.gesture_sens);
  TEST_ASSERT_EQUAL_UINT8(2, c.page_display_mode);
  TEST_ASSERT_EQUAL_UINT8(0, c.page_control_mode);
  TEST_ASSERT_EQUAL_UINT8(1, c.gesture_display_mode);
  TEST_ASSERT_EQUAL_INT8(-5, c.calibration);
  TEST_ASSERT_EQUAL_UINT8(1, c.buttons_led_mode);
}

// 0x02 ProximityTimeout: after a wake the display goes off ProximityTimeout + 2 ms later (OnDisplayOff).
void test_proximity_timeout()
{
  Rig r;
  boot(r, {1, 0, 0, 0});
  r.status(3010);
  r.status(3020);
  r.reply(cmd31({0x02, 0xE8, 0x03, 0x00, 0x00}), 3030);
  r.reply(cmd31({0x00}), 3040);
  assert_frame(block({0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80}), r.status(3050));
  r.run_to(4041);
  TEST_ASSERT_TRUE(r.model->display_on());
  r.run_to(4042);
  TEST_ASSERT_FALSE(r.model->display_on());
  assert_frame(block({0x00, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80}), r.status(4050));
}

// 0x14 ButtonsLEDMode 0: "off" keys are dark instead of dim after the refresh.
void test_buttons_led_mode()
{
  Rig r;
  boot(r, {1, 0, 0, 0});
  TEST_ASSERT_EQUAL_UINT8(1, r.model->led(0).out);
  assert_frame(ack(), r.reply(cmd31({0x14, 0}), 3100));
  TEST_ASSERT_EQUAL_UINT8(0, r.model->led(0).out);
}

// 0x1C Calibration: the temperature report is the average + Calibration; a negative result is 0.
void test_calibration()
{
  Rig r;
  r.model->set_operator_temperature(100);
  r.reply(setlocaddr(), 5);
  r.status(10);
  r.reply(cmd31({0x1C, 0xFB}), 20);
  assert_frame(block({0, 0, 0, 0, 0x5F, 0x00}), r.status(1230));
  r.model->set_operator_temperature(2);
  r.run_to(4000);
  assert_frame(block({0, 0, 0, 0, 0x00, 0x00}), r.status(4000));
}

// 0x0F SetBeep: frequency, duration and volume stored, counted (no sound, A-116).
void test_set_beep()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  assert_frame(ack(), r.reply(cmd31({0x0F, 0xE8, 0x03, 0xC8, 0x00, 0x05, 0x00}), 10));
  TEST_ASSERT_EQUAL_UINT16(1000, r.model->beep().freq);
  TEST_ASSERT_EQUAL_UINT16(200, r.model->beep().duration);
  TEST_ASSERT_EQUAL_UINT16(5, r.model->beep().volume);
  TEST_ASSERT_EQUAL_UINT32(1, r.model->beep().count);
}

// Free draw on a FreeDraw page: every op ACKed, executed in order into the frame buffer, DisplayContent shows the
// list (the snapshot gets it with a new generation), the window stops.
void test_free_draw_ops()
{
  Rig r;
  boot(r, {3, 0, 0, 0});
  TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateFreeDraw, r.model->page_state());
  assert_frame(block({0x01, 0, 0x00, 0, 0, 0, 0, 0, 0, 0, 0x40}), r.status(3010));
  const uint32_t gen0 = snap_of(r)->panel.freedraw_gen;
  assert_frame(ack(), r.reply(cmd31({0x04}), 3100));
  assert_frame(ack(), r.reply(cmd31({0x05, 10, 20, 'H', 'i'}), 3103));
  assert_frame(ack(), r.reply(cmd31({0x06, 0, 0, 127, 63, 1}), 3106));
  assert_frame(ack(), r.reply(cmd31({0x07, 5, 6, 1}), 3109));
  assert_frame(ack(), r.reply(cmd31({0x08, 1, 2, 's', 'u', 'n'}), 3112));
  assert_frame(ack(), r.reply(cmd31({0x0A, 40, 30, 3, 'B', 'i', 'g'}), 3115));
  assert_frame(ack(), r.reply(cmd31({0x1B, 1, 2, 10, 5, 2}), 3118));
  TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateDrawing, r.model->page_state());
  assert_frame(ack(), r.reply(cmd31({0x09}), 3121));
  r.run_to(3121);
  TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateContent, r.model->page_state());
  const auto s = snap_of(r);
  using ::smartpanel::DrawCmdKind;
  TEST_ASSERT_EQUAL_UINT8(1, s->panel.display_mode);
  TEST_ASSERT_NOT_EQUAL(gen0, s->panel.freedraw_gen);
  TEST_ASSERT_FALSE(s->panel.freedraw_window_open);
  const auto &l = s->panel.draw_list;
  TEST_ASSERT_EQUAL_INT(6, l.count);
  TEST_ASSERT_EQUAL(DrawCmdKind::PrintText, l.cmds[0].kind);
  TEST_ASSERT_EQUAL_UINT8(10, l.cmds[0].x);
  TEST_ASSERT_EQUAL_UINT8(20, l.cmds[0].y);
  TEST_ASSERT_EQUAL_UINT8(2, l.cmds[0].p2);
  TEST_ASSERT_EQUAL_UINT8(0, l.cmds[0].p3);
  TEST_ASSERT_EQUAL_STRING("Hi", l.cmds[0].text);
  TEST_ASSERT_EQUAL(DrawCmdKind::DrawLine, l.cmds[1].kind);
  TEST_ASSERT_EQUAL_UINT8(127, l.cmds[1].xe);
  TEST_ASSERT_EQUAL_UINT8(63, l.cmds[1].ye);
  TEST_ASSERT_EQUAL_UINT8(1, l.cmds[1].p2);
  TEST_ASSERT_EQUAL(DrawCmdKind::DrawPoint, l.cmds[2].kind);
  TEST_ASSERT_EQUAL_UINT8(1, l.cmds[2].p2);
  TEST_ASSERT_EQUAL(DrawCmdKind::DrawIcon, l.cmds[3].kind);
  TEST_ASSERT_EQUAL_STRING("sun", l.cmds[3].text);
  TEST_ASSERT_EQUAL(DrawCmdKind::PrintText, l.cmds[4].kind);
  TEST_ASSERT_EQUAL_UINT8(3, l.cmds[4].p2);
  TEST_ASSERT_EQUAL_UINT8(1, l.cmds[4].p3);
  TEST_ASSERT_EQUAL_STRING("Big", l.cmds[4].text);
  TEST_ASSERT_EQUAL(DrawCmdKind::DrawBox, l.cmds[5].kind);
  TEST_ASSERT_EQUAL_UINT8(10, l.cmds[5].xe);
  TEST_ASSERT_EQUAL_UINT8(5, l.cmds[5].ye);
  TEST_ASSERT_EQUAL_UINT8(2, l.cmds[5].p2);
}

// Op 7 (0x03) with flag 0: the page is shown again (OnDraw again, frame buffer cleared, new window); flag 1 keeps
// the drawing state.
void test_free_draw_mode()
{
  Rig r;
  boot(r, {3, 0, 0, 0});
  r.status(3010);
  r.reply(cmd31({0x03, 1}), 3100);
  r.run_to(3100);
  TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateDrawing, r.model->page_state());
  r.reply(cmd31({0x09}), 3103);
  r.reply(cmd31({0x03, 0}), 3106);
  r.run_to(3106);
  TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateFreeDraw, r.model->page_state());
  assert_frame(block({0x01, 0, 0x00, 0, 0, 0, 0, 0, 0, 0, 0x40}), r.status(3110));
}

// The 2000 ms window ends (+2) with the CLU present: the module queues DisplayContent itself (the window is checked
// in the main loop with the display on, so the display is woken first).
void test_free_draw_window_with_clu()
{
  Rig r;
  boot(r, {3, 0, 0, 0});
  r.reply(cmd31({0x00}), 3050);
  r.reply(cmd31({0x05, 1, 1, 'A'}), 3100);
  keep_contact(r, 3200, 5100, 500);
  r.run_to(5101);
  TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateDrawing, r.model->page_state());
  r.run_to(5102);
  TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateContent, r.model->page_state());
  TEST_ASSERT_EQUAL_INT(1, snap_of(r)->panel.draw_list.count);
}

// The window ends without the CLU: page state 5, the time-out screen in the snapshot.
void test_free_draw_window_no_clu()
{
  Rig r;
  boot(r, {1, 3, 0, 0});
  r.reply(cmd31({0x11, 0}), 3010);
  r.reply(cmd31({0x10, 2}), 4000);
  r.run_to(4000);
  TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateFreeDraw, r.model->page_state());
  r.reply(cmd31({0x00}), 7000);
  r.run_to(11000);
  TEST_ASSERT_TRUE(r.model->no_clu());
  TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateTimeout, r.model->page_state());
  TEST_ASSERT_TRUE(snap_of(r)->freedraw_no_clu_screen);
}

// A free-draw sub on a buttons or thermostat page is refused ("ACK 0").
void test_free_draw_refused_on_buttons_page()
{
  Rig r;
  boot(r, {1, 2, 0, 0});
  assert_frame(nack(), r.reply(cmd31({0x05, 1, 1, 'A'}), 3100));
  assert_frame(nack(), r.reply(cmd31({0x09}), 3103));
  assert_frame(nack(), r.reply(cmd31({0x03, 1}), 3106));
}

// Status screen mode 9 accepts free draw on any page.
void test_free_draw_status_nine()
{
  Rig r;
  boot(r, {1, 0, 0, 0});
  r.reply(cmd31({0x1D, 9}), 3100);
  assert_frame(ack(), r.reply(cmd31({0x05, 1, 1, 'A'}), 3103));
}

// Before the main loop (no page, type 0) ops are queued and not run: 16 accepted, the 17th refused.
void test_free_draw_queue_full()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  for (int i = 0; i < 16; ++i)
  {
    assert_frame(ack(), r.reply(cmd31({0x07, 1, 1, 1}), static_cast<uint32_t>(10 + i * 3)));
  }
  TEST_ASSERT_EQUAL_UINT8(16, r.model->fdraw_waiting());
  assert_frame(nack(), r.reply(cmd31({0x07, 1, 1, 1}), 100));
}

// 0x10 before the configuration is complete is remembered and decides the first page; after it the page changes
// with the hint (PageDisplayMode 1, 500 ms) and reports the previous page.
void test_page_nr()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.status(10);
  r.reply(cmd31({0x10, 2}), 50);
  configure_pages(r, 100, {1, 1, 0, 0});
  keep_contact(r, 1000, kFirstCheck - 4);
  assert_frame(block({0x02, 0, 0x00, 0, 0, 0, 0, 0, 0, 0, 0x20}), r.status(kFirstCheck + 1));
  r.reply(cmd31({0x10, 1}), 3100);
  r.run_to(3100);
  TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateHint, r.model->page_state());
  assert_frame(ack(), r.status(3601));
  assert_frame(block({0x01, 0, 0x02, 0, 0, 0, 0, 0, 0, 0, 0x20}), r.status(3603));
  r.reply(cmd31({0x10, 3}), 3700);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->shown_page());
  r.reply(cmd31({0x10, 5}), 3710);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->shown_page());
}

// Z-823: the runtime SetPageNr of the house capture (0x31 sub 0x10, 26 bytes) is ACKed in every state: a new page
// is shown (hint first, PageDisplayMode 1), the same page, an inactive page and page 0 change nothing.
void test_page_nr_runtime_acked()
{
  const Bytes want{0xAA, 0x05, 0x31, 0x10, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x8C};
  const Bytes got = cmd31({0x10, 0x02});
  TEST_ASSERT_EQUAL_UINT32(want.size(), got.size());
  TEST_ASSERT_EQUAL_HEX8_ARRAY(want.data(), got.data(), want.size());
  TEST_ASSERT_EQUAL_HEX8(0x8F, cmd31({0x10, 0x01}).back());
  Rig r;
  r.reply(setlocaddr(), 5);
  r.status(10);
  configure_pages(r, 100, {1, 1, 0, 0});
  keep_contact(r, 1000, kFirstCheck - 4);
  r.status(kFirstCheck + 1);
  r.status(3010);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->shown_page());
  assert_frame(ack(), r.reply(cmd31({0x10, 0x02}), 3100));
  r.run_to(3100);
  TEST_ASSERT_EQUAL_UINT8(sp::detail::kStateHint, r.model->page_state());
  r.status(3601);
  r.status(3603);
  TEST_ASSERT_EQUAL_UINT8(2, r.model->shown_page());
  const uint8_t state = r.model->page_state();
  assert_frame(ack(), r.reply(cmd31({0x10, 0x02}), 3700));
  TEST_ASSERT_EQUAL_UINT8(2, r.model->shown_page());
  TEST_ASSERT_EQUAL_UINT8(state, r.model->page_state());
  assert_frame(ack(), r.status(3710));
  assert_frame(ack(), r.reply(cmd31({0x10, 0x03}), 3720));
  assert_frame(ack(), r.reply(cmd31({0x10, 0x00}), 3730));
  TEST_ASSERT_EQUAL_UINT8(2, r.model->shown_page());
  TEST_ASSERT_EQUAL_UINT8(state, r.model->page_state());
}

// 0x17 / 0x18 next / previous active page (PageDisplayMode 0: shown at once), wrapping and skipping inactive pages.
void test_page_step()
{
  Rig r;
  boot(r, {1, 0, 1, 1});
  r.status(3010);
  r.reply(cmd31({0x11, 0}), 3020);
  r.reply(cmd31({0x17}), 3030);
  assert_frame(block({0x03, 0, 0x01, 0, 0, 0, 0, 0, 0, 0, 0x20}), r.status(3040));
  r.reply(cmd31({0x17}), 3050);
  TEST_ASSERT_EQUAL_UINT8(4, r.model->shown_page());
  r.reply(cmd31({0x17}), 3060);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->shown_page());
  r.reply(cmd31({0x18}), 3070);
  TEST_ASSERT_EQUAL_UINT8(4, r.model->shown_page());
}

// 0x12 fields: page name 15 characters, object id, name 15, DL group LE16, custom icon 9; object 0 / 5 and page 5
// change nothing; 0x1A sets the DL group of page x 4 + object.
void test_page_fields()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.reply(page_text(2, 1, 0, "Living room lights"), 10);
  r.reply(page_field(2, 3, 4, {9}), 13);
  r.reply(page_text(2, 4, 4, "Ceiling lamp main"), 16);
  r.reply(page_field(2, 5, 4, {0x34, 0x12}), 19);
  r.reply(page_text(2, 6, 4, "icon12345678"), 22);
  r.reply(page_field(2, 3, 0, {7}), 25);
  r.reply(page_field(2, 3, 5, {7}), 28);
  r.reply(page_field(5, 3, 1, {7}), 31);
  assert_frame(ack(), r.reply(cmd31({0x1A, 0x06, 0x00, 0x78, 0x56}), 34));
  const auto &p = r.model->page(1);
  TEST_ASSERT_EQUAL_STRING("Living room lig", p.name.data());
  TEST_ASSERT_EQUAL_UINT8(9, p.obj[3].id);
  TEST_ASSERT_EQUAL_STRING("Ceiling lamp ma", p.obj[3].name.data());
  TEST_ASSERT_EQUAL_HEX16(0x1234, p.obj[3].dl_group);
  TEST_ASSERT_EQUAL_STRING("icon12345", p.obj[3].icon.data());
  TEST_ASSERT_EQUAL_UINT8(0, p.obj[0].id);
  TEST_ASSERT_EQUAL_HEX16(0x5678, r.model->page(1).obj[2].dl_group);
}

// The configuration counts as received only when no page type is 4; the first active page is shown.
void test_config_complete_rule()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.reply(page_field(1, 0, 0, {0}), 10);
  r.reply(page_field(2, 0, 0, {0}), 13);
  r.reply(page_field(3, 0, 0, {1}), 16);
  TEST_ASSERT_FALSE(r.model->config_complete());
  r.reply(page_field(4, 0, 0, {0}), 19);
  TEST_ASSERT_TRUE(r.model->config_complete());
  TEST_ASSERT_EQUAL_UINT8(3, r.model->shown_page());
}

// 0x19 Draw on a FreeDraw page: OnDraw (block B kind 2) at once; while the display is off it waits for the wake.
void test_draw()
{
  Rig r;
  boot(r, {3, 0, 0, 0});
  r.status(3010);
  r.reply(cmd31({0x00}), 3050);
  r.status(3060);
  r.reply(cmd31({0x19}), 3100);
  assert_frame(block({0x01, 0, 0x01, 0, 0, 0, 0, 0, 0, 0, 0x40}), r.status(3110));
  keep_contact(r, 3500, 8100);
  r.run_to(8100);
  TEST_ASSERT_FALSE(r.model->display_on());
  r.status(8105);
  r.reply(cmd31({0x19}), 8110);
  assert_frame(ack(), r.status(8120));
  r.reply(cmd31({0x00}), 8130);
  assert_frame(block({0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80}), r.status(8140));
  assert_frame(block({0x01, 0, 0x01, 0, 0, 0, 0, 0, 0, 0, 0x40}), r.status(8150));
}

// 0x1D: mode and 20 text bytes stored; a new mode wakes the display.
void test_status_screen()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.status(10);
  assert_frame(ack(), r.reply(cmd31({0x1D, 4, 'H', 'o', 'm', 'e'}), 20));
  TEST_ASSERT_EQUAL_UINT8(4, r.model->status_screen());
  TEST_ASSERT_EQUAL_STRING("Home", r.model->status_text());
  assert_frame(block({0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80}), r.status(30));
}

// 0x1E cleaning: counter s x 10, LEDs colour 2; keys are not scanned; the main loop stops (no NO CLU while it runs);
// at its end the keys are handled again with the events suppressed.
void test_cleaning()
{
  Rig r;
  boot(r, {1, 0, 0, 0});
  r.status(3010);
  r.reply(cmd30(0, 10, "w"), 3020);
  r.status(3025);
  assert_frame(ack(), r.reply(cmd31({0x1E, 10}), 3100));
  TEST_ASSERT_EQUAL_UINT16(100, r.model->cleaning_left());
  TEST_ASSERT_TRUE(r.model->main_loop_blocked());
  TEST_ASSERT_EQUAL_UINT8(2, r.model->led(0).out);
  r.key(0, true, 3200);
  assert_frame(ack(), r.status(3300));
  r.key(0, false, 3400);
  r.run_to(12000);
  TEST_ASSERT_FALSE(r.model->no_clu());
  TEST_ASSERT_NOT_EQUAL(0, r.model->cleaning_left());
  r.run_to(14000);
  TEST_ASSERT_EQUAL_UINT16(0, r.model->cleaning_left());
  TEST_ASSERT_TRUE(r.model->no_clu());
}

// A SetBeep during the cleaning lets the main loop run for its duration (the beep wait yields).
void test_cleaning_beep_unblocks()
{
  Rig r;
  boot(r, {1, 0, 0, 0});
  r.reply(cmd31({0x1E, 20}), 3100);
  r.run_to(8500);
  TEST_ASSERT_FALSE(r.model->no_clu());
  r.reply(cmd31({0x0F, 0xE8, 0x03, 0xE8, 0x03, 0x01, 0x00}), 8600);
  r.run_to(8700);
  TEST_ASSERT_TRUE(r.model->no_clu());
}

// Runs the owner loop to `until` one deadline at a time (a zero deadline steps 1 ms) and fails when the model asks for
// an immediate pass while the cleaning runs: it cannot do that work then, so the task would spin.
void run_no_spin_while_cleaning(Rig &r, uint32_t until)
{
  while (static_cast<int32_t>(r.t - until) < 0)
  {
    r.poll_once();
    const uint32_t m = r.model->ms_to_next_poll(r.t);
    if (r.model->cleaning_left() != 0)
    {
      TEST_ASSERT_NOT_EQUAL_UINT32(0, m);
    }
    const uint32_t a = r.link->ms_to_next_poll(r.t);
    const uint32_t n = a < m ? a : m;
    r.t += n == 0 ? 1 : (until - r.t < n ? until - r.t : n);
  }
}

// Cleaning with and without a beep, with a held key the scan would change: the model never asks for an immediate
// pass while cleaning; the held key is applied after the cleaning ends.
void test_cleaning_no_spin_with_key()
{
  Rig r;
  boot(r, {1, 0, 0, 0});
  r.reply(cmd31({0x1E, 3}), 3100);
  run_no_spin_while_cleaning(r, 3200);
  r.model->key(0, true, r.t);
  run_no_spin_while_cleaning(r, 3600);
  TEST_ASSERT_EQUAL_UINT8(0, r.model->touch_key(0).value);
  r.reply(cmd31({0x0F, 0xE8, 0x03, 0xE8, 0x03, 0x01, 0x00}), 3700);
  run_no_spin_while_cleaning(r, 6000);
  TEST_ASSERT_NOT_EQUAL(0, r.model->cleaning_left());
  run_no_spin_while_cleaning(r, 6600);
  TEST_ASSERT_EQUAL_UINT16(0, r.model->cleaning_left());
  r.run_to(6700);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->touch_key(0).value);
}

}  // namespace

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_settings);
  RUN_TEST(test_proximity_timeout);
  RUN_TEST(test_buttons_led_mode);
  RUN_TEST(test_calibration);
  RUN_TEST(test_set_beep);
  RUN_TEST(test_free_draw_ops);
  RUN_TEST(test_free_draw_mode);
  RUN_TEST(test_free_draw_window_with_clu);
  RUN_TEST(test_free_draw_window_no_clu);
  RUN_TEST(test_free_draw_refused_on_buttons_page);
  RUN_TEST(test_free_draw_status_nine);
  RUN_TEST(test_free_draw_queue_full);
  RUN_TEST(test_page_nr);
  RUN_TEST(test_page_nr_runtime_acked);
  RUN_TEST(test_page_step);
  RUN_TEST(test_page_fields);
  RUN_TEST(test_config_complete_rule);
  RUN_TEST(test_draw);
  RUN_TEST(test_status_screen);
  RUN_TEST(test_cleaning);
  RUN_TEST(test_cleaning_beep_unblocks);
  RUN_TEST(test_cleaning_no_spin_with_key);
  return UNITY_END();
}

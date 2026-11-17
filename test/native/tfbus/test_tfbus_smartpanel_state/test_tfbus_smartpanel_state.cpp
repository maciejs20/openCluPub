// Native tests of lib/tfbus/tfbus_smartpanel, part 4: sensors from operator values (`io_task` 0x8454), NO CLU and the
// restart on the CLU's return (`link_poll` 0x8a8a, `link_set_state` 0x8990, SPP §6), DistributedLogic (`dl_track_key`
// 0x89f6, `dl_send` 0x8a68), the 452-byte flash copy (`cfg_pack_backup` 0x6c28, `cfg_save_flash` 0x6cf4,
// `cfg_load_flash` 0x6b78) and the snapshot fill.
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_smartpanel_state
#include <unity.h>

#include <memory>

#include "../../support/sp_rig.h"

using namespace sprig;

void setUp() {}
void tearDown() {}

namespace
{

constexpr uint32_t kFirstCheck = 3004;
// NO CLU after the contact at 5: the first link step (every 101 ms from the boot) more than 5000 ms later.
constexpr uint32_t kLostAt = 5050;

// Snapshot on the heap.
std::unique_ptr<::smartpanel::SmartPanelSnap> snap_of(const Rig &r)
{
  auto s = std::make_unique<::smartpanel::SmartPanelSnap>();
  r.model->fill(*s);
  return s;
}

// The frames of the sink that are DistributedLogic broadcasts.
std::vector<Bytes> dl_frames(const Rig &r)
{
  std::vector<Bytes> out;
  for (const Bytes &b : r.sink.sent)
  {
    if (b.size() == 7 && b[1] == 0xFF && b[2] == 0xF1)
    {
      out.push_back(b);
    }
  }
  return out;
}

// A buttons page 1 with DL groups 0, 1, 0x1234, 0 on its objects, configured, the display woken; contact at 5 only.
void boot_dl(Rig &r)
{
  r.reply(setlocaddr(), 5);
  r.reply(page_field(1, 5, 2, {0x01, 0x00}), 50);
  r.reply(page_field(1, 5, 3, {0x34, 0x12}), 53);
  configure_pages(r, 100, {1, 0, 0, 0});
  r.run_to(kFirstCheck);
  r.reply(cmd31({0x00}), 3010);
}

// Light: the average over the period, no calibration; Sensitivity 0 reports every second step.
void test_light_sensor()
{
  Rig r;
  r.model->set_operator_light(1000);
  r.reply(setlocaddr(), 5);
  r.status(10);
  assert_frame(block({0, 0, 0, 0, 0, 0, 0xE8, 0x03}), r.status(1230));
  r.reply(request(0x16, {0x01, 0x00, 0x01, 0x00}), 1240);
  r.model->set_operator_light(400);
  r.run_to(1600);
  assert_frame(block({0, 0, 0, 0, 0, 0, 0x90, 0x01}), r.status(1600));
}

// A negative operator temperature reports 0 (no report when 0 was the last value).
void test_negative_temperature()
{
  Rig r;
  r.model->set_operator_temperature(50);
  r.reply(setlocaddr(), 5);
  r.status(10);
  assert_frame(block({0, 0, 0, 0, 0x32, 0x00}), r.status(1230));
  r.model->set_operator_temperature(-150);
  r.run_to(2500);
  assert_frame(block({0, 0, 0, 0, 0x00, 0x00}), r.status(2500));
}

// NO CLU at the link step of 5050 (more than 5000 ms after the contact at 5), not before.
void test_no_clu_entry()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.run_to(kLostAt - 1);
  TEST_ASSERT_FALSE(r.model->no_clu());
  r.run_to(kLostAt);
  TEST_ASSERT_TRUE(r.model->no_clu());
  TEST_ASSERT_TRUE(snap_of(r)->no_clu_sign);
}

// NO CLU also starts 5 s after the power-on without any contact.
void test_no_clu_without_contact()
{
  Rig r;
  r.run_to(5050);
  TEST_ASSERT_TRUE(r.model->no_clu());
}

// NO CLU: settings to their defaults (Calibration kept), the flash copy loaded, every button momentary.
void test_no_clu_actions()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.reply(cmd30(0, 10, "Lamp"), 20);
  configure_pages(r, 100, {1, 0, 0, 0});
  r.reply(cmd31({0x02, 0x10, 0x27, 0, 0}), 200);
  r.reply(cmd31({0x1C, 0x03}), 203);
  r.reply(request(0x17, {0xFF, 0xFF, 0x01}), 206);
  r.reply(cmd30(0, 10, "Changed"), 4000);
  r.run_to(kLostAt);
  TEST_ASSERT_TRUE(r.model->no_clu());
  TEST_ASSERT_EQUAL_UINT32(5000, r.model->config().proximity_timeout_ms);
  TEST_ASSERT_EQUAL_INT8(3, r.model->config().calibration);
  TEST_ASSERT_EQUAL_STRING("Lamp", r.model->button(0).label.data());
  for (uint8_t i = 0; i < 16; ++i)
  {
    TEST_ASSERT_EQUAL_UINT8(0, r.model->button(i).mode);
  }
  TEST_ASSERT_EQUAL_UINT8(0, r.model->touch_key(0).mode);
}

// The CLU's return restarts the module on each contact request: PING no ACK; STATUS no reply; the own SETLOCADDR
// its ACK, then unaddressed; SEEK no reply ever.
void test_restart_on_return()
{
  {
    Rig r;
    r.reply(setlocaddr(), 5);
    r.run_to(6000);
    TEST_ASSERT_EQUAL_UINT32(0, r.send(request(0x01), 6000).size());
    TEST_ASSERT_EQUAL_INT(1, r.resets);
    TEST_ASSERT_FALSE(r.model->no_clu());
    TEST_ASSERT_EQUAL_HEX8(0xFF, r.link->address());
  }
  {
    Rig r;
    r.reply(setlocaddr(), 5);
    r.run_to(6000);
    TEST_ASSERT_EQUAL_UINT32(0, r.send(request(0x04), 6000).size());
    TEST_ASSERT_EQUAL_INT(1, r.resets);
  }
  {
    Rig r;
    r.reply(setlocaddr(), 5);
    r.run_to(6000);
    const std::vector<Bytes> out = r.send(setlocaddr(), 6000);
    TEST_ASSERT_EQUAL_UINT32(1, out.size());
    assert_frame(ack(), out[0]);
    TEST_ASSERT_EQUAL_INT(1, r.resets);
    TEST_ASSERT_EQUAL_HEX8(0xFF, r.link->address());
  }
  {
    Rig r;
    r.run_to(6000);
    TEST_ASSERT_EQUAL_UINT32(0, r.send(with_xor({0xAA, 0xFF, 0x08}), 6000).size());
    TEST_ASSERT_EQUAL_INT(1, r.resets);
    r.run_to(8000);
    TEST_ASSERT_EQUAL_UINT32(0, r.sink.sent.size());
  }
}

// DistributedLogic in NO CLU: a short press of the group-1 key sends 2 with id 0xFF00 + quarter; a hold of the
// 0x1234 key sends 1 after 200 ms, then 0 at the release; the group-0 key sends nothing.
void test_dl_values()
{
  Rig r;
  boot_dl(r);
  r.run_to(kLostAt);
  TEST_ASSERT_TRUE(r.model->no_clu());
  r.sink.sent.clear();
  r.key(1, true, 6000);
  r.key(1, false, 6100);
  r.run_to(6300);
  std::vector<Bytes> f = dl_frames(r);
  TEST_ASSERT_EQUAL_UINT32(1, f.size());
  assert_frame(with_xor({0xAA, 0xFF, 0xF1, 0x01, 0xFF, 0x02}), f[0]);
  r.sink.sent.clear();
  r.key(2, true, 7000);
  r.run_to(7150);
  TEST_ASSERT_EQUAL_UINT32(0, dl_frames(r).size());
  r.run_to(7400);
  f = dl_frames(r);
  TEST_ASSERT_EQUAL_UINT32(1, f.size());
  assert_frame(with_xor({0xAA, 0xFF, 0xF1, 0x34, 0x12, 0x01}), f[0]);
  r.sink.sent.clear();
  r.key(2, false, 8000);
  r.run_to(8200);
  f = dl_frames(r);
  TEST_ASSERT_EQUAL_UINT32(1, f.size());
  assert_frame(with_xor({0xAA, 0xFF, 0xF1, 0x34, 0x12, 0x00}), f[0]);
  r.sink.sent.clear();
  r.key(0, true, 9000);
  r.key(0, false, 9050);
  r.run_to(9500);
  TEST_ASSERT_EQUAL_UINT32(0, dl_frames(r).size());
}

// With the CLU present no DL frame is sent.
void test_dl_not_with_clu()
{
  Rig r;
  boot_dl(r);
  r.sink.sent.clear();
  r.key(1, true, 3100);
  r.key(1, false, 3150);
  keep_contact(r, 3200, 4200, 500);
  TEST_ASSERT_EQUAL_UINT32(0, dl_frames(r).size());
}

// Flash copy: written once at the configuration end, 452 bytes in the documented layout (11-character names as 9 +
// 0xFE, 10-character names whole, icons with flag 0, the touch thresholds A0 00 50 00); the same configuration
// after a restart writes nothing.
void test_flash_copy_pack()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.reply(cmd30(0, 10, "ABCDEFGHIJK"), 10);
  r.reply(cmd30(1, 10, "ABCDEFGHIJ"), 13);
  r.reply(cmd30(2, 0, "sun"), 16);
  r.reply(page_text(1, 1, 0, "Living room"), 19);
  r.reply(page_text(1, 4, 2, "Lamp"), 22);
  r.reply(page_field(1, 5, 2, {0x34, 0x12}), 25);
  configure_pages(r, 100, {1, 0, 0, 0});
  sp::FlashCopy copy;
  TEST_ASSERT_FALSE(r.model->take_flash_copy(copy));
  r.run_to(kFirstCheck);
  TEST_ASSERT_TRUE(r.model->take_flash_copy(copy));
  TEST_ASSERT_FALSE(r.model->take_flash_copy(copy));
  const uint8_t b0[11] = {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 0xFE, 1};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(b0, copy.bytes.data(), 11);
  const uint8_t b1[11] = {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 1};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(b1, copy.bytes.data() + 11, 11);
  const uint8_t b2[11] = {'s', 'u', 'n', 0, 0, 0, 0, 0, 0, 0, 0};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(b2, copy.bytes.data() + 22, 11);
  const uint8_t *page1 = copy.bytes.data() + 176;
  const uint8_t obj2[14] = {0x34, 0x12, 2, 'L', 'a', 'm', 'p', 0, 0, 0, 0, 0, 0, 0};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(obj2, page1 + 14, 14);
  TEST_ASSERT_EQUAL_UINT8(1, page1[56]);
  const uint8_t name[10] = {'L', 'i', 'v', 'i', 'n', 'g', ' ', 'r', 'o', 0xFE};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(name, page1 + 57, 10);
  const uint8_t thr[4] = {0xA0, 0x00, 0x50, 0x00};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(thr, copy.bytes.data() + 448, 4);
  Rig again(&copy);
  again.reply(setlocaddr(), 5);
  again.reply(cmd30(0, 10, "ABCDEFGHIJK"), 10);
  again.reply(cmd30(1, 10, "ABCDEFGHIJ"), 13);
  again.reply(cmd30(2, 0, "sun"), 16);
  again.reply(page_text(1, 1, 0, "Living room"), 19);
  again.reply(page_text(1, 4, 2, "Lamp"), 22);
  again.reply(page_field(1, 5, 2, {0x34, 0x12}), 25);
  configure_pages(again, 100, {1, 0, 0, 0});
  again.run_to(kFirstCheck);
  TEST_ASSERT_FALSE(again.model->take_flash_copy(copy));
}

// Flash copy load after a boot without configuration: names, ".." for a cut name, an icon entry as IconA and Label,
// page type, name, objects; the first active page is shown.
void test_flash_copy_load()
{
  sp::FlashCopy copy;
  {
    Rig r;
    r.reply(setlocaddr(), 5);
    r.reply(cmd30(0, 10, "ABCDEFGHIJK"), 10);
    r.reply(cmd30(2, 0, "sun"), 16);
    r.reply(page_text(2, 1, 0, "Kitchen lights"), 19);
    r.reply(page_field(2, 5, 1, {0x07, 0x00}), 22);
    configure_pages(r, 100, {0, 1, 0, 0});
    r.run_to(kFirstCheck);
    TEST_ASSERT_TRUE(r.model->take_flash_copy(copy));
  }
  Rig r(&copy);
  r.reply(setlocaddr(), 5);
  keep_contact(r, 1000, 14000);
  r.run_to(14026);
  TEST_ASSERT_EQUAL_STRING("ABCDEFGHI..", r.model->button(0).label.data());
  TEST_ASSERT_EQUAL_STRING("sun", r.model->button(2).icon_a.data());
  TEST_ASSERT_EQUAL_STRING("sun", r.model->button(2).label.data());
  TEST_ASSERT_EQUAL_STRING("Kitchen l..", r.model->page(1).name.data());
  TEST_ASSERT_EQUAL_UINT8(1, r.model->page(1).type);
  TEST_ASSERT_EQUAL_UINT16(7, r.model->page(1).obj[0].dl_group);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->page(1).obj[0].id);
  TEST_ASSERT_EQUAL_UINT8(2, r.model->shown_page());
}

// Snapshot: buttons (texts, mode, number, LED of the quarter), pages (type, name, object ids as text), PANEL
// (page, display, settings, page hint), no-CLU sign.
void test_snapshot_fields()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.reply(cmd30(0, 10, "Lamp"), 10);
  r.reply(cmd30(0, 0, "bulb"), 13);
  r.reply(cmd30(0, 1, "bulb_off"), 16);
  r.reply(cmd30(0, 4, "up"), 19);
  r.reply(page_text(2, 1, 0, "Second"), 22);
  configure_pages(r, 100, {1, 1, 0, 0});
  keep_contact(r, 1000, 3000);
  r.run_to(kFirstCheck);
  r.reply(request(0x17, {0x01, 0x00, 0x01}), 3010);
  r.reply(request(0x18, {0x01, 0x00, 0x02}), 3013);
  r.reply(cmd31({0x17}), 3016);
  auto s = snap_of(r);
  TEST_ASSERT_TRUE(s->valid);
  TEST_ASSERT_EQUAL_STRING("Lamp", s->buttons[0].label);
  TEST_ASSERT_EQUAL_STRING("bulb", s->buttons[0].icon_a);
  TEST_ASSERT_EQUAL_STRING("bulb_off", s->buttons[0].icon_b);
  TEST_ASSERT_EQUAL_UINT8(1, s->buttons[0].mode);
  TEST_ASSERT_EQUAL_UINT8(1, s->buttons[0].button_nr);
  TEST_ASSERT_EQUAL_UINT8(16, s->buttons[15].button_nr);
  TEST_ASSERT_EQUAL(::smartpanel::PanelLed::Green, s->buttons[0].led);
  TEST_ASSERT_TRUE(s->buttons[0].led_on);
  TEST_ASSERT_EQUAL_UINT8(1, s->pages[1].page_type);
  TEST_ASSERT_EQUAL_STRING("Second", s->pages[1].page_name);
  TEST_ASSERT_EQUAL_STRING("3", s->pages[1].object_id[2]);
  TEST_ASSERT_EQUAL_UINT8(2, s->panel.page_nr);
  TEST_ASSERT_TRUE(s->panel.display_on);
  TEST_ASSERT_EQUAL(::smartpanel::PageHintKind::IconOrName, s->panel.hint_kind);
  TEST_ASSERT_EQUAL_STRING("Second", s->panel.hint_text);
  TEST_ASSERT_EQUAL_STRING("up", s->panel.gesture_icon[0]);
  TEST_ASSERT_EQUAL_UINT8(1, s->panel.buttons_led_mode);
  TEST_ASSERT_FALSE(s->no_clu_sign);
  // The key LEDs as pin states: quarter 0 shows button 1 (green, colour 3), each quarter its LED's state.
  TEST_ASSERT_EQUAL_UINT8(3, s->quarter_led[0]);
  for (uint8_t q = 0; q < 4; ++q)
  {
    TEST_ASSERT_EQUAL_UINT8(r.model->led(q).out, s->quarter_led[q]);
  }
  r.run_to(3600);
  s = snap_of(r);
  TEST_ASSERT_EQUAL(::smartpanel::PageHintKind::None, s->panel.hint_kind);
}

// The crossed "CLU" blinks with the redraws in NO CLU (display on): toggled, then every 1002 ms.
void test_no_clu_blink()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  configure_pages(r, 100, {1, 0, 0, 0});
  r.reply(cmd31({0x00}), 4000);
  r.run_to(kLostAt);
  const bool b0 = snap_of(r)->no_clu_blink;
  r.run_to(kLostAt + 1001);
  TEST_ASSERT_EQUAL(b0, snap_of(r)->no_clu_blink);
  r.run_to(kLostAt + 1002);
  TEST_ASSERT_NOT_EQUAL(b0, snap_of(r)->no_clu_blink);
}

}  // namespace

// Runs every test of the suite.
// Unity entry: runs every test of this file.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_light_sensor);
  RUN_TEST(test_negative_temperature);
  RUN_TEST(test_no_clu_entry);
  RUN_TEST(test_no_clu_without_contact);
  RUN_TEST(test_no_clu_actions);
  RUN_TEST(test_restart_on_return);
  RUN_TEST(test_dl_values);
  RUN_TEST(test_dl_not_with_clu);
  RUN_TEST(test_flash_copy_pack);
  RUN_TEST(test_flash_copy_load);
  RUN_TEST(test_snapshot_fields);
  RUN_TEST(test_no_clu_blink);
  return UNITY_END();
}

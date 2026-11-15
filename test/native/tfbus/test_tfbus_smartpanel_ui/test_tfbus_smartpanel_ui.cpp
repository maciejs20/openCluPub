// Native tests of lib/tfbus/tfbus_smartpanel, part 3: module-side behaviour of `ui_task` 0x7464 and the page/key/
// display/gesture functions (behaviour.md §2, §4, §5): display time-out and the held momentary key, gestures with
// GestureMode and PageControlMode with and without the CLU, the thermostat page through therm_page (group get,
// single-get fallback, replies, mode-key click), the proximity sample and `prox_invalidate`, the boot without a
// configuration (flash copy after 11 steps).
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_smartpanel_ui
#include <unity.h>

#include <memory>

#include "../../support/sp_rig.h"

using namespace sprig;

void setUp() {}
void tearDown() {}

namespace
{

constexpr uint32_t kFirstCheck = 3004;

// Rig addressed at 5 with pages of the given types, the main loop running, the display woken at 3010 and its
// OnDisplayOn read.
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

// Display off ProximityTimeout (5000) + 2 ms after the last wake; OnDisplayOff.
void test_display_off_default()
{
  Rig r;
  boot_awake(r, {1, 0, 0, 0});
  keep_contact(r, 4000, 8000);
  r.run_to(8011);
  TEST_ASSERT_TRUE(r.model->display_on());
  r.run_to(8012);
  TEST_ASSERT_FALSE(r.model->display_on());
  assert_frame(block({0x00, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80}), r.status(8020));
}

// A held momentary key keeps the display on at the time-out (a wake); after the release it goes off 5002 ms after
// that wake.
void test_display_held_key()
{
  Rig r;
  boot_awake(r, {1, 0, 0, 0});
  r.key(0, true, 4000);
  r.status(4005);
  keep_contact(r, 5000, 9000);
  r.run_to(9003);
  TEST_ASSERT_TRUE(r.model->display_on());
  r.key(0, false, 9050);
  keep_contact(r, 10000, 14000);
  r.run_to(14000);
  TEST_ASSERT_TRUE(r.model->display_on());
  r.run_to(14055);
  TEST_ASSERT_FALSE(r.model->display_on());
}

// GestureMode 2 (default): UP is not classified; LEFT / RIGHT change the page (PageControlMode 1).
void test_gesture_page_change()
{
  Rig r;
  boot_awake(r, {1, 1, 0, 0});
  r.reply(cmd31({0x11, 0}), 3020);
  r.run_to(3100);
  r.model->gesture(sp::Gesture::Up, 3100);
  r.model->gesture(sp::Gesture::Right, 3100);
  TEST_ASSERT_EQUAL_UINT8(2, r.model->shown_page());
  assert_frame(block({0x02, 0, 0x01, 0, 0, 0, 0, 0, 0, 0, 0x20}), r.status(3110));
  r.run_to(3120);
  r.model->gesture(sp::Gesture::Left, 3120);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->shown_page());
}

// PageControlMode 0 with the CLU: LEFT is reported (block A byte 10 bit 3); GestureMode 3 reports UP; without the
// CLU LEFT / RIGHT change the page anyway.
void test_gesture_reported()
{
  Rig r;
  boot_awake(r, {1, 1, 0, 0});
  r.reply(cmd31({0x15, 0}), 3020);
  r.reply(cmd31({0x0D, 3}), 3023);
  r.run_to(3100);
  r.model->gesture(sp::Gesture::Left, 3100);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->shown_page());
  assert_frame(block({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x08}), r.status(3110));
  r.run_to(3120);
  r.model->gesture(sp::Gesture::Up, 3120);
  assert_frame(block({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x02}), r.status(3130));
  r.run_to(9000);
  TEST_ASSERT_TRUE(r.model->no_clu());
  r.reply(cmd31({0x15, 0}), 9000);
  r.model->gesture(sp::Gesture::Right, 9000);
  TEST_ASSERT_EQUAL_UINT8(2, r.model->shown_page());
}

// Proximity detection: block A bit 0 once per display-on period, and a wake.
void test_proximity_detect()
{
  Rig r;
  boot_awake(r, {1, 0, 0, 0});
  r.run_to(3100);
  r.model->gesture(sp::Gesture::Proximity, 3100);
  assert_frame(block({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x01}), r.status(3110));
  r.run_to(3120);
  r.model->gesture(sp::Gesture::Proximity, 3120);
  assert_frame(ack(), r.status(3130));
}

// ProximityValue: a measurement starts 6 ms after the last (500 ms after a touch), a value moved by 11 or more is
// reported in block A [11..12]; a frame byte during the measurement (`prox_invalidate`) drops the sample.
void test_proximity_value_and_invalidate()
{
  Rig r;
  boot_awake(r, {1, 0, 0, 0});
  r.run_to(3100);
  TEST_ASSERT_TRUE(r.model->proximity_measure_start(3100));
  r.model->proximity_sample(10, 3100);
  r.run_to(3106);
  TEST_ASSERT_FALSE(r.model->proximity_measure_start(3106));
  r.run_to(3108);
  TEST_ASSERT_TRUE(r.model->proximity_measure_start(3108));
  r.model->proximity_sample(40, 3108);
  assert_frame(block({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x28, 0x00}), r.status(3120));
  r.run_to(3200);
  TEST_ASSERT_TRUE(r.model->proximity_measure_start(3200));
  TEST_ASSERT_FALSE(r.model->proximity_invalid());
  r.status(3201);
  TEST_ASSERT_TRUE(r.model->proximity_invalid());
  r.model->proximity_sample(90, 3202);
  assert_frame(ack(), r.status(3210));
  r.key(0, false, 3300);
  r.run_to(3799);
  TEST_ASSERT_FALSE(r.model->proximity_measure_start(3799));
  r.run_to(3802);
  TEST_ASSERT_TRUE(r.model->proximity_measure_start(3802));
}

// Thermostat page: at the show the group get (feature 0xFE, value = Mode 13 unknown) goes into block C; without a
// group reply the single gets Mode, CurrentTemp, State and TargetTemp follow one per free block C, then the re-read
// of the still unknown set point (TargetTemp, Mode not 0).
void test_thermostat_single_gets()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.status(10);
  r.reply(page_text(1, 4, 1, "Salon"), 50);
  r.status(55);
  configure_pages(r, 100, {2, 0, 0, 0});
  keep_contact(r, 1000, kFirstCheck - 4);
  assert_frame(block({0x01, 0, 0x01, 0x01, 0xFE, 0, 0x0D, 0, 0, 0, 0x60, 0xFF, 0xFF}), r.status(kFirstCheck + 1));
  assert_frame(block({0x01, 0, 0x00, 0, 0, 0, 0, 0, 0, 0, 0x20}), r.status(3010));
  assert_frame(ack(), r.status(3100));
  const uint8_t gets[] = {8, 14, 6, 12, 12};
  uint32_t at = 3320;
  for (const uint8_t f : gets)
  {
    assert_frame(block({0x01, 0, 0x01, 0x01, f, 0, 0x0D, 0, 0, 0, 0x60, 0xFF, 0xFF}), r.status(at));
    at += 20;
  }
  assert_frame(ack(), r.status(at));
}

// Thermostat replies 0x13: single features and the group reply starting with 7 set the shown values; a page/object
// mismatch is not checked (as `therm_on_value`).
void test_thermostat_replies()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.status(10);
  r.reply(page_text(1, 4, 1, "Salon"), 50);
  r.status(55);
  configure_pages(r, 100, {2, 0, 0, 0});
  keep_contact(r, 1000, kFirstCheck - 4);
  r.status(kFirstCheck + 1);
  r.status(3010);
  r.reply(cmd31({0x13, 0x01, 0x00, 0x03, 0x04, 0x08, 0x00, 0x14, 0x00, 0x00, 0x00, 0x02}), 3020);
  TEST_ASSERT_EQUAL_UINT8(2, r.model->therm().v.mode);
  r.reply(cmd31({0x13, 0x01, 0x00, 0x01, 0x01, 0x0E, 0x00, 0xE5, 0x00, 0x00, 0x00, 0x02}), 3030);
  TEST_ASSERT_EQUAL_INT16(229, r.model->therm().v.curr);
  r.reply(cmd31({0x13, 0x01, 0x00, 0x01, 0x01, 0xFE, 0x00, 0x07, 0x00, 0x00, 0x0A, 0x00, 0xE6, 0x00, 0xD8, 0x00,
                 0xC8, 0x00, 0x0A}),
          3040);
  TEST_ASSERT_EQUAL_UINT8(0, r.model->therm().v.mode);
  TEST_ASSERT_TRUE(r.model->therm().v.state_on);
  TEST_ASSERT_EQUAL_INT16(230, r.model->therm().v.curr);
  TEST_ASSERT_EQUAL_INT16(200, r.model->therm().v.setpoint);
  TEST_ASSERT_EQUAL_UINT8(10, r.model->therm().v.ac_icon);
  const auto s = std::make_unique<::smartpanel::SmartPanelSnap>();
  r.model->fill(*s);
  TEST_ASSERT_TRUE(s->active_thermostat.valid);
  TEST_ASSERT_EQUAL_STRING("Salon", s->active_thermostat.name);
  TEST_ASSERT_EQUAL_INT16(230, s->active_thermostat.curr);
}

// Thermostat mode key click (< 400 ms): block B kind 5 (page, object).
void test_thermostat_mode_click()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  r.status(10);
  r.reply(page_text(1, 4, 1, "Salon"), 50);
  r.status(55);
  configure_pages(r, 100, {2, 0, 0, 0});
  keep_contact(r, 1000, kFirstCheck - 4);
  r.status(kFirstCheck + 1);
  r.status(3010);
  r.key(0, true, 3020);
  r.key(0, false, 3100);
  const Bytes b = r.status(3110);
  assert_frame(block({0x01, 0, 0x01, 0, 0, 0, 0, 0, 0, 0, 0xA0}), b);
}

// No configuration within the wait: after 11 steps the flash copy is loaded (none stored: everything empty) and
// the main loop starts without a page.
void test_boot_without_configuration()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  keep_contact(r, 1000, 14000);
  r.run_to(14025);
  TEST_ASSERT_FALSE(r.model->config_complete());
  const auto s = std::make_unique<::smartpanel::SmartPanelSnap>();
  r.model->fill(*s);
  TEST_ASSERT_FALSE(s->valid);
  r.run_to(14026);
  r.model->fill(*s);
  TEST_ASSERT_TRUE(s->valid);
  TEST_ASSERT_EQUAL_UINT8(0, r.model->shown_page());
  TEST_ASSERT_EQUAL_UINT8(0, r.model->page_type(1));
}

// config_wait_over: false through the boot and the wait, true with the main stage – without a configuration at the
// end of the 11 steps (config_complete false), with one at the first check after it came (config_complete true).
void test_config_wait_over()
{
  Rig r;
  r.reply(setlocaddr(), 5);
  keep_contact(r, 1000, 14000);
  r.run_to(14025);
  TEST_ASSERT_FALSE(r.model->config_wait_over());
  r.run_to(14026);
  TEST_ASSERT_TRUE(r.model->config_wait_over());
  TEST_ASSERT_FALSE(r.model->config_complete());
  Rig c;
  c.reply(setlocaddr(), 5);
  c.status(10);
  configure_pages(c, 100, {1, 0, 0, 0});
  TEST_ASSERT_FALSE(c.model->config_wait_over());
  keep_contact(c, 1000, kFirstCheck - 4);
  c.run_to(kFirstCheck - 1);
  TEST_ASSERT_FALSE(c.model->config_wait_over());
  c.run_to(kFirstCheck + 1);
  TEST_ASSERT_TRUE(c.model->config_wait_over());
  TEST_ASSERT_TRUE(c.model->config_complete());
}

// Leaving a buttons page releases a held momentary key (block A value 0); the finger still on the key presses the
// button of the new page at the next scan.
void test_leave_releases_held_key()
{
  Rig r;
  boot_awake(r, {1, 1, 0, 0});
  r.reply(page_field(2, 3, 1, {5}), 3017);
  r.reply(cmd31({0x11, 0}), 3020);
  r.key(0, true, 3100);
  r.status(3105);
  r.reply(cmd31({0x17}), 3200);
  const Bytes a = r.status(3210);
  TEST_ASSERT_EQUAL_HEX8(0x20, a[3 + 10]);
  assert_frame(block({0x11, 0x00, 0x10, 0x00}), r.status(3220));
}

}  // namespace

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_display_off_default);
  RUN_TEST(test_display_held_key);
  RUN_TEST(test_gesture_page_change);
  RUN_TEST(test_gesture_reported);
  RUN_TEST(test_proximity_detect);
  RUN_TEST(test_proximity_value_and_invalidate);
  RUN_TEST(test_thermostat_single_gets);
  RUN_TEST(test_thermostat_replies);
  RUN_TEST(test_thermostat_mode_click);
  RUN_TEST(test_boot_without_configuration);
  RUN_TEST(test_config_wait_over);
  RUN_TEST(test_leave_releases_held_key);
  return UNITY_END();
}

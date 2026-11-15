// Native tests of lib/tfbus/tfbus_smartpanel, part 1: status blocks A/B/C (SPP §3, `tfb_send_status` 0x6944 and the
// queue functions of `tfbus.c`) and the requests 0x11, 0x12, 0x16, 0x17, 0x18, 0x30 (SPP §2.1, `proto.c`), through
// the SmartPanel link with the owner rules of test/native/support/sp_rig.h.  Byte-exact frames.
//
// SPP matrix (docs/smartpanel-firmware/reference/tfbus-protocol.md = SPP, docs/tfbus-spec.md = spec): every row and
// the test that covers it (suite: L = test_tfbus_link_rules, H = test_tfbus_link_hooks, S = test_tfbus_seek,
// 1 = this file, C = test_tfbus_smartpanel_cmd, U = test_tfbus_smartpanel_ui, T = test_tfbus_smartpanel_state,
// M = test_tfbus_smartpanel_more, R = test_tfbus_smartpanel_replay).
//
// SPP §2.1 requests (spec §4.1.2):
//   0x01 PING contact + ACK ............... L test_ping_serial_version, H test_contact_without_restart
//   0x02 SETLOCADDR (never NACK) .......... L test_sp_setlocaddr, R test_v41_restart
//   0x03 serial check ..................... L test_check_serial
//   0x04 STATUS (contact, block or ACK) ... 1 test_first_status_block_a, L test_status_address_filter
//   0x05 serial ........................... L test_ping_serial_version
//   0x06 no reply ......................... L test_known_without_handler
//   0x07 RESET ............................ 1 test_reset_block_a_pending, L test_reset
//   0x08 SEEK (delayed, unaddressed) ...... L test_seek_reply_dfm_sp, S test_smartpanel_ignores_index
//   0x11 / 0x12 output mask (I-35) ........ 1 test_setout_clrout
//   0x16 SETSENSITIVITY, type 2 ACK 0 ..... 1 test_setsensitivity, T test_light_sensor
//   0x17 SETKEYBOARDMODE .................. 1 test_keyboard_mode, test_keyboard_mode_keys
//   0x18 TESTKEYBOARD ..................... 1 test_testkeyboard_steady, test_testkeyboard_blink, M test_led_commands
//   0x30 icon / text ...................... 1 test_icon_text
//   0x31 PANEL_SET_CMD .................... C (below)
//   0xF9 GET_VER .......................... L test_ping_serial_version
//   0x0B, 0x2A no reply ................... H test_sp_never_forced_status, L test_forceask
// SPP §2.2 0x31 subs:
//   0x00 wake ............................. C test_draw, test_proximity_timeout
//   0x01, 0x0C, 0x0D, 0x0E, 0x11, 0x15, 0x16, 0x1C settings ... C test_settings, test_calibration
//   0x02 ProximityTimeout ................. C test_proximity_timeout
//   0x03..0x0A, 0x1B free draw ............ C test_free_draw_ops, test_free_draw_mode, test_free_draw_queue_full,
//                                           test_free_draw_refused_on_buttons_page, test_free_draw_status_nine
//   0x0B Vibra (ACK) ...................... C test_settings
//   0x0F SetBeep (A-116) .................. C test_set_beep, test_cleaning_beep_unblocks
//   0x10 SetPageNr ........................ C test_page_nr
//   0x12 page fields, 0x1A DL group ....... C test_page_fields, test_config_complete_rule
//   0x13 object reply (thermostat) ........ U test_thermostat_replies, M test_thermostat_reply_variants
//   0x14 ButtonsLEDMode + refresh ......... C test_buttons_led_mode, M test_led_commands
//   0x17 / 0x18 next / previous page ...... C test_page_step
//   0x19 Draw ............................. C test_draw
//   0x1D status screen .................... C test_status_screen, M test_boot_status_ap, test_boot_status_nine,
//                                           test_boot_status_connecting_connected_emergency
//   0x1E cleaning ......................... C test_cleaning, M test_cleaning_end, test_cleaning_blocks_proximity
//   above 0x1E ............................ C test_settings
// SPP §3 blocks (spec §4.1.3):
//   priority C > B > A, ACK when idle ..... 1 test_block_priority, test_first_status_block_a
//   A keys, clearing, sensors stay ........ 1 test_block_a_keys, test_block_a_sensors_stay
//   A gestures / proximity ................ U test_gesture_reported, test_proximity_detect,
//                                           test_proximity_value_and_invalidate
//   B kinds 1, 2, 5 ....................... 1 test_page_shown_block_b, C test_free_draw_ops,
//                                           U test_thermostat_mode_click
//   C type 3 (refused while pending) ...... U test_thermostat_single_gets
//   C type 4 display on / off ............. 1 test_display_on_block_c, test_display_off_block_c
//   A pending at boot and reset ........... 1 test_first_status_block_a, test_reset_block_a_pending
// SPP §4 SEEK ............................. L test_seek_reply_dfm_sp, H test_restart_seek
// SPP §5 thermostat cycle ................. U test_thermostat_single_gets, test_thermostat_replies,
//                                           M test_thermostat_keys, test_thermostat_reactivate_and_leave
//   group wait from the send, failed group reply, refused key, big icon ... M test_thermostat_group_wait_from_send,
//                                           test_thermostat_group_failed, test_thermostat_refused_and_big_icon
// SPP §6 NO CLU, reboot, DL (spec §4.1.6):
//   NO CLU entry 5001..5101 ms ............ T test_no_clu_entry, test_no_clu_without_contact
//   NO CLU actions ........................ T test_no_clu_actions, test_no_clu_blink, M test_thermostat_no_clu
//   reboot on return (4 requests) ......... T test_restart_on_return, H test_restart_*
//   DL 2 / 1 / 0, groups 0, 1, N .......... T test_dl_values, test_dl_not_with_clu
//   flash copy (452 B) .................... T test_flash_copy_pack, test_flash_copy_load
// spec §4.1.4 timing and defaults:
//   display time-out 5000, held key ....... U test_display_off_default, test_display_held_key
//   gestures / PageControlMode ............ U test_gesture_page_change, test_gesture_reported, M test_gesture_display
//   power-on state, config wait 11 s ...... U test_boot_without_configuration, 1 test_page_shown_block_b
//   boot time after a reset, SEEK tick .... M test_boot_silence_and_seek_slot, R test_v41_restart
//   prox_invalidate (`tfb_rx_byte`) ....... H test_activity_*, U test_proximity_value_and_invalidate
// spec §4.1.5 snapshot ..................... T test_snapshot_fields, C test_free_draw_ops, U test_thermostat_replies
// spec §8.1 trace replay ................... R test_v40_steady, test_v41_restart, test_v42_restart, test_v43_inputs
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_smartpanel
#include <unity.h>

#include <cstring>

#include "../../support/sp_rig.h"

using namespace sprig;

void setUp() {}
void tearDown() {}

namespace
{

// Boot screens end and the configuration wait checks first at 1002 + 2002 ms.
constexpr uint32_t kFirstCheck = 3004;

// Rig with the panel addressed at t = 5.
Rig &addressed(Rig &r)
{
  assert_frame(ack(), r.reply(setlocaddr(), 5));
  return r;
}

// Construction: the first STATUS gets block A with zeros (`tfb_init` A pending), the second ACK.
void test_first_status_block_a()
{
  Rig r;
  addressed(r);
  assert_frame(block({}), r.status(10));
  assert_frame(ack(), r.status(20));
}

// RESET 0x07 restarts the model: unaddressed, block A pending again.
void test_reset_block_a_pending()
{
  Rig r;
  addressed(r);
  r.status(10);
  r.send(with_xor({0xAA, 0xFF, 0x07}), 30);
  TEST_ASSERT_EQUAL_INT(1, r.resets);
  TEST_ASSERT_EQUAL_UINT32(0, r.send(request(0x04), 40).size());
  assert_frame(ack(), r.reply(setlocaddr(), 50));
  assert_frame(block({}), r.status(60));
}

// The display is "off" after `disp_init`: the first text (cfg_set_string wakes it) queues OnDisplayOn, block C type
// 4 with [0] = 1; C goes before A; a second text queues nothing.
void test_display_on_block_c()
{
  Rig r;
  addressed(r);
  assert_frame(ack(), r.reply(cmd30(0, 10, "Lamp"), 20));
  assert_frame(block({0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80}), r.status(30));
  assert_frame(block({}), r.status(40));
  r.reply(cmd30(1, 10, "X"), 50);
  assert_frame(ack(), r.status(60));
}

// The display time-out runs in the main loop only: without a configuration the wait ends after 11 steps
// (3004 + 11 x 1002 ms) and the expired `disp_init` time (5000 ms) gives OnDisplayOff, block C type 4 [0] = 0.
void test_display_off_block_c()
{
  Rig r;
  addressed(r);
  r.status(10);
  for (uint32_t at = 1000; at <= 14000; at += 1000)
  {
    assert_frame(ack(), r.status(at));
  }
  assert_frame(ack(), r.status(14025));
  assert_frame(block({0x00, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80}), r.status(14027));
}

// Configuration complete before the wait ends: at the first check the page is shown, block B kind 1 page 1,
// previous page 0.
void test_page_shown_block_b()
{
  Rig r;
  addressed(r);
  r.status(10);
  configure_buttons(r, 100);
  assert_frame(ack(), r.status(kFirstCheck - 1));
  assert_frame(block({0x01, 0, 0x00, 0, 0, 0, 0, 0, 0, 0, 0x20}), r.status(kFirstCheck + 1));
  assert_frame(ack(), r.status(kFirstCheck + 10));
}

// A key change on the shown buttons page: block A changed mask and values (the first press also wakes the display,
// "off" since `disp_init`: OnDisplayOn first); after the send bytes 0..3 and 10 are cleared; a press and release
// before the poll report "changed, 0".
void test_block_a_keys()
{
  Rig r;
  addressed(r);
  r.status(10);
  configure_buttons(r, 100);
  r.status(kFirstCheck + 1);
  r.run_to(3100);
  r.key(1, true, 3100);
  assert_frame(block({0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80}), r.status(3105));
  assert_frame(block({0x02, 0x00, 0x02, 0x00}), r.status(3110));
  r.key(1, false, 3120);
  r.key(2, true, 3121);
  r.key(2, false, 3122);
  assert_frame(block({0x06, 0x00, 0x00, 0x00}), r.status(3130));
  assert_frame(ack(), r.status(3140));
}

// Sensors: the first report 11 ADC steps (11 x 102 ms) after the first `io_task` pass, which follows the SD check
// (t = 0 in rig time), sets block A [4..5] / [6..7]; they stay after
// the send and a key change carries them again.
void test_block_a_sensors_stay()
{
  Rig r;
  r.model->set_operator_temperature(215);
  r.model->set_operator_light(500);
  addressed(r);
  assert_frame(block({}), r.status(10));
  assert_frame(ack(), r.status(1121));
  assert_frame(block({0, 0, 0, 0, 0xD7, 0x00, 0xF4, 0x01}), r.status(1123));
  configure_buttons(r, 1300);
  r.status(kFirstCheck + 1);
  r.key(0, true, 3100);
  r.status(3105);
  assert_frame(block({0x01, 0x00, 0x01, 0x00, 0xD7, 0x00, 0xF4, 0x01}), r.status(3110));
}

// Priority C > B > A with all three pending.
void test_block_priority()
{
  Rig r;
  addressed(r);
  configure_buttons(r, 100);
  r.reply(cmd30(0, 10, "A"), 200);
  r.run_to(kFirstCheck + 1);
  r.key(0, true, kFirstCheck + 2);
  const Bytes c = r.status(kFirstCheck + 5);
  TEST_ASSERT_EQUAL_HEX8(0x80, c[3 + 10]);
  const Bytes b = r.status(kFirstCheck + 6);
  TEST_ASSERT_EQUAL_HEX8(0x20, b[3 + 10]);
  const Bytes a = r.status(kFirstCheck + 7);
  TEST_ASSERT_EQUAL_HEX8(0x01, a[3]);
  assert_frame(ack(), r.status(kFirstCheck + 8));
}

// 0x11 / 0x12: the output mask is set / cleared and kept (I-35: nothing driven); ACK.
void test_setout_clrout()
{
  Rig r;
  addressed(r);
  assert_frame(ack(), r.reply(request(0x11, {0x05}), 10));
  TEST_ASSERT_EQUAL_HEX8(0x05, r.model->output_mask());
  assert_frame(ack(), r.reply(request(0x11, {0x0A}), 20));
  TEST_ASSERT_EQUAL_HEX8(0x0F, r.model->output_mask());
  assert_frame(ack(), r.reply(request(0x12, {0x03}), 30));
  TEST_ASSERT_EQUAL_HEX8(0x0C, r.model->output_mask());
}

// 0x16 temperature: period 2 x 100 ms and threshold 5: a change below the threshold is not reported, one of 5 is.
// Light type 1 ACK; type 2 "ACK 0".
void test_setsensitivity()
{
  Rig r;
  r.model->set_operator_temperature(200);
  addressed(r);
  r.status(10);
  r.run_to(1300);
  assert_frame(block({0, 0, 0, 0, 0xC8, 0x00}), r.status(1300));
  assert_frame(ack(), r.reply(request(0x16, {0x00, 0x02, 0x05, 0x00}), 1310));
  r.model->set_operator_temperature(203);
  r.run_to(3000);
  assert_frame(ack(), r.status(3000));
  r.model->set_operator_temperature(205);
  r.run_to(4000);
  assert_frame(block({0, 0, 0, 0, 0xCD, 0x00}), r.status(4000));
  assert_frame(ack(), r.reply(request(0x16, {0x01, 0x0A, 0x01, 0x00}), 4010));
  assert_frame(nack(), r.reply(request(0x16, {0x02, 0x0A, 0x01, 0x00}), 4020));
}

// 0x17: mode 0/1/2 per mask stored in the buttons; mode 3 changes nothing; ACK each.
void test_keyboard_mode()
{
  Rig r;
  addressed(r);
  assert_frame(ack(), r.reply(request(0x17, {0x05, 0x00, 0x01}), 10));
  TEST_ASSERT_EQUAL_UINT8(1, r.model->button(0).mode);
  TEST_ASSERT_EQUAL_UINT8(0, r.model->button(1).mode);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->button(2).mode);
  assert_frame(ack(), r.reply(request(0x17, {0x00, 0x80, 0x02}), 20));
  TEST_ASSERT_EQUAL_UINT8(2, r.model->button(15).mode);
  assert_frame(ack(), r.reply(request(0x17, {0x01, 0x00, 0x00}), 30));
  TEST_ASSERT_EQUAL_UINT8(0, r.model->button(0).mode);
  assert_frame(ack(), r.reply(request(0x17, {0xFF, 0xFF, 0x03}), 40));
  TEST_ASSERT_EQUAL_UINT8(2, r.model->button(15).mode);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->button(2).mode);
}

// 0x17 on the shown page: a locked key reports nothing on touch; a bistable key toggles on the press only.
void test_keyboard_mode_keys()
{
  Rig r;
  addressed(r);
  r.status(10);
  configure_buttons(r, 100);
  r.status(kFirstCheck + 1);
  r.reply(request(0x17, {0x01, 0x00, 0x02}), 3100);
  r.reply(request(0x17, {0x02, 0x00, 0x01}), 3105);
  TEST_ASSERT_EQUAL_UINT8(2, r.model->touch_key(0).mode);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->touch_key(1).mode);
  r.status(3110);
  r.reply(cmd30(0, 10, "wake"), 3112);
  r.status(3114);
  r.status(3116);
  r.key(0, true, 3120);
  r.key(0, false, 3130);
  assert_frame(ack(), r.status(3140));
  r.key(1, true, 3150);
  assert_frame(block({0x02, 0x00, 0x02, 0x00}), r.status(3160));
  r.key(1, false, 3170);
  assert_frame(ack(), r.status(3180));
  r.key(1, true, 3190);
  assert_frame(block({0x02, 0x00, 0x00, 0x00}), r.status(3200));
}

// 0x18: LED codes per mask: 2 colour 3 steady, 0x10 colour 2, 4 off (dim with ButtonsLEDMode 1); the codes are
// stored in the buttons (ShowOK / ShowError as 0); unknown codes change nothing; ACK each.
void test_testkeyboard_steady()
{
  Rig r;
  addressed(r);
  configure_buttons(r, 100);
  r.run_to(kFirstCheck + 1);
  assert_frame(ack(), r.reply(request(0x18, {0x01, 0x00, 0x02}), 3100));
  TEST_ASSERT_EQUAL_UINT8(3, r.model->led(0).out);
  TEST_ASSERT_EQUAL_UINT8(2, r.model->button(0).led_code);
  assert_frame(ack(), r.reply(request(0x18, {0x02, 0x00, 0x10}), 3110));
  TEST_ASSERT_EQUAL_UINT8(2, r.model->led(1).out);
  TEST_ASSERT_EQUAL_UINT8(4, r.model->button(1).led_code);
  assert_frame(ack(), r.reply(request(0x18, {0x01, 0x00, 0x04}), 3120));
  TEST_ASSERT_EQUAL_UINT8(1, r.model->led(0).out);
  assert_frame(ack(), r.reply(request(0x18, {0x01, 0x00, 0x07}), 3130));
  TEST_ASSERT_EQUAL_UINT8(0, r.model->button(0).led_code);
  assert_frame(ack(), r.reply(request(0x18, {0x01, 0x00, 0x00}), 3140));
  TEST_ASSERT_EQUAL_UINT8(0, r.model->button(0).led_code);
}

// 0x18 ShowOK: phase 0 (off) at once and, the phase time being the boot's (more than 80 ms ago), phase 1 (colour 3)
// in the same ms; then a phase each 81 ms, odd phases lit; after phase 14 the steady state (off = dim) returns:
// 7 flashes in 1134 ms.  ShowError the same in colour 2.
void test_testkeyboard_blink()
{
  Rig r;
  addressed(r);
  configure_buttons(r, 100);
  r.run_to(kFirstCheck + 1);
  r.reply(request(0x18, {0x01, 0x00, 0x00}), 4000);
  r.run_to(4000);
  TEST_ASSERT_TRUE(r.model->led(0).blinking);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->led(0).blink_cnt);
  TEST_ASSERT_EQUAL_UINT8(3, r.model->led(0).out);
  r.run_to(4080);
  TEST_ASSERT_EQUAL_UINT8(3, r.model->led(0).out);
  r.run_to(4081);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->led(0).out);
  r.run_to(4162);
  TEST_ASSERT_EQUAL_UINT8(3, r.model->led(0).out);
  r.run_to(4000 + 12 * 81);
  TEST_ASSERT_EQUAL_UINT8(3, r.model->led(0).out);
  r.run_to(4000 + 13 * 81);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->led(0).out);
  TEST_ASSERT_TRUE(r.model->led(0).blinking);
  r.run_to(4000 + 14 * 81 - 1);
  TEST_ASSERT_TRUE(r.model->led(0).blinking);
  r.run_to(4000 + 14 * 81);
  TEST_ASSERT_FALSE(r.model->led(0).blinking);
  TEST_ASSERT_EQUAL_UINT8(0, r.model->led(0).mode);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->led(0).out);
  r.reply(request(0x18, {0x02, 0x00, 0x01}), 6000);
  r.run_to(6000);
  TEST_ASSERT_EQUAL_UINT8(2, r.model->led(1).out);
}

// 0x30: Label 15 characters (byte 15 stays 0), IconA / IconB 9, gesture icons 2..5; button 16 and id 7 change
// nothing; ACK each.
void test_icon_text()
{
  Rig r;
  addressed(r);
  assert_frame(ack(), r.reply(cmd30(3, 10, "ABCDEFGHIJKLMNOPQRST"), 10));
  TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJKLMNO", r.model->button(3).label.data());
  assert_frame(ack(), r.reply(cmd30(3, 0, "lamp_on_xyz"), 20));
  TEST_ASSERT_EQUAL_STRING("lamp_on_x", r.model->button(3).icon_a.data());
  assert_frame(ack(), r.reply(cmd30(3, 1, "off"), 30));
  TEST_ASSERT_EQUAL_STRING("off", r.model->button(3).icon_b.data());
  assert_frame(ack(), r.reply(cmd30(3, 0, "ab"), 40));
  TEST_ASSERT_EQUAL_STRING("ab", r.model->button(3).icon_a.data());
  assert_frame(ack(), r.reply(cmd30(9, 2, "left"), 50));
  assert_frame(ack(), r.reply(cmd30(0, 5, "down"), 60));
  TEST_ASSERT_EQUAL_STRING("left", r.model->gesture_icon(0));
  TEST_ASSERT_EQUAL_STRING("down", r.model->gesture_icon(3));
  assert_frame(ack(), r.reply(cmd30(16, 10, "nope"), 70));
  assert_frame(ack(), r.reply(cmd30(3, 7, "nope"), 80));
  TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJKLMNO", r.model->button(3).label.data());
}

}  // namespace

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_first_status_block_a);
  RUN_TEST(test_reset_block_a_pending);
  RUN_TEST(test_display_on_block_c);
  RUN_TEST(test_display_off_block_c);
  RUN_TEST(test_page_shown_block_b);
  RUN_TEST(test_block_a_keys);
  RUN_TEST(test_block_a_sensors_stay);
  RUN_TEST(test_block_priority);
  RUN_TEST(test_setout_clrout);
  RUN_TEST(test_setsensitivity);
  RUN_TEST(test_keyboard_mode);
  RUN_TEST(test_keyboard_mode_keys);
  RUN_TEST(test_testkeyboard_steady);
  RUN_TEST(test_testkeyboard_blink);
  RUN_TEST(test_icon_text);
  return UNITY_END();
}

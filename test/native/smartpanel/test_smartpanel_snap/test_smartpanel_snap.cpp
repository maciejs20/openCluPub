// Tests for snap_should_publish() and snap_copy() from lib/smartpanel/smartpanel_snap/.
// Requirement: the SmartPanel snapshot sequence counter must be incremented only when the
// visible content changes (Req-3c, zadanie.md §4).
// snap_should_publish() is the pure function that makes that decision; it returns true when
// the staging buffer differs from the held buffer in any field.
// Run: bash .claude/skills/openclu-coding/test.sh test_smartpanel_snap

#include <unity.h>

#include <cstring>

#include "smartpanel_snap.h"

using smartpanel::SmartPanelSnap;
using smartpanel::PanelButtonSnap;
using smartpanel::PanelPageSnap;
using smartpanel::PanelLed;
using smartpanel::snap_should_publish;
using smartpanel::snap_copy;
using smartpanel::PanelSnap;
using smartpanel::panel_snap_reset_keep_draw;

// Unity hooks: nothing to set up.
void setUp()
{
}

// Unity hooks: nothing to tear down.
void tearDown()
{
}

// ---- snap_should_publish -----------------------------------------------------------------------

// Two default-constructed (all-zero) snapshots are equal: no publish needed.
void test_identical_empty_snaps_no_publish()
{
  SmartPanelSnap a{};
  SmartPanelSnap b{};
  TEST_ASSERT_FALSE(snap_should_publish(a, b));
}

// A snapshot with valid=true differs from an all-zero one: publish needed.
void test_valid_flag_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.valid = true;
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// button_count change alone triggers a publish.
void test_button_count_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.button_count = 3;
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// page_count change alone triggers a publish.
void test_page_count_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.page_count = 2;
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// A change to a button label triggers a publish.
void test_button_label_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.buttons[0].label[0] = 'A';
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// A change to button icon_a triggers a publish.
void test_button_icon_a_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.buttons[2].icon_a[0] = 'X';
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// A change to button mode triggers a publish.
void test_button_mode_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.buttons[1].mode = 1; // bistable
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// A change to button LED state triggers a publish.
void test_button_led_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.buttons[0].led = PanelLed::Green;
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// A change to led_on triggers a publish.
void test_button_led_on_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.buttons[0].led_on = true;
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// A change to blink_phase_ms triggers a publish.
void test_button_blink_phase_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.buttons[3].blink_phase_ms = 250;
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// A change to the last button slot (index 15) triggers a publish.
void test_button_last_slot_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.buttons[smartpanel::kSmartPanelMaxButtons - 1].value = 1;
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// A change to page_type triggers a publish.
void test_page_type_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.pages[0].page_type = 1; // Buttons
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// A change to page_name triggers a publish.
void test_page_name_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.pages[1].page_name[0] = 'R';
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// A change to object_id triggers a publish.
void test_page_object_id_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.pages[0].object_id[2][0] = '5';
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// A change to the last page slot (index 3) triggers a publish.
void test_page_last_slot_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.pages[smartpanel::kSmartPanelMaxPages - 1].page_type = 2;
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// After a publish (copy stage → held), a second call with the same staging data returns false.
void test_no_publish_after_copy()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.valid        = true;
  stage.button_count = 1;
  stage.buttons[0].label[0] = 'Z';

  // First publish: stage differs from held.
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));

  // Simulate the publish: copy stage into held.
  held = stage;

  // No visible change: no publish.
  TEST_ASSERT_FALSE(snap_should_publish(stage, held));
}

// Symmetry: snap_should_publish(a, b) == snap_should_publish(b, a) for the equal case.
void test_symmetry_equal()
{
  SmartPanelSnap a{};
  SmartPanelSnap b{};
  TEST_ASSERT_EQUAL(snap_should_publish(a, b), snap_should_publish(b, a));
}

// Entry point for the native test runner.

// ---- FreeDraw list: compared and copied by its generation counter -------------------------------

// Fills `snap.panel.draw_list` with `n` DrawPoint commands at x = 0..n-1.
static void fill_points(SmartPanelSnap &snap, int n)
{
  snap.panel.draw_list.count = n;
  for (int i = 0; i < n; ++i)
  {
    snap.panel.draw_list.cmds[i].kind = smartpanel::DrawCmdKind::DrawPoint;
    snap.panel.draw_list.cmds[i].x    = static_cast<std::uint8_t>(i);
  }
}

// A different draw list with the same generation is not a change: the producer bumps the counter.
void test_draw_list_without_gen_change_no_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  fill_points(stage, 3);
  TEST_ASSERT_FALSE(snap_should_publish(stage, held));
}

// A new generation triggers a publish.
void test_freedraw_gen_change_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.panel.freedraw_gen = 1u;
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// The fields after the draw list in the struct are still compared.
void test_field_after_draw_list_triggers_publish()
{
  SmartPanelSnap stage{};
  SmartPanelSnap held{};
  stage.no_clu_sign = true;
  TEST_ASSERT_TRUE(snap_should_publish(stage, held));
}

// snap_copy with the same generation copies the other fields and leaves the list untouched.
void test_snap_copy_same_gen_keeps_list()
{
  SmartPanelSnap src{};
  SmartPanelSnap dst{};
  fill_points(src, 2);
  src.valid       = true;
  src.no_clu_sign = true;
  src.panel.page_nr = 3u;
  snap_copy(dst, src);
  TEST_ASSERT_TRUE(dst.valid);
  TEST_ASSERT_TRUE(dst.no_clu_sign);
  TEST_ASSERT_EQUAL_UINT8(3u, dst.panel.page_nr);
  TEST_ASSERT_EQUAL_INT(0, dst.panel.draw_list.count);
}

// snap_copy with a new generation copies the used part of the list and the counter.
void test_snap_copy_new_gen_copies_list()
{
  SmartPanelSnap src{};
  SmartPanelSnap dst{};
  fill_points(src, 3);
  src.panel.freedraw_gen = 7u;
  snap_copy(dst, src);
  TEST_ASSERT_EQUAL_UINT32(7u, dst.panel.freedraw_gen);
  TEST_ASSERT_EQUAL_INT(3, dst.panel.draw_list.count);
  TEST_ASSERT_EQUAL_UINT8(2u, dst.panel.draw_list.cmds[2].x);
  TEST_ASSERT_FALSE(snap_should_publish(dst, src));
}

// draw_list_copy shortens the destination to the source count (an emptied list stays empty).
void test_draw_list_copy_empty_source()
{
  SmartPanelSnap src{};
  SmartPanelSnap dst{};
  fill_points(dst, 4);
  smartpanel::draw_list_copy(dst.panel.draw_list, src.panel.draw_list);
  TEST_ASSERT_EQUAL_INT(0, dst.panel.draw_list.count);
}

// draw_list_copy at full capacity copies every command.
void test_draw_list_copy_full_capacity()
{
  using smartpanel::kDrawCmdCapacity;
  SmartPanelSnap src{};
  SmartPanelSnap dst{};
  fill_points(src, kDrawCmdCapacity);
  smartpanel::draw_list_copy(dst.panel.draw_list, src.panel.draw_list);
  TEST_ASSERT_EQUAL_INT(kDrawCmdCapacity, dst.panel.draw_list.count);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(kDrawCmdCapacity - 1),
                          dst.panel.draw_list.cmds[kDrawCmdCapacity - 1].x);
}

// ---- panel_snap_reset_keep_draw --------------------------------------------------------------

// The draw list and its generation survive the reset.
void test_panel_reset_keeps_list_and_gen()
{
  auto *p = new PanelSnap();
  p->draw_list.count = 2;
  p->draw_list.cmds[1].x = 9u;
  p->freedraw_gen = 41u;
  p->page_nr = 3u;
  panel_snap_reset_keep_draw(*p);
  TEST_ASSERT_EQUAL_UINT32(41u, p->freedraw_gen);
  TEST_ASSERT_EQUAL_INT(2, p->draw_list.count);
  TEST_ASSERT_EQUAL_UINT8(9u, p->draw_list.cmds[1].x);
  delete p;
}

// Every byte outside the list (each field, before and after the list, and padding) returns to the
// value of a default PanelSnap, except the kept generation.
void test_panel_reset_restores_every_other_field()
{
  auto *dirty = new PanelSnap();
  auto *fresh = new PanelSnap();
  auto *bytes = reinterpret_cast<unsigned char *>(dirty);
  std::memset(bytes, 0x5a, smartpanel::kPanelDrawListBegin);
  std::memset(bytes + smartpanel::kPanelDrawListEnd, 0x5a, sizeof(PanelSnap) - smartpanel::kPanelDrawListEnd);
  dirty->freedraw_gen = 0u;
  panel_snap_reset_keep_draw(*dirty);
  const auto *want = reinterpret_cast<const unsigned char *>(fresh);
  TEST_ASSERT_EQUAL_MEMORY(want, bytes, smartpanel::kPanelDrawListBegin);
  TEST_ASSERT_TRUE(std::memcmp(want + smartpanel::kPanelDrawListEnd, bytes + smartpanel::kPanelDrawListEnd,
                               sizeof(PanelSnap) - smartpanel::kPanelDrawListEnd) == 0);
  TEST_ASSERT_EQUAL_UINT8(1u, dirty->page_nr);
  TEST_ASSERT_EQUAL_UINT8(1u, dirty->buttons_led_mode);
  TEST_ASSERT_EQUAL_UINT8(2u, dirty->gesture_sens);
  TEST_ASSERT_FALSE(dirty->freedraw_overflow);
  delete dirty;
  delete fresh;
}

// UI-5: snap_copy_keep_ui copies the producer's fields but keeps the three no-CLU fields the ui task decides.
void test_snap_copy_keep_ui_keeps_no_clu_fields()
{
  static smartpanel::SmartPanelSnap src;
  static smartpanel::SmartPanelSnap dst;
  src = smartpanel::SmartPanelSnap{};
  dst = smartpanel::SmartPanelSnap{};
  src.panel.page_nr = 3u;
  src.no_clu_sign = false;
  src.no_clu_blink = false;
  src.freedraw_no_clu_screen = false;
  dst.no_clu_sign = true;
  dst.no_clu_blink = true;
  dst.freedraw_no_clu_screen = true;
  smartpanel::snap_copy_keep_ui(dst, src);
  TEST_ASSERT_EQUAL_UINT8(3u, dst.panel.page_nr);
  TEST_ASSERT_TRUE(dst.no_clu_sign);
  TEST_ASSERT_TRUE(dst.no_clu_blink);
  TEST_ASSERT_TRUE(dst.freedraw_no_clu_screen);
  smartpanel::snap_copy(dst, src);
  TEST_ASSERT_FALSE(dst.no_clu_sign);
}

// Unity runner: runs every snapshot test.
int main(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(test_identical_empty_snaps_no_publish);
  RUN_TEST(test_valid_flag_change_triggers_publish);
  RUN_TEST(test_button_count_change_triggers_publish);
  RUN_TEST(test_page_count_change_triggers_publish);
  RUN_TEST(test_button_label_change_triggers_publish);
  RUN_TEST(test_button_icon_a_change_triggers_publish);
  RUN_TEST(test_button_mode_change_triggers_publish);
  RUN_TEST(test_button_led_change_triggers_publish);
  RUN_TEST(test_button_led_on_change_triggers_publish);
  RUN_TEST(test_button_blink_phase_change_triggers_publish);
  RUN_TEST(test_button_last_slot_change_triggers_publish);
  RUN_TEST(test_page_type_change_triggers_publish);
  RUN_TEST(test_page_name_change_triggers_publish);
  RUN_TEST(test_page_object_id_change_triggers_publish);
  RUN_TEST(test_page_last_slot_change_triggers_publish);
  RUN_TEST(test_no_publish_after_copy);
  RUN_TEST(test_symmetry_equal);
  RUN_TEST(test_draw_list_without_gen_change_no_publish);
  RUN_TEST(test_freedraw_gen_change_triggers_publish);
  RUN_TEST(test_field_after_draw_list_triggers_publish);
  RUN_TEST(test_panel_reset_keeps_list_and_gen);
  RUN_TEST(test_panel_reset_restores_every_other_field);
  RUN_TEST(test_snap_copy_same_gen_keeps_list);
  RUN_TEST(test_snap_copy_new_gen_copies_list);
  RUN_TEST(test_draw_list_copy_empty_source);
  RUN_TEST(test_draw_list_copy_full_capacity);
  RUN_TEST(test_snap_copy_keep_ui_keeps_no_clu_fields);
  return UNITY_END();
}

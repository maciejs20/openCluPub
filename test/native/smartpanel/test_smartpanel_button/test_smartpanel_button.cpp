// Tests for the PANEL_BUTTON LED state machine and the LED code of the CLU Show methods
// (smartpanel_button.h/cpp): LED blink, solid LEDs, code -> action and CLU LED field (F-79, spec B2).
// The press timing moved to lib/modules/button_timing and is tested in test_button_timing (Z-109).
// Run: bash .claude/skills/openclu-coding/test.sh test_smartpanel_button

#include "smartpanel_button.h"

#include <unity.h>

#include <cstdint>

using smartpanel::ButtonSlot;
using smartpanel::LedExecuteAction;
using smartpanel::LedState;
using smartpanel::apply_led_action;
using smartpanel::apply_show_error;
using smartpanel::apply_show_ok;
using smartpanel::kBlinkDurationMs;
using smartpanel::kBlinkPeriodMs;
using smartpanel::kTimerStepMs;
using smartpanel::clu_led_after_show;
using smartpanel::led_action_for_code;
using smartpanel::led_is_on;
using smartpanel::tick_led;

// Unity test framework: called before each test.
void setUp()
{
}

// Unity test framework: called after each test.
void tearDown()
{
}

// ShowOK starts BlinkOk state with full duration (2 s).
void test_show_ok_starts_blink()
{
  ButtonSlot slot;
  apply_show_ok(slot);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedState::BlinkOk), static_cast<int>(slot.led));
  TEST_ASSERT_EQUAL_UINT32(kBlinkDurationMs, slot.blink_remaining_ms);
  TEST_ASSERT_EQUAL_UINT32(0u, slot.blink_phase_ms);
}

// ShowError starts BlinkError state.
void test_show_error_starts_blink()
{
  ButtonSlot slot;
  apply_show_error(slot);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedState::BlinkError), static_cast<int>(slot.led));
  TEST_ASSERT_EQUAL_UINT32(kBlinkDurationMs, slot.blink_remaining_ms);
}

// LED is visually on in first half of blink period, off in second half.
void test_led_is_on_blink_phases()
{
  ButtonSlot slot;
  apply_show_ok(slot);
  // Phase 0 (start of period): on.
  TEST_ASSERT_TRUE(led_is_on(slot));
  // Advance to halfway point - 1 (still first half).
  slot.blink_phase_ms = kBlinkPeriodMs / 2 - kTimerStepMs;
  TEST_ASSERT_TRUE(led_is_on(slot));
  // At exactly half: second half → off.
  slot.blink_phase_ms = kBlinkPeriodMs / 2;
  TEST_ASSERT_FALSE(led_is_on(slot));
}

// Blink ends after kBlinkDurationMs ticks; LED returns to Off.
void test_blink_ends_after_duration()
{
  ButtonSlot slot;
  apply_show_ok(slot);
  const int ticks = static_cast<int>(kBlinkDurationMs / kTimerStepMs);
  bool ended = false;
  for (int i = 0; i < ticks; ++i)
  {
    ended = tick_led(slot);
  }
  TEST_ASSERT_TRUE(ended);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedState::Off), static_cast<int>(slot.led));
  TEST_ASSERT_EQUAL_UINT32(0u, slot.blink_remaining_ms);
}

// tick_led returns false and changes nothing when no blink is active.
void test_tick_led_no_blink_is_noop()
{
  ButtonSlot slot;
  slot.led = LedState::Green;
  const bool changed = tick_led(slot);
  TEST_ASSERT_FALSE(changed);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedState::Green), static_cast<int>(slot.led));
}

// Green LED (LedSwitchOn) is always on; Red LED (RedLedSwitchOn) is always on.
void test_solid_leds_are_on()
{
  ButtonSlot slot;
  slot.led = LedState::Green;
  TEST_ASSERT_TRUE(led_is_on(slot));
  slot.led = LedState::Red;
  TEST_ASSERT_TRUE(led_is_on(slot));
  slot.led = LedState::Off;
  TEST_ASSERT_FALSE(led_is_on(slot));
}

// ---------------------------------------------------------------------------
// LED code tests (module proto_req18_testkeyboard, spec B2)

// Returns the action of `code` as an int (Unity compares ints).
static int action_of(std::uint8_t code)
{
  return static_cast<int>(led_action_for_code(code));
}

// Codes 0, 1, 2, 4, 16 map to their actions.
void test_led_code_known()
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedExecuteAction::ShowOk), action_of(0));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedExecuteAction::ShowError), action_of(1));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedExecuteAction::LedOn), action_of(2));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedExecuteAction::LedOff), action_of(4));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedExecuteAction::RedOn), action_of(16));
}

// Every other code is ignored by the module.
void test_led_code_ignored()
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedExecuteAction::None), action_of(3));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedExecuteAction::None), action_of(8));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedExecuteAction::None), action_of(17));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedExecuteAction::None), action_of(255));
}

// CLU LED field: 4 at creation, 2 after code 2, 4 after any other code.
void test_clu_led_field()
{
  const ButtonSlot fresh;
  TEST_ASSERT_EQUAL_UINT8(4u, fresh.clu_led);
  TEST_ASSERT_EQUAL_UINT8(2u, clu_led_after_show(2));
  TEST_ASSERT_EQUAL_UINT8(4u, clu_led_after_show(16));
  TEST_ASSERT_EQUAL_UINT8(4u, clu_led_after_show(0));
}

// apply_led_action: ShowOk sets BlinkOk state.
void test_apply_led_action_show_ok()
{
  ButtonSlot slot;
  apply_led_action(slot, LedExecuteAction::ShowOk);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedState::BlinkOk), static_cast<int>(slot.led));
}

// apply_led_action: ShowError sets BlinkError state.
void test_apply_led_action_show_error()
{
  ButtonSlot slot;
  apply_led_action(slot, LedExecuteAction::ShowError);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedState::BlinkError), static_cast<int>(slot.led));
}

// apply_led_action: LedOn sets Green; RedOn sets Red; LedOff sets Off.
void test_apply_led_action_solid_and_off()
{
  ButtonSlot slot;
  apply_led_action(slot, LedExecuteAction::LedOn);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedState::Green), static_cast<int>(slot.led));
  apply_led_action(slot, LedExecuteAction::RedOn);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedState::Red), static_cast<int>(slot.led));
  apply_led_action(slot, LedExecuteAction::LedOff);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedState::Off), static_cast<int>(slot.led));
}

// apply_led_action: None does not change LED state.
void test_apply_led_action_none_is_noop()
{
  ButtonSlot slot;
  apply_led_action(slot, LedExecuteAction::LedOn);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedState::Green), static_cast<int>(slot.led));
  apply_led_action(slot, LedExecuteAction::None);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LedState::Green), static_cast<int>(slot.led));
}

// Entry point.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_show_ok_starts_blink);
  RUN_TEST(test_show_error_starts_blink);
  RUN_TEST(test_led_is_on_blink_phases);
  RUN_TEST(test_blink_ends_after_duration);
  RUN_TEST(test_tick_led_no_blink_is_noop);
  RUN_TEST(test_solid_leds_are_on);
  RUN_TEST(test_led_code_known);
  RUN_TEST(test_led_code_ignored);
  RUN_TEST(test_clu_led_field);
  RUN_TEST(test_apply_led_action_show_ok);
  RUN_TEST(test_apply_led_action_show_error);
  RUN_TEST(test_apply_led_action_solid_and_off);
  RUN_TEST(test_apply_led_action_none_is_noop);
  return UNITY_END();
}

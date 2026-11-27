// Native unit tests for the smartpanel_ui library.
// Tests touch classification (tap vs swipe), button number resolution (Buttons and Thermostats pages),
// LED color resolution, the touch state machine, and press feedback.
//
// display_on removed from classify_touch() and handle_pressed() (operator 2026-10-12, Z-138).
// Run: bash .claude/skills/openclu-coding/test.sh test_smartpanel_ui

#include <unity.h>
#include <cstring>
#include "smartpanel_ui.h"

void setUp() {}
void tearDown() {}

// Verifies gesture swipe detection in all four cardinal directions (display_on removed, Z-138).
void test_classify_touch_gestures()
{
  using smartpanel::GestureDir;
  using smartpanel_ui::TouchActionKind;

  // Swipe Right
  smartpanel_ui::TouchClassification c = smartpanel_ui::classify_touch(100, 100, 200, 100, 80, 800, 480);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchActionKind::Gesture), static_cast<int>(c.kind));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureDir::Right), static_cast<int>(c.gesture_dir));

  // Swipe Left
  c = smartpanel_ui::classify_touch(200, 100, 100, 100, 80, 800, 480);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchActionKind::Gesture), static_cast<int>(c.kind));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureDir::Left), static_cast<int>(c.gesture_dir));

  // Swipe Down
  c = smartpanel_ui::classify_touch(100, 100, 100, 200, 80, 800, 480);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchActionKind::Gesture), static_cast<int>(c.kind));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureDir::Down), static_cast<int>(c.gesture_dir));

  // Swipe Up
  c = smartpanel_ui::classify_touch(100, 200, 100, 100, 80, 800, 480);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchActionKind::Gesture), static_cast<int>(c.kind));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(GestureDir::Up), static_cast<int>(c.gesture_dir));
}

// Verifies that taps are mapped to the four button quadrants (display_on removed, Z-138).
void test_classify_touch_buttons()
{
  using smartpanel_ui::TouchActionKind;

  // Top-Left (0)
  smartpanel_ui::TouchClassification c = smartpanel_ui::classify_touch(100, 100, 110, 105, 80, 800, 480);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchActionKind::Button), static_cast<int>(c.kind));
  TEST_ASSERT_EQUAL_INT(0, c.field_index);

  // Top-Right (1)
  c = smartpanel_ui::classify_touch(500, 100, 505, 102, 80, 800, 480);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchActionKind::Button), static_cast<int>(c.kind));
  TEST_ASSERT_EQUAL_INT(1, c.field_index);

  // Bottom-Left (2)
  c = smartpanel_ui::classify_touch(100, 300, 102, 305, 80, 800, 480);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchActionKind::Button), static_cast<int>(c.kind));
  TEST_ASSERT_EQUAL_INT(2, c.field_index);

  // Bottom-Right (3)
  c = smartpanel_ui::classify_touch(500, 300, 505, 305, 80, 800, 480);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchActionKind::Button), static_cast<int>(c.kind));
  TEST_ASSERT_EQUAL_INT(3, c.field_index);
}

// Verifies button number resolution from page object_id strings.
void test_resolve_button_nr()
{
  smartpanel::PanelPageSnap page;
  std::strcpy(page.object_id[0], "1");
  std::strcpy(page.object_id[1], "16");
  std::strcpy(page.object_id[2], "invalid");
  std::strcpy(page.object_id[3], "");

  TEST_ASSERT_EQUAL_UINT8(1, smartpanel_ui::resolve_button_nr(page, 0));
  TEST_ASSERT_EQUAL_UINT8(16, smartpanel_ui::resolve_button_nr(page, 1));
  TEST_ASSERT_EQUAL_UINT8(0, smartpanel_ui::resolve_button_nr(page, 2));
  TEST_ASSERT_EQUAL_UINT8(0, smartpanel_ui::resolve_button_nr(page, 3));
  TEST_ASSERT_EQUAL_UINT8(0, smartpanel_ui::resolve_button_nr(page, -1));
  TEST_ASSERT_EQUAL_UINT8(0, smartpanel_ui::resolve_button_nr(page, 4));
}

// Verifies that resolve_thermostat_button_nr maps field indices to virtual buttons 101..104.
// Field 0 (top-left) = 101, field 1 (top-right) = 102, field 2 (bottom-left) = 103,
// field 3 (bottom-right) = 104; out-of-range returns 0.
void test_resolve_thermostat_button_nr()
{
  TEST_ASSERT_EQUAL_UINT8(101, smartpanel_ui::resolve_thermostat_button_nr(0));
  TEST_ASSERT_EQUAL_UINT8(102, smartpanel_ui::resolve_thermostat_button_nr(1));
  TEST_ASSERT_EQUAL_UINT8(103, smartpanel_ui::resolve_thermostat_button_nr(2));
  TEST_ASSERT_EQUAL_UINT8(104, smartpanel_ui::resolve_thermostat_button_nr(3));
  TEST_ASSERT_EQUAL_UINT8(0, smartpanel_ui::resolve_thermostat_button_nr(-1));
  TEST_ASSERT_EQUAL_UINT8(0, smartpanel_ui::resolve_thermostat_button_nr(4));
}



// Key LEDs of the module model: one skin colour per pin state, off for an unknown state.
void test_quarter_led_color()
{
  const smartpanel_skins::SkinSpec *skin = smartpanel_skins::skin_for_id("leather");
  TEST_ASSERT_NOT_NULL(skin);
  TEST_ASSERT_EQUAL_HEX32(skin->led_off, smartpanel_ui::quarter_led_color(0, *skin));
  TEST_ASSERT_EQUAL_HEX32(skin->led_location, smartpanel_ui::quarter_led_color(1, *skin));
  TEST_ASSERT_EQUAL_HEX32(skin->led_red, smartpanel_ui::quarter_led_color(2, *skin));
  TEST_ASSERT_EQUAL_HEX32(skin->led_green, smartpanel_ui::quarter_led_color(3, *skin));
  TEST_ASSERT_EQUAL_HEX32(skin->led_off, smartpanel_ui::quarter_led_color(4, *skin));
}

// Verifies LED color selection for different LED states and location light modes.
void test_resolve_led_color()
{
  const smartpanel_skins::SkinSpec *skin = smartpanel_skins::skin_for_id("leather");
  TEST_ASSERT_NOT_NULL(skin);

  smartpanel::PanelButtonSnap btn;
  btn.mode = 0; // mono
  btn.led = smartpanel::PanelLed::Green;
  btn.led_on = true;
  TEST_ASSERT_EQUAL_HEX32(skin->led_green, smartpanel_ui::resolve_led_color(btn, true, 0, *skin));

  btn.led_on = false;
  // ButtonsLEDMode = 0 -> skin.led_off
  TEST_ASSERT_EQUAL_HEX32(skin->led_off, smartpanel_ui::resolve_led_color(btn, true, 0, *skin));
  // ButtonsLEDMode = 1 -> skin.led_location
  TEST_ASSERT_EQUAL_HEX32(skin->led_location, smartpanel_ui::resolve_led_color(btn, false, 1, *skin));
  // ButtonsLEDMode = 2, active -> skin.led_location
  TEST_ASSERT_EQUAL_HEX32(skin->led_location, smartpanel_ui::resolve_led_color(btn, true, 2, *skin));
  // ButtonsLEDMode = 2, inactive -> skin.led_off
  TEST_ASSERT_EQUAL_HEX32(skin->led_off, smartpanel_ui::resolve_led_color(btn, false, 2, *skin));

  // Mode 2 (locked) button under ButtonsLEDMode = 2, active -> skin.led_off (locked = off)
  btn.mode = 2; // locked
  TEST_ASSERT_EQUAL_HEX32(skin->led_off, smartpanel_ui::resolve_led_color(btn, true, 2, *skin));

  // Red LED
  btn.mode = 0;
  btn.led = smartpanel::PanelLed::Red;
  btn.led_on = true;
  TEST_ASSERT_EQUAL_HEX32(skin->led_red, smartpanel_ui::resolve_led_color(btn, true, 0, *skin));

  // Off LED
  btn.led = smartpanel::PanelLed::Off;
  btn.led_on = false;
  TEST_ASSERT_EQUAL_HEX32(skin->led_off, smartpanel_ui::resolve_led_color(btn, true, 0, *skin));
  TEST_ASSERT_EQUAL_HEX32(skin->led_location, smartpanel_ui::resolve_led_color(btn, true, 1, *skin));
}

// A release without a touch in progress posts nothing and leaves the machine idle.
void test_release_without_touch()
{
  smartpanel_ui::TouchStateMachine sm;
  const smartpanel_ui::TouchStateMachine::Output out = sm.handle_released(100, 100, 1000, 80, 16);
  TEST_ASSERT_FALSE(out.send_touch_presence);
  TEST_ASSERT_FALSE(out.send_press);
  TEST_ASSERT_FALSE(out.send_release);
  TEST_ASSERT_FALSE(out.send_gesture);
  TEST_ASSERT_EQUAL_UINT8(0, out.button_nr);
  TEST_ASSERT_EQUAL_INT(-1, out.flash_field);
  TEST_ASSERT_FALSE(sm.is_touch_active());
}

// Abandon after a decided press: release of that button, no flash, idle; a second abandon gives nothing (R09-06).
void test_abandon_decided_press()
{
  smartpanel_ui::TouchStateMachine sm;
  sm.handle_pressed(100, 100, 1000, 5, 2);
  TEST_ASSERT_TRUE(sm.handle_pressing(100, 100, 1300, 80, 250, 16).send_press);
  smartpanel_ui::TouchStateMachine::Output out = sm.abandon();
  TEST_ASSERT_TRUE(out.send_release);
  TEST_ASSERT_EQUAL_UINT8(5, out.button_nr);
  TEST_ASSERT_FALSE(out.send_press);
  TEST_ASSERT_FALSE(out.send_gesture);
  TEST_ASSERT_EQUAL_INT(-1, out.flash_field);
  TEST_ASSERT_FALSE(sm.is_touch_active());
  TEST_ASSERT_FALSE(sm.is_press_posted());
  out = sm.abandon();
  TEST_ASSERT_FALSE(out.send_release);
  TEST_ASSERT_EQUAL_UINT8(0, out.button_nr);
}

// Abandon of a touch not decided yet posts nothing and leaves the machine idle.
void test_abandon_undecided_touch()
{
  smartpanel_ui::TouchStateMachine sm;
  sm.handle_pressed(100, 100, 1000, 5);
  sm.handle_pressing(100, 100, 1100, 80, 250, 16);
  const smartpanel_ui::TouchStateMachine::Output out = sm.abandon();
  TEST_ASSERT_FALSE(out.send_release);
  TEST_ASSERT_FALSE(out.send_press);
  TEST_ASSERT_FALSE(sm.is_touch_active());
}

// Abandon of a swipe posts nothing (no gesture, no release).
void test_abandon_swipe()
{
  smartpanel_ui::TouchStateMachine sm;
  sm.handle_pressed(100, 100, 1000, 5);
  sm.handle_pressing(200, 100, 1100, 80, 250, 16);
  TEST_ASSERT_TRUE(sm.is_swipe_detected());
  const smartpanel_ui::TouchStateMachine::Output out = sm.abandon();
  TEST_ASSERT_FALSE(out.send_release);
  TEST_ASSERT_FALSE(out.send_gesture);
  TEST_ASSERT_FALSE(sm.is_swipe_detected());
}

// Abandon when idle posts nothing.
void test_abandon_idle()
{
  smartpanel_ui::TouchStateMachine sm;
  const smartpanel_ui::TouchStateMachine::Output out = sm.abandon();
  TEST_ASSERT_FALSE(out.send_release);
  TEST_ASSERT_FALSE(out.send_press);
  TEST_ASSERT_FALSE(out.send_gesture);
}

// Verifies the TouchStateMachine decision states (Z-127; display_on removed, Z-138).
void test_touch_state_machine()
{
  smartpanel_ui::TouchStateMachine sm;

  // 1. Tap: press and release before decision time (no swipe)
  {
    sm.reset();
    // display_on removed: handle_pressed takes no display_on (Z-138).
    smartpanel_ui::TouchStateMachine::Output out = sm.handle_pressed(100, 100, 1000, 5);
    TEST_ASSERT_TRUE(out.send_touch_presence);
    TEST_ASSERT_FALSE(out.send_press);
    TEST_ASSERT_FALSE(out.send_release);
    TEST_ASSERT_FALSE(out.send_gesture);
    TEST_ASSERT_TRUE(sm.is_touch_active());

    out = sm.handle_pressing(105, 102, 1100, 80, 250, 16);
    TEST_ASSERT_FALSE(out.send_press);
    TEST_ASSERT_FALSE(sm.is_swipe_detected());

    out = sm.handle_released(105, 102, 1150, 80, 16);
    TEST_ASSERT_TRUE(out.send_press);
    TEST_ASSERT_TRUE(out.send_release);
    TEST_ASSERT_EQUAL_UINT8(5, out.button_nr);
    TEST_ASSERT_FALSE(out.send_gesture);
    TEST_ASSERT_FALSE(sm.is_touch_active());
  }

  // 2. Hold: hold down until decision time passes, then release
  {
    sm.reset();
    smartpanel_ui::TouchStateMachine::Output out = sm.handle_pressed(100, 100, 1000, 5);
    TEST_ASSERT_TRUE(out.send_touch_presence);

    // Decision time is 250 ms. At 1300 ms, 300 ms has passed.
    out = sm.handle_pressing(105, 102, 1300, 80, 250, 16);
    TEST_ASSERT_TRUE(out.send_press);
    TEST_ASSERT_EQUAL_UINT8(5, out.button_nr);
    TEST_ASSERT_TRUE(sm.is_press_posted());

    // Further pressing does not send press again
    out = sm.handle_pressing(105, 102, 1400, 80, 250, 16);
    TEST_ASSERT_FALSE(out.send_press);

    out = sm.handle_released(105, 102, 1500, 80, 16);
    TEST_ASSERT_FALSE(out.send_press);
    TEST_ASSERT_TRUE(out.send_release);
    TEST_ASSERT_EQUAL_UINT8(5, out.button_nr);
  }

  // 3. Swipe before decision time: swipe is detected, so no press/release is sent
  {
    sm.reset();
    smartpanel_ui::TouchStateMachine::Output out = sm.handle_pressed(100, 100, 1000, 5);
    TEST_ASSERT_TRUE(out.send_touch_presence);

    // Travel along X axis is 90px (exceeds 80px swipe threshold) at 1100 ms (before 250 ms decision)
    out = sm.handle_pressing(190, 100, 1100, 80, 250, 16);
    TEST_ASSERT_FALSE(out.send_press);
    TEST_ASSERT_TRUE(sm.is_swipe_detected());
    TEST_ASSERT_FALSE(sm.is_press_posted());

    out = sm.handle_released(200, 100, 1150, 80, 16);
    TEST_ASSERT_FALSE(out.send_press);
    TEST_ASSERT_FALSE(out.send_release);
    TEST_ASSERT_TRUE(out.send_gesture);
    TEST_ASSERT_EQUAL_INT(
        static_cast<int>(smartpanel::GestureDir::Right),
        static_cast<int>(out.gesture_dir));
  }

  // 4. Swipe after decision time: once pressed, release on touch-up even if finger moved
  {
    sm.reset();
    smartpanel_ui::TouchStateMachine::Output out = sm.handle_pressed(100, 100, 1000, 5);
    TEST_ASSERT_TRUE(out.send_touch_presence);

    // Passes decision time first
    out = sm.handle_pressing(100, 100, 1300, 80, 250, 16);
    TEST_ASSERT_TRUE(out.send_press);
    TEST_ASSERT_TRUE(sm.is_press_posted());

    // Exceeds swipe threshold after decision time -> should NOT register as a swipe, keeping press
    out = sm.handle_pressing(200, 100, 1350, 80, 250, 16);
    TEST_ASSERT_FALSE(sm.is_swipe_detected());

    out = sm.handle_released(200, 100, 1400, 80, 16);
    TEST_ASSERT_FALSE(out.send_press);
    TEST_ASSERT_TRUE(out.send_release);
    TEST_ASSERT_EQUAL_UINT8(5, out.button_nr);
    TEST_ASSERT_FALSE(out.send_gesture);
  }
}

// Slop of the tests: 16 px, swipe threshold 80 px, decision 250 ms (the cfg values of the board).
constexpr int kTestSlop = 16;
constexpr int kTestSwipe = 80;
constexpr std::uint32_t kTestDecision = 250u;

// A slow swipe of 100 px over 400 ms passes the 250 ms decision without a press and ends as a gesture.
void test_touch_slow_swipe_is_gesture_without_press()
{
  smartpanel_ui::TouchStateMachine sm;
  sm.handle_pressed(100, 100, 1000, 5, 0);
  for (int step = 1; step <= 8; ++step)
  {
    const smartpanel_ui::TouchStateMachine::Output out =
        sm.handle_pressing(100 + step * 12, 100, 1000u + static_cast<std::uint32_t>(step) * 50u, kTestSwipe,
                           kTestDecision, kTestSlop);
    TEST_ASSERT_FALSE(out.send_press);
    TEST_ASSERT_EQUAL_INT(-1, sm.held_led_field());
  }
  const smartpanel_ui::TouchStateMachine::Output out = sm.handle_released(200, 100, 1400, kTestSwipe, kTestSlop);
  TEST_ASSERT_FALSE(out.send_press);
  TEST_ASSERT_FALSE(out.send_release);
  TEST_ASSERT_TRUE(out.send_gesture);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(smartpanel::GestureDir::Right),
                        static_cast<int>(out.gesture_dir));
  TEST_ASSERT_EQUAL_INT(-1, out.flash_field);
}

// A finger wobbling up to the slop (16 px, equal counts as within) held 300 ms is a press at 250 ms.
void test_touch_wobble_within_slop_is_press_at_decision()
{
  smartpanel_ui::TouchStateMachine sm;
  sm.handle_pressed(100, 100, 1000, 5, 2);
  smartpanel_ui::TouchStateMachine::Output out = sm.handle_pressing(116, 100, 1100, kTestSwipe, kTestDecision,
                                                                    kTestSlop);
  TEST_ASSERT_FALSE(out.send_press);
  out = sm.handle_pressing(100, 84, 1249, kTestSwipe, kTestDecision, kTestSlop);
  TEST_ASSERT_FALSE(out.send_press);
  TEST_ASSERT_EQUAL_INT(-1, sm.held_led_field());
  out = sm.handle_pressing(110, 110, 1250, kTestSwipe, kTestDecision, kTestSlop);
  TEST_ASSERT_TRUE(out.send_press);
  TEST_ASSERT_EQUAL_UINT8(5, out.button_nr);
  TEST_ASSERT_EQUAL_INT(2, sm.held_led_field());
  out = sm.handle_released(110, 110, 1300, kTestSwipe, kTestSlop);
  TEST_ASSERT_TRUE(out.send_release);
  TEST_ASSERT_FALSE(out.send_press);
  TEST_ASSERT_EQUAL_INT(2, out.flash_field);
  TEST_ASSERT_EQUAL_INT(-1, sm.held_led_field());
}

// A move of 17 px (one above the slop) before the decision ends the tap: no press at 250 ms even when the finger
// comes back.
void test_touch_move_above_slop_never_press()
{
  smartpanel_ui::TouchStateMachine sm;
  sm.handle_pressed(100, 100, 1000, 5, 1);
  smartpanel_ui::TouchStateMachine::Output out = sm.handle_pressing(117, 100, 1050, kTestSwipe, kTestDecision,
                                                                    kTestSlop);
  TEST_ASSERT_FALSE(out.send_press);
  out = sm.handle_pressing(100, 100, 1300, kTestSwipe, kTestDecision, kTestSlop);
  TEST_ASSERT_FALSE(out.send_press);
  TEST_ASSERT_EQUAL_INT(-1, sm.held_led_field());
  out = sm.handle_released(100, 100, 1350, kTestSwipe, kTestSlop);
  TEST_ASSERT_FALSE(out.send_press);
  TEST_ASSERT_FALSE(out.send_release);
  TEST_ASSERT_FALSE(out.send_gesture);
  TEST_ASSERT_EQUAL_INT(-1, out.flash_field);
}

// Move 40 px and release (above the slop, below the swipe threshold): nothing at all.
void test_touch_move_40px_release_nothing()
{
  smartpanel_ui::TouchStateMachine sm;
  sm.handle_pressed(100, 100, 1000, 5, 0);
  smartpanel_ui::TouchStateMachine::Output out = sm.handle_pressing(140, 100, 1100, kTestSwipe, kTestDecision,
                                                                    kTestSlop);
  TEST_ASSERT_FALSE(out.send_press);
  out = sm.handle_released(140, 100, 1150, kTestSwipe, kTestSlop);
  TEST_ASSERT_FALSE(out.send_press);
  TEST_ASSERT_FALSE(out.send_release);
  TEST_ASSERT_FALSE(out.send_gesture);
  // Without any pressing event the release point alone decides too: 40 px is nothing, 80 px a gesture.
  sm.handle_pressed(100, 100, 2000, 5, 0);
  out = sm.handle_released(100, 140, 2050, kTestSwipe, kTestSlop);
  TEST_ASSERT_FALSE(out.send_press);
  TEST_ASSERT_FALSE(out.send_gesture);
  sm.handle_pressed(100, 100, 3000, 5, 0);
  out = sm.handle_released(100, 180, 3050, kTestSwipe, kTestSlop);
  TEST_ASSERT_FALSE(out.send_press);
  TEST_ASSERT_TRUE(out.send_gesture);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(smartpanel::GestureDir::Down),
                        static_cast<int>(out.gesture_dir));
}

// The LED field is -1 from the touch-down until the press is decided; a quick tap names it only at the release,
// and a field of -1 (no button, cleaning) never lights.
void test_touch_led_only_after_decision()
{
  smartpanel_ui::TouchStateMachine sm;
  sm.handle_pressed(100, 100, 1000, 5, 3);
  TEST_ASSERT_EQUAL_INT(-1, sm.held_led_field());
  sm.handle_pressing(101, 100, 1100, kTestSwipe, kTestDecision, kTestSlop);
  TEST_ASSERT_EQUAL_INT(-1, sm.held_led_field());
  smartpanel_ui::TouchStateMachine::Output out = sm.handle_released(101, 100, 1150, kTestSwipe, kTestSlop);
  TEST_ASSERT_TRUE(out.send_press);
  TEST_ASSERT_EQUAL_INT(3, out.flash_field);

  sm.handle_pressed(100, 100, 2000, 0, -1);
  sm.handle_pressing(100, 100, 2300, kTestSwipe, kTestDecision, kTestSlop);
  TEST_ASSERT_EQUAL_INT(-1, sm.held_led_field());
  out = sm.handle_released(100, 100, 2400, kTestSwipe, kTestSlop);
  TEST_ASSERT_EQUAL_INT(-1, out.flash_field);
}

// FreeDraw timeout screen: only with the link lost and an open window, from its end on (1 ms before: not yet),
// wrap-safe across the 32-bit millis() overflow.
void test_freedraw_no_clu_screen_timing()
{
  TEST_ASSERT_FALSE(smartpanel_ui::freedraw_no_clu_screen(true, true, 3000u, 2999u));
  TEST_ASSERT_TRUE(smartpanel_ui::freedraw_no_clu_screen(true, true, 3000u, 3000u));
  TEST_ASSERT_TRUE(smartpanel_ui::freedraw_no_clu_screen(true, true, 3000u, 3001u));
  TEST_ASSERT_FALSE(smartpanel_ui::freedraw_no_clu_screen(false, true, 3000u, 5000u));
  TEST_ASSERT_FALSE(smartpanel_ui::freedraw_no_clu_screen(true, false, 3000u, 5000u));
  TEST_ASSERT_FALSE(smartpanel_ui::freedraw_no_clu_screen(true, true, 0xFFFFFF00u, 0xFFFFFEFFu));
  TEST_ASSERT_TRUE(smartpanel_ui::freedraw_no_clu_screen(true, true, 0xFFFFFF00u, 0x10u));
}

// Blink of the crossed "CLU": on in [0, 1000) ms, off in [1000, 2000), on again from 2000 ms.
void test_no_clu_blink_phase()
{
  TEST_ASSERT_TRUE(smartpanel_ui::no_clu_blink_on(0u));
  TEST_ASSERT_TRUE(smartpanel_ui::no_clu_blink_on(999u));
  TEST_ASSERT_FALSE(smartpanel_ui::no_clu_blink_on(1000u));
  TEST_ASSERT_FALSE(smartpanel_ui::no_clu_blink_on(1999u));
  TEST_ASSERT_TRUE(smartpanel_ui::no_clu_blink_on(2000u));
}

// Verifies show_no_clu_sign pure function logic (Z-136).
void test_show_no_clu_sign()
{
  // Running=false -> always shows no-CLU sign
  TEST_ASSERT_TRUE(smartpanel_ui::show_no_clu_sign(false, false));
  TEST_ASSERT_TRUE(smartpanel_ui::show_no_clu_sign(false, true));

  // Running=true, Lua not loaded -> shows no-CLU sign
  TEST_ASSERT_TRUE(smartpanel_ui::show_no_clu_sign(true, false));

  // Running=true, Lua loaded -> does NOT show no-CLU sign
  TEST_ASSERT_FALSE(smartpanel_ui::show_no_clu_sign(true, true));
}

// Verifies named virtual button constants match quadrant mappings.
void test_thermostat_virtual_button_constants()
{
  TEST_ASSERT_EQUAL_UINT8(101u, smartpanel_ui::kThermostatButtonMode);
  TEST_ASSERT_EQUAL_UINT8(102u, smartpanel_ui::kThermostatButtonArrow);
  TEST_ASSERT_EQUAL_UINT8(103u, smartpanel_ui::kThermostatButtonMinus);
  TEST_ASSERT_EQUAL_UINT8(104u, smartpanel_ui::kThermostatButtonPlus);

  TEST_ASSERT_EQUAL_UINT8(smartpanel_ui::kThermostatButtonMode,
                          smartpanel_ui::resolve_thermostat_button_nr(0));
  TEST_ASSERT_EQUAL_UINT8(smartpanel_ui::kThermostatButtonArrow,
                          smartpanel_ui::resolve_thermostat_button_nr(1));
  TEST_ASSERT_EQUAL_UINT8(smartpanel_ui::kThermostatButtonMinus,
                          smartpanel_ui::resolve_thermostat_button_nr(2));
  TEST_ASSERT_EQUAL_UINT8(smartpanel_ui::kThermostatButtonPlus,
                          smartpanel_ui::resolve_thermostat_button_nr(3));
}

// Nominal 800x480 screen with the 396x204 OLED frame: values from the photo percentages, valid (Z-137).
void test_geometry_nominal_valid()
{
  const smartpanel_ui::Geometry g = smartpanel_ui::make_geometry(800, 480, 396, 204);
  TEST_ASSERT_TRUE(smartpanel_ui::geometry_valid(g));
  TEST_ASSERT_EQUAL_INT(10, g.led_h);       // 800 * 4 % / 3
  TEST_ASSERT_EQUAL_INT(30, g.led_w);       // 3:1
  TEST_ASSERT_EQUAL_INT(204, g.led_top_y);  // 85 % of 240
  TEST_ASSERT_EQUAL_INT(448, g.led_bot_y);  // 240 + 87 % of 240
  TEST_ASSERT_EQUAL_INT(202, g.sep_left_w); // gap lines meet the OLED frame
  TEST_ASSERT_EQUAL_INT(598, g.sep_right_x);
  TEST_ASSERT_EQUAL_INT(138, g.sep_top_h);
  TEST_ASSERT_EQUAL_INT(342, g.sep_bot_y);
}

// Each broken invariant is rejected: LED ratio, LED outside its field (y and x), gap line off the frame.
void test_geometry_invalid_cases()
{
  const smartpanel_ui::Geometry ok = smartpanel_ui::make_geometry(800, 480, 396, 204);
  smartpanel_ui::Geometry g = ok;
  g.led_w = 20; // 2:1
  TEST_ASSERT_FALSE(smartpanel_ui::geometry_valid(g));
  g = ok;
  g.led_top_y = 235; // bottom edge 245 crosses the middle line
  TEST_ASSERT_FALSE(smartpanel_ui::geometry_valid(g));
  g = ok;
  g.led_bot_y = 475; // bottom edge 485 below the screen
  TEST_ASSERT_FALSE(smartpanel_ui::geometry_valid(g));
  g = ok;
  g.led_side_margin = 380; // right edge 410 in the neighbouring field
  TEST_ASSERT_FALSE(smartpanel_ui::geometry_valid(g));
  g = ok;
  g.sep_left_w = 200; // gap line stops short of the OLED frame
  TEST_ASSERT_FALSE(smartpanel_ui::geometry_valid(g));
  g = ok;
  g.sep_bot_y = 340;
  TEST_ASSERT_FALSE(smartpanel_ui::geometry_valid(g));
}

// Asserts one separator band: position, size, role and orientation.
static void assert_band(const smartpanel_ui::SepBand &b, int x, int y, int w, int h, smartpanel_ui::SepBandKind kind,
                        bool vertical)
{
  TEST_ASSERT_EQUAL_INT(x, b.x);
  TEST_ASSERT_EQUAL_INT(y, b.y);
  TEST_ASSERT_EQUAL_INT(w, b.w);
  TEST_ASSERT_EQUAL_INT(h, b.h);
  TEST_ASSERT_TRUE(kind == b.kind);
  TEST_ASSERT_EQUAL(vertical, b.vertical);
}

// Nominal 800x480 / 396x204 frame, 2 px line, 3 px shade: line centred at 239..240 / 399..400, each shade band
// 4 px (3 visible + the transparent gradient end) directly against the line, segments end at the OLED frame.
void test_separator_bands_nominal()
{
  using K = smartpanel_ui::SepBandKind;
  const smartpanel_ui::Geometry g = smartpanel_ui::make_geometry(800, 480, 396, 204);
  smartpanel_ui::SepBand b[smartpanel_ui::kSepBandCount];
  smartpanel_ui::separator_bands(g, 2, 3, b);
  // Left horizontal segment.
  assert_band(b[0], 0, 239, 202, 2, K::Line, false);
  assert_band(b[1], 0, 235, 202, 4, K::ShadeBefore, false);
  assert_band(b[2], 0, 241, 202, 4, K::ShadeAfter, false);
  // Right horizontal segment.
  assert_band(b[3], 598, 239, 202, 2, K::Line, false);
  assert_band(b[4], 598, 235, 202, 4, K::ShadeBefore, false);
  assert_band(b[5], 598, 241, 202, 4, K::ShadeAfter, false);
  // Top vertical segment.
  assert_band(b[6], 399, 0, 2, 138, K::Line, true);
  assert_band(b[7], 395, 0, 4, 138, K::ShadeBefore, true);
  assert_band(b[8], 401, 0, 4, 138, K::ShadeAfter, true);
  // Bottom vertical segment.
  assert_band(b[9], 399, 342, 2, 138, K::Line, true);
  assert_band(b[10], 395, 342, 4, 138, K::ShadeBefore, true);
  assert_band(b[11], 401, 342, 4, 138, K::ShadeAfter, true);
}

// A 1 px line without shade keeps the line of Z-130 (y 240, x 400) and gives empty shade bands.
void test_separator_bands_one_px_no_shade()
{
  const smartpanel_ui::Geometry g = smartpanel_ui::make_geometry(800, 480, 396, 204);
  smartpanel_ui::SepBand b[smartpanel_ui::kSepBandCount];
  smartpanel_ui::separator_bands(g, 1, 0, b);
  TEST_ASSERT_EQUAL_INT(240, b[0].y);
  TEST_ASSERT_EQUAL_INT(1, b[0].h);
  TEST_ASSERT_EQUAL_INT(400, b[6].x);
  TEST_ASSERT_EQUAL_INT(1, b[6].w);
  for (int seg = 0; seg < 4; ++seg)
  {
    const smartpanel_ui::SepBand &before = b[seg * smartpanel_ui::kSepBandsPerSegment + 1];
    const smartpanel_ui::SepBand &after = b[seg * smartpanel_ui::kSepBandsPerSegment + 2];
    TEST_ASSERT_EQUAL_INT(0, before.vertical ? before.w : before.h);
    TEST_ASSERT_EQUAL_INT(0, after.vertical ? after.w : after.h);
  }
}

// The widest separator of the skin table (line + both shades) stays clear of every LED and of the OLED frame.
void test_separator_bands_clear_of_leds_and_frame()
{
  const smartpanel_ui::Geometry g = smartpanel_ui::make_geometry(800, 480, 396, 204);
  smartpanel_ui::SepBand b[smartpanel_ui::kSepBandCount];
  smartpanel_ui::separator_bands(g, 2, 3, b);
  const int leds[4][2] = { { g.led_side_margin, g.led_top_y },
                           { g.screen_w - g.led_side_margin - g.led_w, g.led_top_y },
                           { g.led_side_margin, g.led_bot_y },
                           { g.screen_w - g.led_side_margin - g.led_w, g.led_bot_y } };
  const int frame_x = g.sep_left_w;
  const int frame_y = g.sep_top_h;
  for (const smartpanel_ui::SepBand &band : b)
  {
    for (const auto &led : leds)
    {
      const bool apart = band.x + band.w <= led[0] || led[0] + g.led_w <= band.x || band.y + band.h <= led[1] ||
                         led[1] + g.led_h <= band.y;
      TEST_ASSERT_TRUE(apart);
    }
    const bool outside_frame = band.x + band.w <= frame_x || frame_x + g.oled_frame_w <= band.x ||
                               band.y + band.h <= frame_y || frame_y + g.oled_frame_h <= band.y;
    TEST_ASSERT_TRUE(outside_frame);
  }
}

// field_index_at(): quadrant boundaries, and classify_touch() reports the same index.
void test_field_index_at_boundaries()
{
  TEST_ASSERT_EQUAL_INT(0, smartpanel_ui::field_index_at(399, 239, 800, 480));
  TEST_ASSERT_EQUAL_INT(1, smartpanel_ui::field_index_at(400, 239, 800, 480));
  TEST_ASSERT_EQUAL_INT(2, smartpanel_ui::field_index_at(399, 240, 800, 480));
  TEST_ASSERT_EQUAL_INT(3, smartpanel_ui::field_index_at(400, 240, 800, 480));
  // display_on removed from classify_touch (Z-138).
  const smartpanel_ui::TouchClassification tc =
      smartpanel_ui::classify_touch(600, 300, 600, 300, 50, 800, 480);
  TEST_ASSERT_EQUAL_INT(3, tc.field_index);
}

// FeedbackWindow: open inside the window, closed after it, and stays closed.
void test_feedback_window_open_then_closed()
{
  smartpanel_ui::FeedbackWindow w;
  w.start(1000u, 150u);
  TEST_ASSERT_TRUE(w.active(1000u));
  TEST_ASSERT_TRUE(w.active(1149u));
  TEST_ASSERT_FALSE(w.active(1150u));
  TEST_ASSERT_FALSE(w.active(1100u)); // closed for good, no reopening
}

// FeedbackWindow: a window that was never started is closed at any time, also after millis()
// passes 2^31 (a bare "until = 0" deadline would read as open there).
void test_feedback_window_unset_stays_closed()
{
  smartpanel_ui::FeedbackWindow w;
  TEST_ASSERT_FALSE(w.active(0u));
  TEST_ASSERT_FALSE(w.active(0x80000001u));
  TEST_ASSERT_FALSE(w.active(0xFFFFFFF0u));
  w.start(5u, 150u);
  w.reset();
  TEST_ASSERT_FALSE(w.active(10u));
}

// FeedbackWindow: a window that spans the millis() wrap stays open until its end.
void test_feedback_window_across_wrap()
{
  smartpanel_ui::FeedbackWindow w;
  w.start(0xFFFFFFF0u, 150u); // ends at 134 after the wrap
  TEST_ASSERT_TRUE(w.active(0xFFFFFFFFu));
  TEST_ASSERT_TRUE(w.active(50u));
  TEST_ASSERT_FALSE(w.active(134u));
}

// Press flash colour: led_press while the flash is active, the resolved colour otherwise.
void test_press_flash_colour()
{
  const smartpanel_skins::SkinSpec *skin = smartpanel_skins::skin_for_id("leather");
  TEST_ASSERT_NOT_NULL(skin);
  TEST_ASSERT_EQUAL_HEX32(skin->led_press,
                          smartpanel_ui::resolve_led_color_with_flash(skin->led_red, true, *skin));
  TEST_ASSERT_EQUAL_HEX32(skin->led_red,
                          smartpanel_ui::resolve_led_color_with_flash(skin->led_red, false, *skin));
}

// Press LED rule (Z-139): bright while its field is held, or while its after-release window is open;
// other fields and a released field without a window are not lit.
void test_press_led_on_rule()
{
  TEST_ASSERT_TRUE(smartpanel_ui::press_led_on(2, 2, false));   // held
  TEST_ASSERT_FALSE(smartpanel_ui::press_led_on(1, 2, false));  // another field held
  TEST_ASSERT_TRUE(smartpanel_ui::press_led_on(1, -1, true));   // after-release window
  TEST_ASSERT_FALSE(smartpanel_ui::press_led_on(1, -1, false)); // nothing
}

// Every skin has a press flash brighter than led_green and the location glow (Z-139).
void test_skin_led_press_brighter()
{
  for (int i = 0; i < smartpanel_skins::kSkinCount; ++i)
  {
    const smartpanel_skins::SkinSpec *skin = &smartpanel_skins::kSkins[i];
    const uint32_t g_press = (skin->led_press >> 8) & 0xFFu;
    TEST_ASSERT_TRUE(g_press > ((skin->led_green >> 8) & 0xFFu));
    TEST_ASSERT_TRUE(g_press > ((skin->led_location >> 8) & 0xFFu));
  }
}

// Tests led_location colour is dim green in every skin (Z-140, A3).
// green channel must be 35–60 % of led_green's green channel (hypothesis Z-140).
void test_skin_led_location_is_dim_green()
{
  for (int i = 0; i < smartpanel_skins::kSkinCount; ++i)
  {
    const smartpanel_skins::SkinSpec *skin = &smartpanel_skins::kSkins[i];
    const uint32_t r = (skin->led_location >> 16) & 0xFFu;
    const uint32_t g = (skin->led_location >>  8) & 0xFFu;
    const uint32_t b = (skin->led_location      ) & 0xFFu;
    const uint32_t g_green = (skin->led_green >> 8) & 0xFFu;
    TEST_ASSERT_EQUAL_UINT32(0u, r); // no red
    TEST_ASSERT_EQUAL_UINT32(0u, b); // no blue
    // Green channel: 35–60 % of led_green's green channel.
    const uint32_t pct_35 = (g_green * 35u) / 100u;
    const uint32_t pct_60 = (g_green * 60u) / 100u;
    TEST_ASSERT_TRUE(g >= pct_35 && g <= pct_60);
  }
}

// ---------------------------------------------------------------------------
// Gesture sensitivity mapping (Req 4): map_gesture_sens_to_threshold

// sens=1 → low_px, sens=2 → mid_px, sens=3 → high_px; out-of-range → mid_px.
// Thresholds 120/80/50 match the app_config.h constants (hypothesis Z-144).
void test_gesture_sens_mapping()
{
  // sens=1 (Low): large threshold, harder to swipe.
  TEST_ASSERT_EQUAL_INT(120, smartpanel_ui::map_gesture_sens_to_threshold(1, 120, 80, 50));
  // sens=2 (Mid): default.
  TEST_ASSERT_EQUAL_INT(80,  smartpanel_ui::map_gesture_sens_to_threshold(2, 120, 80, 50));
  // sens=3 (High): small threshold, easier to swipe.
  TEST_ASSERT_EQUAL_INT(50,  smartpanel_ui::map_gesture_sens_to_threshold(3, 120, 80, 50));
  // Out-of-range values → Mid.
  TEST_ASSERT_EQUAL_INT(80,  smartpanel_ui::map_gesture_sens_to_threshold(0, 120, 80, 50));
  TEST_ASSERT_EQUAL_INT(80,  smartpanel_ui::map_gesture_sens_to_threshold(4, 120, 80, 50));
  TEST_ASSERT_EQUAL_INT(80,  smartpanel_ui::map_gesture_sens_to_threshold(-1, 120, 80, 50));
}

// Verifies that sens=1 and sens=3 give different thresholds (not swapped).
void test_gesture_sens_1_not_equal_3()
{
  const int low  = smartpanel_ui::map_gesture_sens_to_threshold(1, 120, 80, 50);
  const int high = smartpanel_ui::map_gesture_sens_to_threshold(3, 120, 80, 50);
  TEST_ASSERT_EQUAL_INT(120, low);
  TEST_ASSERT_EQUAL_INT(50,  high);
  TEST_ASSERT_TRUE(low > high); // lower sens → higher threshold
}

// The error frame shows on a new failure, stays up to 1 ms before 2000 ms and is hidden at 2000 ms.
void test_error_frame_shows_for_duration()
{
  smartpanel_ui::ErrorFrame frame;
  frame.sync(5);
  TEST_ASSERT_FALSE(frame.update(1000, 5, 2000));
  TEST_ASSERT_TRUE(frame.update(1000, 6, 2000));
  TEST_ASSERT_TRUE(frame.update(2999, 6, 2000));
  TEST_ASSERT_FALSE(frame.update(3000, 6, 2000));
  TEST_ASSERT_FALSE(frame.update(3001, 6, 2000));
}

// A new failure while the frame is up restarts the 2000 ms window.
void test_error_frame_restarted_by_new_failure()
{
  smartpanel_ui::ErrorFrame frame;
  frame.sync(0);
  TEST_ASSERT_TRUE(frame.update(100, 1, 2000));
  TEST_ASSERT_TRUE(frame.update(1500, 2, 2000));
  TEST_ASSERT_TRUE(frame.update(3499, 2, 2000));
  TEST_ASSERT_FALSE(frame.update(3500, 2, 2000));
}

// sync() hides a shown frame and takes the sequence over, so older failures never show (view change).
void test_error_frame_sync_hides_and_takes_over()
{
  smartpanel_ui::ErrorFrame frame;
  frame.sync(0);
  TEST_ASSERT_TRUE(frame.update(100, 3, 2000));
  frame.sync(4);
  TEST_ASSERT_FALSE(frame.update(200, 4, 2000));
}

// The window survives a wrap of the millisecond clock.
void test_error_frame_across_clock_wrap()
{
  smartpanel_ui::ErrorFrame frame;
  frame.sync(0);
  TEST_ASSERT_TRUE(frame.update(0xFFFFFF00u, 1, 2000));
  TEST_ASSERT_TRUE(frame.update(0x00000100u, 1, 2000));
  TEST_ASSERT_FALSE(frame.update(0x00000800u, 1, 2000));
}

// Only a press raises the frame; release, gesture and presence never do.
void test_key_failure_raises_frame_only_for_press()
{
  TEST_ASSERT_TRUE(smartpanel_ui::key_failure_raises_frame(smartpanel_ui::PostedInput::Press));
  TEST_ASSERT_FALSE(smartpanel_ui::key_failure_raises_frame(smartpanel_ui::PostedInput::Release));
  TEST_ASSERT_FALSE(smartpanel_ui::key_failure_raises_frame(smartpanel_ui::PostedInput::Gesture));
  TEST_ASSERT_FALSE(smartpanel_ui::key_failure_raises_frame(smartpanel_ui::PostedInput::Presence));
}

// A refused release waits and is posted on the next flush; other inputs count as drops (Z-155).
void test_post_failed_release_waits_other_inputs_drop()
{
  smartpanel_ui::PendingReleases pending;
  TEST_ASSERT_FALSE(smartpanel_ui::post_failed(pending, smartpanel_ui::PostedInput::Release, 3));
  TEST_ASSERT_EQUAL_UINT(1, pending.size());
  TEST_ASSERT_TRUE(smartpanel_ui::post_failed(pending, smartpanel_ui::PostedInput::Press, 3));
  TEST_ASSERT_TRUE(smartpanel_ui::post_failed(pending, smartpanel_ui::PostedInput::Gesture, 0));
  TEST_ASSERT_TRUE(smartpanel_ui::post_failed(pending, smartpanel_ui::PostedInput::Presence, 0));
  TEST_ASSERT_EQUAL_UINT(1, pending.size());
}

// A queue that is still full keeps the release; the next flush that the queue accepts posts it once.
void test_pending_release_retried_until_posted()
{
  smartpanel_ui::PendingReleases pending;
  pending.add(5);
  std::uint8_t posted[4] = {};
  std::size_t n = 0;
  TEST_ASSERT_EQUAL_UINT(0, pending.flush([](std::uint8_t) { return false; }));
  TEST_ASSERT_EQUAL_UINT(1, pending.size());
  TEST_ASSERT_EQUAL_UINT(1, pending.flush([&](std::uint8_t b) { posted[n++] = b; return true; }));
  TEST_ASSERT_EQUAL_UINT(0, pending.size());
  TEST_ASSERT_EQUAL_UINT(1, n);
  TEST_ASSERT_EQUAL_UINT8(5, posted[0]);
  TEST_ASSERT_EQUAL_UINT(0, pending.flush([&](std::uint8_t b) { posted[n++] = b; return true; }));
}

// Releases go out in the order of the failures; a refusal in the middle keeps the rest in order.
void test_pending_release_order_kept()
{
  smartpanel_ui::PendingReleases pending;
  pending.add(2);
  pending.add(101);
  pending.add(7);
  std::uint8_t posted[4] = {};
  std::size_t n = 0;
  TEST_ASSERT_EQUAL_UINT(1, pending.flush([&](std::uint8_t b) {
    if (n == 1)
    {
      return false;
    }
    posted[n++] = b;
    return true;
  }));
  TEST_ASSERT_EQUAL_UINT(2, pending.size());
  TEST_ASSERT_EQUAL_UINT(2, pending.flush([&](std::uint8_t b) { posted[n++] = b; return true; }));
  TEST_ASSERT_EQUAL_UINT8(2, posted[0]);
  TEST_ASSERT_EQUAL_UINT8(101, posted[1]);
  TEST_ASSERT_EQUAL_UINT8(7, posted[2]);
}

// The same button waits once; 0 is refused; a full list refuses a new number, which then counts as a drop.
void test_pending_release_unique_and_capacity()
{
  smartpanel_ui::PendingReleases pending;
  TEST_ASSERT_FALSE(pending.add(0));
  TEST_ASSERT_TRUE(pending.add(9));
  TEST_ASSERT_TRUE(pending.add(9));
  TEST_ASSERT_EQUAL_UINT(1, pending.size());
  for (std::uint8_t b = 10; pending.size() < smartpanel_ui::PendingReleases::kCapacity; ++b)
  {
    TEST_ASSERT_TRUE(pending.add(b));
  }
  TEST_ASSERT_TRUE(pending.add(9));
  TEST_ASSERT_FALSE(pending.add(200));
  TEST_ASSERT_TRUE(smartpanel_ui::post_failed(pending, smartpanel_ui::PostedInput::Release, 201));
  TEST_ASSERT_EQUAL_UINT(smartpanel_ui::PendingReleases::kCapacity, pending.size());
}

// Background: a lock timeout keeps the image (Z-200: clearing it redrew the whole screen and lost the skin);
// only a complete new generation is applied; a missing buffer clears only a shown image.
void test_background_step()
{
  using smartpanel_ui::BgStep;
  TEST_ASSERT_EQUAL(BgStep::Keep, smartpanel_ui::background_step(false, false, 0, 0, 3, true));
  TEST_ASSERT_EQUAL(BgStep::Apply, smartpanel_ui::background_step(true, true, 4, 4, 3, true));
  TEST_ASSERT_EQUAL(BgStep::Keep, smartpanel_ui::background_step(true, true, 3, 3, 3, true));
  TEST_ASSERT_EQUAL(BgStep::Keep, smartpanel_ui::background_step(true, true, 3, 4, 3, true));
  TEST_ASSERT_EQUAL(BgStep::Clear, smartpanel_ui::background_step(true, false, 3, 4, 3, true));
  TEST_ASSERT_EQUAL(BgStep::Keep, smartpanel_ui::background_step(true, false, 3, 4, 3, false));
}

// Main entry point for native unit tests of the smartpanel_ui library.
// Start-up service hold: a touch starting inside the window swallows key events and opens the service view after the
// hold time; a touch starting after the window is a normal key touch.
void test_boot_hold_step()
{
  using smartpanel_ui::BootHold;
  TEST_ASSERT_TRUE(smartpanel_ui::boot_hold_step(1000, 1000, 1000, 20000, 10000) == BootHold::Swallow);
  TEST_ASSERT_TRUE(smartpanel_ui::boot_hold_step(1000, 10999, 1000, 20000, 10000) == BootHold::Swallow);
  TEST_ASSERT_TRUE(smartpanel_ui::boot_hold_step(1000, 11000, 1000, 20000, 10000) == BootHold::OpenService);
  TEST_ASSERT_TRUE(smartpanel_ui::boot_hold_step(21000, 21000, 1000, 20000, 10000) == BootHold::Swallow);
  TEST_ASSERT_TRUE(smartpanel_ui::boot_hold_step(21001, 40000, 1000, 20000, 10000) == BootHold::Pass);
}

// Unity entry: runs every test of this file; returns the number of failures.
// A key press or release waits (handled as refused) only while a release is still pending; gestures and touch
// presence never wait (A6-06).
void test_key_post_must_wait_behind_pending_release()
{
  using smartpanel_ui::PostedInput;
  TEST_ASSERT_FALSE(smartpanel_ui::key_post_must_wait(0, PostedInput::Press));
  TEST_ASSERT_FALSE(smartpanel_ui::key_post_must_wait(0, PostedInput::Release));
  TEST_ASSERT_FALSE(smartpanel_ui::key_post_must_wait(0, PostedInput::Gesture));
  TEST_ASSERT_FALSE(smartpanel_ui::key_post_must_wait(0, PostedInput::Presence));
  TEST_ASSERT_TRUE(smartpanel_ui::key_post_must_wait(1, PostedInput::Press));
  TEST_ASSERT_TRUE(smartpanel_ui::key_post_must_wait(1, PostedInput::Release));
  TEST_ASSERT_FALSE(smartpanel_ui::key_post_must_wait(1, PostedInput::Gesture));
  TEST_ASSERT_FALSE(smartpanel_ui::key_post_must_wait(1, PostedInput::Presence));
}

// Runs every SmartPanel ui logic test.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_classify_touch_gestures);
  RUN_TEST(test_classify_touch_buttons);
  RUN_TEST(test_resolve_button_nr);
  RUN_TEST(test_resolve_thermostat_button_nr);
  RUN_TEST(test_resolve_led_color);
  RUN_TEST(test_quarter_led_color);
  RUN_TEST(test_touch_state_machine);
  RUN_TEST(test_touch_slow_swipe_is_gesture_without_press);
  RUN_TEST(test_touch_wobble_within_slop_is_press_at_decision);
  RUN_TEST(test_touch_move_above_slop_never_press);
  RUN_TEST(test_touch_move_40px_release_nothing);
  RUN_TEST(test_touch_led_only_after_decision);
  RUN_TEST(test_freedraw_no_clu_screen_timing);
  RUN_TEST(test_show_no_clu_sign);
  RUN_TEST(test_no_clu_blink_phase);
  RUN_TEST(test_thermostat_virtual_button_constants);
  RUN_TEST(test_geometry_nominal_valid);
  RUN_TEST(test_geometry_invalid_cases);
  RUN_TEST(test_separator_bands_nominal);
  RUN_TEST(test_separator_bands_one_px_no_shade);
  RUN_TEST(test_separator_bands_clear_of_leds_and_frame);
  RUN_TEST(test_field_index_at_boundaries);
  RUN_TEST(test_feedback_window_open_then_closed);
  RUN_TEST(test_feedback_window_unset_stays_closed);
  RUN_TEST(test_feedback_window_across_wrap);
  RUN_TEST(test_press_flash_colour);
  RUN_TEST(test_press_led_on_rule);
  RUN_TEST(test_skin_led_press_brighter);
  RUN_TEST(test_skin_led_location_is_dim_green);
  // Req 4: gesture sensitivity mapping.
  RUN_TEST(test_gesture_sens_mapping);
  RUN_TEST(test_gesture_sens_1_not_equal_3);
  RUN_TEST(test_post_failed_release_waits_other_inputs_drop);
  RUN_TEST(test_pending_release_retried_until_posted);
  RUN_TEST(test_pending_release_order_kept);
  RUN_TEST(test_pending_release_unique_and_capacity);
  RUN_TEST(test_background_step);
  RUN_TEST(test_error_frame_shows_for_duration);
  RUN_TEST(test_error_frame_restarted_by_new_failure);
  RUN_TEST(test_error_frame_sync_hides_and_takes_over);
  RUN_TEST(test_error_frame_across_clock_wrap);
  RUN_TEST(test_key_failure_raises_frame_only_for_press);
  RUN_TEST(test_key_post_must_wait_behind_pending_release);
  RUN_TEST(test_boot_hold_step);
  RUN_TEST(test_abandon_decided_press);
  RUN_TEST(test_abandon_undecided_touch);
  RUN_TEST(test_abandon_swipe);
  RUN_TEST(test_abandon_idle);
  RUN_TEST(test_release_without_touch);
  return UNITY_END();
}

// Purpose: host tests of the power policy (lib/power/power_policy), run on the PC: pio test -e native.
// Covers the timers, requests and inhibits of the Active / ScreenOff / DeepSleep machine and the
// backlight channel of the ESP32 plugin ("last event wins"), the clock profile of each state, its
// steps and the LCD frame time.
#include <unity.h>

#include <cstdint>

#include "power_policy.h"

using power::Policy;
using power::PolicyConfig;
using power::RequestResult;
using power::State;

namespace
{

// Builds a policy configuration from the two timeouts and the deep-sleep flag.
PolicyConfig cfg(uint32_t screen_off_ms, uint32_t deep_ms, bool deep_auto)
{
  PolicyConfig c;
  c.screen_off_after_ms = screen_off_ms;
  c.deep_sleep_after_ms = deep_ms;
  c.deep_sleep_auto = deep_auto;
  return c;
}

// Asserts a state, printed by name on failure.
void assert_state(State expected, State actual)
{
  TEST_ASSERT_EQUAL_STRING(power::state_name(expected), power::state_name(actual));
}

// Asserts a request result, printed by name on failure.
void assert_result(RequestResult expected, RequestResult actual)
{
  TEST_ASSERT_EQUAL_STRING(power::request_result_name(expected), power::request_result_name(actual));
}

using cpu_clock::Mode;

// Clock sets of the board image: 240 MHz / 15 MHz on, auto / 4.3 MHz off.
power::ScreenProfileConfig clock_cfg()
{
  return power::ScreenProfileConfig{Mode::Mhz240, 15000000u, Mode::Auto, 4300000u};
}

// Checks a CPU clock mode.
void assert_mode(const Mode want, const Mode got)
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(want), static_cast<int>(got));
}

// A step is wanted and it is `want`.
void assert_step(const Mode want, const power::State state, const bool boost, const Mode current)
{
  Mode out = current;
  TEST_ASSERT_TRUE(power::cpu_step(state, boost, current, clock_cfg(), out));
  assert_mode(want, out);
}

// No step is wanted, `out` stays untouched.
void assert_no_step(const power::State state, const bool boost, const Mode current)
{
  Mode out = Mode::Mhz160;
  TEST_ASSERT_FALSE(power::cpu_step(state, boost, current, clock_cfg(), out));
  assert_mode(Mode::Mhz160, out);
}


// Active: active clocks, reset released, no Wi-Fi power save.
void test_screen_profile_active()
{
  const power::ScreenProfile p = power::screen_profile(State::Active, clock_cfg());
  assert_mode(Mode::Mhz240, p.cpu);
  TEST_ASSERT_EQUAL_UINT32(15000000u, p.pclk_hz);
  TEST_ASSERT_FALSE(p.lcd_reset);
  TEST_ASSERT_FALSE(p.wifi_power_save);
}

// ScreenOff: screen-off clocks, reset held, Wi-Fi power save.
void test_screen_profile_screen_off()
{
  const power::ScreenProfile p = power::screen_profile(State::ScreenOff, clock_cfg());
  assert_mode(Mode::Auto, p.cpu);
  TEST_ASSERT_EQUAL_UINT32(4300000u, p.pclk_hz);
  TEST_ASSERT_TRUE(p.lcd_reset);
  TEST_ASSERT_TRUE(p.wifi_power_save);
}

// DeepSleep: the same as ScreenOff.
void test_screen_profile_deep_sleep()
{
  const power::ScreenProfile p = power::screen_profile(State::DeepSleep, clock_cfg());
  assert_mode(Mode::Auto, p.cpu);
  TEST_ASSERT_EQUAL_UINT32(4300000u, p.pclk_hz);
  TEST_ASSERT_TRUE(p.lcd_reset);
  TEST_ASSERT_TRUE(p.wifi_power_save);
}

// The active and screen-off fields are taken from their own config members (none swapped).
void test_screen_profile_uses_distinct_fields()
{
  const power::ScreenProfileConfig c{Mode::Mhz160, 1000u, Mode::Mhz80, 2000u};
  assert_mode(Mode::Mhz160, power::screen_profile(State::Active, c).cpu);
  TEST_ASSERT_EQUAL_UINT32(1000u, power::screen_profile(State::Active, c).pclk_hz);
  assert_mode(Mode::Mhz80, power::screen_profile(State::ScreenOff, c).cpu);
  TEST_ASSERT_EQUAL_UINT32(2000u, power::screen_profile(State::ScreenOff, c).pclk_hz);
}

// Active -> ScreenOff and back: every field differs, so all three are steps.
void test_profile_steps_all_fields_differ()
{
  const power::ScreenProfile on = power::screen_profile(State::Active, clock_cfg());
  const power::ScreenProfile off = power::screen_profile(State::ScreenOff, clock_cfg());
  power::ScreenProfileSteps st = power::screen_profile_steps(on, off, true);
  TEST_ASSERT_TRUE(st.cpu && st.pclk && st.lcd_reset);
  st = power::screen_profile_steps(off, on, true);
  TEST_ASSERT_TRUE(st.cpu && st.pclk && st.lcd_reset);
}

// Same profile (e.g. ScreenOff -> DeepSleep): no step.
void test_profile_steps_none_when_equal()
{
  const power::ScreenProfile off = power::screen_profile(State::ScreenOff, clock_cfg());
  const power::ScreenProfile deep = power::screen_profile(State::DeepSleep, clock_cfg());
  const power::ScreenProfileSteps st = power::screen_profile_steps(off, deep, true);
  TEST_ASSERT_FALSE(st.cpu || st.pclk || st.lcd_reset);
}

// Only the fields that differ: a failed pclk left the hardware at 15 MHz, so the wake skips it.
void test_profile_steps_only_changed_fields()
{
  power::ScreenProfile last = power::screen_profile(State::ScreenOff, clock_cfg());
  last.pclk_hz = 15000000u;
  const power::ScreenProfileSteps st =
      power::screen_profile_steps(last, power::screen_profile(State::Active, clock_cfg()), true);
  TEST_ASSERT_TRUE(st.cpu);
  TEST_ASSERT_FALSE(st.pclk);
  TEST_ASSERT_TRUE(st.lcd_reset);
}

// Without a panel only the CPU clock changes.
void test_profile_steps_no_panel_cpu_only()
{
  const power::ScreenProfileSteps st = power::screen_profile_steps(
      power::screen_profile(State::Active, clock_cfg()), power::screen_profile(State::ScreenOff, clock_cfg()), false);
  TEST_ASSERT_TRUE(st.cpu);
  TEST_ASSERT_FALSE(st.pclk);
  TEST_ASSERT_FALSE(st.lcd_reset);
}

// Wi-Fi power save step: set on Active -> ScreenOff and on the way back, also without a panel.
void test_profile_steps_wifi_power_save()
{
  const power::ScreenProfile on = power::screen_profile(State::Active, clock_cfg());
  const power::ScreenProfile off = power::screen_profile(State::ScreenOff, clock_cfg());
  TEST_ASSERT_TRUE(power::screen_profile_steps(on, off, true).wifi_power_save);
  TEST_ASSERT_TRUE(power::screen_profile_steps(off, on, true).wifi_power_save);
  TEST_ASSERT_TRUE(power::screen_profile_steps(on, off, false).wifi_power_save);
  TEST_ASSERT_TRUE(power::screen_profile_steps(off, on, false).wifi_power_save);
}

// Wi-Fi power save step only when that field differs: ScreenOff -> DeepSleep and equal profiles none,
// a profile differing only in the Wi-Fi field gives only that step.
void test_profile_steps_wifi_only_on_change()
{
  const power::ScreenProfile off = power::screen_profile(State::ScreenOff, clock_cfg());
  const power::ScreenProfile deep = power::screen_profile(State::DeepSleep, clock_cfg());
  TEST_ASSERT_FALSE(power::screen_profile_steps(off, deep, true).wifi_power_save);
  TEST_ASSERT_FALSE(power::screen_profile_steps(off, off, false).wifi_power_save);
  power::ScreenProfile last = off;
  last.wifi_power_save = false;
  const power::ScreenProfileSteps st = power::screen_profile_steps(last, off, true);
  TEST_ASSERT_TRUE(st.wifi_power_save);
  TEST_ASSERT_FALSE(st.cpu || st.pclk || st.lcd_reset);
}

// Backlight after a wake: 100 + 60 ms after a released reset, 60 ms otherwise.
void test_wake_backlight_delay()
{
  TEST_ASSERT_EQUAL_UINT32(160u, power::wake_backlight_delay_ms(true, 100, 60));
  TEST_ASSERT_EQUAL_UINT32(60u, power::wake_backlight_delay_ms(false, 100, 60));
}

// Screen-off delay: the setting in ms with a display, never (0) without one, also for a set value.
void test_screen_off_delay_without_display_is_never()
{
  TEST_ASSERT_EQUAL_UINT32(60000u, power::screen_off_delay_ms(true, 60));
  TEST_ASSERT_EQUAL_UINT32(0u, power::screen_off_delay_ms(true, 0));
  TEST_ASSERT_EQUAL_UINT32(0u, power::screen_off_delay_ms(false, 60));
}

// Start state: screen off only for a timer wake-up on a board with a display.
void test_start_state_screen_off_only_with_display()
{
  TEST_ASSERT_EQUAL(static_cast<int>(power::State::ScreenOff), static_cast<int>(power::start_state(true, true)));
  TEST_ASSERT_EQUAL(static_cast<int>(power::State::Active), static_cast<int>(power::start_state(false, true)));
  TEST_ASSERT_EQUAL(static_cast<int>(power::State::Active), static_cast<int>(power::start_state(true, false)));
  TEST_ASSERT_EQUAL(static_cast<int>(power::State::Active), static_cast<int>(power::start_state(false, false)));
}

// Frame at 15 MHz with 820 x 500 clocks: 27 333.3 us rounded up.
void test_lcd_frame_us_at_15mhz()
{
  TEST_ASSERT_EQUAL_UINT32(27334u, power::lcd_frame_us(15000000u, 820, 500));
}

// Frame at the screen-off clock fits the 100 ms wake budget; 4.1 MHz is the exact boundary.
void test_lcd_frame_us_at_screen_off_clock()
{
  TEST_ASSERT_EQUAL_UINT32(95349u, power::lcd_frame_us(4300000u, 820, 500));
  TEST_ASSERT_TRUE(power::lcd_frame_us(4300000u, 820, 500) <= 100000u);
  TEST_ASSERT_EQUAL_UINT32(100000u, power::lcd_frame_us(4100000u, 820, 500));
  TEST_ASSERT_TRUE(power::lcd_frame_us(4099999u, 820, 500) > 100000u);
}

// pclk 0: no division by zero, UINT32_MAX.
void test_lcd_frame_us_zero_pclk()
{
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, power::lcd_frame_us(0, 820, 500));
}

// The compile-time use in the firmware (static_assert) evaluates the same function.
static_assert(power::lcd_frame_us(4300000u, 820, 500) <= 100000u, "screen-off frame within the wake budget");

} // namespace

// Unity hooks (no shared state to reset).
void setUp() {}
void tearDown() {}

// The screen turns off once the screen-off timeout has passed.
void test_screen_turns_off_after_timeout()
{
  Policy p(cfg(1000, 0, false), 0);
  assert_state(State::Active, p.update(999));
  assert_state(State::ScreenOff, p.update(1000));
}

// Activity restarts the screen-off timer.
void test_activity_postpones_screen_off()
{
  Policy p(cfg(1000, 0, false), 0);
  p.note_activity(800);
  assert_state(State::Active, p.update(1700));
  assert_state(State::ScreenOff, p.update(1800));
}

// Activity in ScreenOff wakes the screen.
void test_activity_wakes_screen()
{
  Policy p(cfg(1000, 0, false), 0);
  p.update(1000);
  p.note_activity(1500);
  assert_state(State::Active, p.state());
  assert_state(State::Active, p.update(2499));
  assert_state(State::ScreenOff, p.update(2500));
}

// A zero screen-off timeout never turns the screen off.
void test_zero_timeout_never_turns_off()
{
  Policy p(cfg(0, 0, false), 0);
  assert_state(State::Active, p.update(0xFFFFFFF0u));
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, p.ms_until_next_transition(5));
}

// With automatic deep sleep the panel sleeps after the deep-sleep timeout in ScreenOff.
void test_deep_sleep_after_screen_off_when_auto()
{
  Policy p(cfg(1000, 5000, true), 0);
  assert_state(State::ScreenOff, p.update(1000));
  assert_state(State::ScreenOff, p.update(5999));
  assert_state(State::DeepSleep, p.update(6000));
}

// Without the automatic flag the deep-sleep timer does nothing.
void test_deep_sleep_requires_auto_flag()
{
  Policy p(cfg(1000, 5000, false), 0);
  p.update(1000);
  assert_state(State::ScreenOff, p.update(1000000));
}

// A late update() applies both due transitions at once.
void test_both_transitions_in_one_update_when_late()
{
  // rzadkie wywołanie update() nie może "zgubić" przejścia
  Policy p(cfg(1000, 1000, true), 0);
  assert_state(State::ScreenOff, p.update(1500));
  assert_state(State::DeepSleep, p.update(2500));
}

// DeepSleep is terminal: activity and requests do not leave it.
void test_deep_sleep_is_terminal()
{
  Policy p(cfg(1000, 1000, true), 0);
  assert_result(RequestResult::Accepted, p.request_deep_sleep(10));
  p.note_activity(20);
  assert_state(State::DeepSleep, p.state());
  assert_result(RequestResult::InvalidInState, p.request_wake(30));
  assert_result(RequestResult::InvalidInState, p.request_screen_off(30));
  assert_result(RequestResult::AlreadyInState, p.request_deep_sleep(30));
}

// Manual screen-off, wake and deep-sleep requests and their results.
void test_manual_requests()
{
  Policy p(cfg(0, 0, false), 0);
  assert_result(RequestResult::Accepted, p.request_screen_off(5));
  assert_result(RequestResult::AlreadyInState, p.request_screen_off(6));
  assert_state(State::ScreenOff, p.state());
  assert_result(RequestResult::Accepted, p.request_wake(7));
  assert_result(RequestResult::AlreadyInState, p.request_wake(8));
  assert_state(State::Active, p.state());
}

// An inhibit blocks the automatic transitions and the requests.
void test_inhibit_blocks_transitions_and_requests()
{
  Policy p(cfg(1000, 1000, true), 0);
  p.set_inhibit(power::kInhibitOta, true, 0);
  assert_state(State::Active, p.update(100000));
  assert_result(RequestResult::Inhibited, p.request_screen_off(100000));
  assert_result(RequestResult::Inhibited, p.request_deep_sleep(100000));
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, p.ms_until_next_transition(100000));
}

// Releasing the last inhibit restarts the timers.
void test_releasing_last_inhibit_restarts_timers()
{
  Policy p(cfg(1000, 0, false), 0);
  p.set_inhibit(power::kInhibitOta | power::kInhibitUiHold, true, 0);
  p.set_inhibit(power::kInhibitOta, false, 50000);
  assert_state(State::Active, p.update(60000)); // nadal blokada UiHold
  p.set_inhibit(power::kInhibitUiHold, false, 70000);
  assert_state(State::Active, p.update(70999));
  assert_state(State::ScreenOff, p.update(71000));
}

// apply_inhibit sets the wanted managed bits and leaves bits outside the managed set alone (Z-157).
void test_apply_inhibit_sets_wanted_keeps_unmanaged()
{
  Policy p(cfg(1000, 0, false), 0);
  p.set_inhibit(power::kInhibitOtaVerify, true, 0);
  const uint32_t managed = ~static_cast<uint32_t>(power::kInhibitOtaVerify);
  p.apply_inhibit(managed, power::kInhibitOta | power::kInhibitGrenton, 10);
  TEST_ASSERT_EQUAL_UINT32(power::kInhibitOtaVerify | power::kInhibitOta | power::kInhibitGrenton, p.inhibit_mask());
  // Clearing every managed bit keeps the unmanaged one.
  p.apply_inhibit(managed, power::kInhibitNone, 20);
  TEST_ASSERT_EQUAL_UINT32(power::kInhibitOtaVerify, p.inhibit_mask());
}

// apply_inhibit clears only the managed bits that are no longer wanted; the release of the last
// screen inhibit restarts the screen-off timer like set_inhibit (Z-157).
void test_apply_inhibit_release_restarts_timer()
{
  Policy p(cfg(1000, 0, false), 0);
  p.apply_inhibit(~0u, power::kInhibitOta | power::kInhibitGrenton, 0);
  assert_state(State::Active, p.update(50000));
  p.apply_inhibit(~0u, power::kInhibitGrenton, 70000);
  TEST_ASSERT_EQUAL_UINT32(power::kInhibitGrenton, p.inhibit_mask());
  assert_state(State::Active, p.update(70999));
  assert_state(State::ScreenOff, p.update(71000));
}

// Applying the same wanted bits again changes nothing (no timer restart).
void test_apply_inhibit_unchanged_is_no_op()
{
  Policy p(cfg(1000, 0, false), 0);
  p.apply_inhibit(~0u, power::kInhibitOta, 0);
  p.apply_inhibit(~0u, power::kInhibitNone, 100);
  p.apply_inhibit(~0u, power::kInhibitNone, 900);
  assert_state(State::Active, p.update(1099));
  assert_state(State::ScreenOff, p.update(1100));
}

// Waking the screen is allowed while inhibited.
void test_wake_is_allowed_while_inhibited()
{
  Policy p(cfg(1000, 0, false), 0);
  p.update(1000);
  p.set_inhibit(power::kInhibitOta, true, 1100);
  assert_result(RequestResult::Accepted, p.request_wake(1200));
  assert_state(State::Active, p.state());
}

// The OTA-verify inhibit blocks only deep sleep.
void test_ota_verify_blocks_only_deep_sleep()
{
  Policy p(cfg(1000, 1000, true), 0);
  p.set_inhibit(power::kInhibitOtaVerify, true, 0);
  TEST_ASSERT_EQUAL_UINT32(600, p.ms_until_next_transition(400));
  assert_state(State::ScreenOff, p.update(1000));
  assert_state(State::ScreenOff, p.update(100000));
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, p.ms_until_next_transition(100000));
  assert_result(RequestResult::Inhibited, p.request_deep_sleep(100000));
  assert_result(RequestResult::Accepted, p.request_wake(100000));
  assert_result(RequestResult::Accepted, p.request_screen_off(100001));
}

// Releasing the OTA-verify inhibit restarts only the deep-sleep timer.
void test_releasing_ota_verify_restarts_only_deep_sleep_timer()
{
  Policy p(cfg(1000, 5000, true), 0);
  p.set_inhibit(power::kInhibitOtaVerify, true, 0);
  assert_state(State::ScreenOff, p.update(1000));
  p.set_inhibit(power::kInhibitOtaVerify, false, 60000);
  assert_state(State::ScreenOff, p.update(64999));
  assert_state(State::DeepSleep, p.update(65000));

  // w trybie Active zdjęcie blokady snu nie odsuwa wygaszenia ekranu
  Policy q(cfg(1000, 0, false), 0);
  q.set_inhibit(power::kInhibitOtaVerify, true, 0);
  q.set_inhibit(power::kInhibitOtaVerify, false, 900);
  assert_state(State::ScreenOff, q.update(1000));
}

// OTA-verify together with another inhibit blocks the screen too.
void test_ota_verify_with_other_inhibit_blocks_screen()
{
  Policy p(cfg(1000, 1000, true), 0);
  p.set_inhibit(power::kInhibitOtaVerify | power::kInhibitUiHold, true, 0);
  assert_state(State::Active, p.update(100000));
  assert_result(RequestResult::Inhibited, p.request_screen_off(100000));
  p.set_inhibit(power::kInhibitUiHold, false, 100000);
  assert_state(State::ScreenOff, p.update(101000));
  assert_state(State::ScreenOff, p.update(200000)); // nadal czeka na potwierdzenie OTA
}

// The Grenton inhibit blocks only deep sleep.
void test_grenton_inhibit_blocks_only_deep_sleep()
{
  Policy p(cfg(1000, 1000, true), 0);
  p.set_inhibit(power::kInhibitGrenton, true, 0);
  TEST_ASSERT_EQUAL_UINT32(600, p.ms_until_next_transition(400));
  assert_state(State::ScreenOff, p.update(1000));
  assert_state(State::ScreenOff, p.update(100000));
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, p.ms_until_next_transition(100000));
  assert_result(RequestResult::Inhibited, p.request_deep_sleep(100000));
  assert_result(RequestResult::Accepted, p.request_wake(100000));
  assert_result(RequestResult::Accepted, p.request_screen_off(100001));
}

// Releasing the Grenton inhibit restarts only the deep-sleep timer.
void test_releasing_grenton_inhibit_restarts_only_deep_sleep_timer()
{
  Policy p(cfg(1000, 5000, true), 0);
  p.set_inhibit(power::kInhibitGrenton, true, 0);
  assert_state(State::ScreenOff, p.update(1000));
  p.set_inhibit(power::kInhibitGrenton, false, 60000);
  assert_state(State::ScreenOff, p.update(64999));
  assert_state(State::DeepSleep, p.update(65000));
}

// After a timer wake-up the policy starts in ScreenOff.
void test_start_in_screen_off_after_timer_wake()
{
  Policy p(cfg(1000, 3000, true), 0, State::ScreenOff);
  assert_state(State::ScreenOff, p.update(2999));
  assert_state(State::DeepSleep, p.update(3000));
}

// DeepSleep as the initial state becomes Active.
void test_initial_deep_sleep_is_coerced_to_active()
{
  Policy p(cfg(1000, 0, false), 0, State::DeepSleep);
  assert_state(State::Active, p.state());
}

// Timers work across the 32-bit millis() wrap-around.
void test_millis_wraparound()
{
  const uint32_t start = 0xFFFFFF00u;
  Policy p(cfg(1000, 0, false), start);
  assert_state(State::Active, p.update(start + 999)); // przepełnienie licznika
  assert_state(State::ScreenOff, p.update(start + 1000));
}

// Time until the next transition in each state.
void test_ms_until_next_transition()
{
  Policy p(cfg(1000, 4000, true), 0);
  TEST_ASSERT_EQUAL_UINT32(600, p.ms_until_next_transition(400));
  p.update(1000);
  TEST_ASSERT_EQUAL_UINT32(4000, p.ms_until_next_transition(1000));
  TEST_ASSERT_EQUAL_UINT32(0, p.ms_until_next_transition(9000));
}

// A configuration change restarts the timers.
void test_config_change_restarts_counting()
{
  Policy p(cfg(1000, 0, false), 0);
  p.set_config(cfg(2000, 0, false), 900);
  assert_state(State::Active, p.update(2899));
  assert_state(State::ScreenOff, p.update(2900));
}

// Backlight channel: only a level change is a request; the same level again is none.
void test_backlight_channel_only_change_requests()
{
  power::BacklightChannel ch;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(power::BacklightRequest::None),
                        static_cast<int>(power::backlight_channel_update(ch, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(power::BacklightRequest::On),
                        static_cast<int>(power::backlight_channel_update(ch, true)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(power::BacklightRequest::None),
                        static_cast<int>(power::backlight_channel_update(ch, true)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(power::BacklightRequest::Off),
                        static_cast<int>(power::backlight_channel_update(ch, false)));
}

// "Last event wins": DOUT 1 wakes, the timer turns the screen off although DOUT stays 1, a touch
// wakes it, DOUT 0 turns it off.
void test_backlight_last_event_wins()
{
  Policy p(cfg(1000, 0, false), 0, State::ScreenOff);
  power::BacklightChannel ch;
  // Event 1: DOUT = 1 -> screen on.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(power::BacklightRequest::On),
                        static_cast<int>(power::backlight_channel_update(ch, true)));
  assert_result(RequestResult::Accepted, p.request_wake(10));
  assert_state(State::Active, p.state());
  // Event 2: the screen-off timer; DOUT still 1 gives no new request.
  assert_state(State::ScreenOff, p.update(1010));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(power::BacklightRequest::None),
                        static_cast<int>(power::backlight_channel_update(ch, true)));
  assert_state(State::ScreenOff, p.update(1020));
  // Event 3: touch -> screen on.
  p.note_activity(1030);
  assert_state(State::Active, p.state());
  // Event 4: DOUT = 0 -> screen off.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(power::BacklightRequest::Off),
                        static_cast<int>(power::backlight_channel_update(ch, false)));
  assert_result(RequestResult::Accepted, p.request_screen_off(1040));
  assert_state(State::ScreenOff, p.state());
}

// Decision 2026-10-10: while a module output owns the backlight, the screen-off timer does not run,
// a touch does not wake the screen and manual requests are refused; only the channel changes it.
void test_external_backlight_is_the_only_control()
{
  Policy p(cfg(1000, 0, false), 0);
  p.set_external_backlight(true, 0);
  TEST_ASSERT_TRUE(p.external_backlight());
  assert_state(State::Active, p.update(5000)); // no screen-off timer
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, p.ms_until_next_transition(5000));
  assert_result(RequestResult::Inhibited, p.request_screen_off(5010));
  assert_result(RequestResult::Accepted, p.request_backlight(false, 5020));
  assert_state(State::ScreenOff, p.state());
  p.note_activity(5030); // touch
  assert_state(State::ScreenOff, p.state());
  assert_result(RequestResult::Inhibited, p.request_wake(5040));
  assert_result(RequestResult::AlreadyInState, p.request_backlight(false, 5050));
  assert_result(RequestResult::Accepted, p.request_backlight(true, 5060));
  assert_state(State::Active, p.update(99000));
}

// Unbinding the output gives the screen back: it wakes and the timer starts from that moment.
// Without an owner request_backlight() keeps the manual rules.
void test_releasing_external_backlight_restores_policy()
{
  Policy p(cfg(1000, 0, false), 0);
  p.set_external_backlight(true, 0);
  p.request_backlight(false, 100);
  p.set_external_backlight(false, 2000);
  TEST_ASSERT_FALSE(p.external_backlight());
  assert_state(State::Active, p.state());
  assert_state(State::Active, p.update(2999));
  assert_state(State::ScreenOff, p.update(3000));
  p.note_activity(3100);
  assert_state(State::Active, p.state());
  assert_result(RequestResult::Accepted, p.request_backlight(false, 3200));
  assert_result(RequestResult::Accepted, p.request_backlight(true, 3300));
}

// The screen inhibits (OTA, screen test) keep the screen on also against the module output; deep
// sleep stays a separate decision.
void test_external_backlight_respects_screen_inhibit()
{
  Policy p(cfg(1000, 0, false), 0);
  p.set_external_backlight(true, 0);
  p.set_inhibit(power::kInhibitOta, true, 10);
  assert_result(RequestResult::Inhibited, p.request_backlight(false, 20));
  assert_state(State::Active, p.state());
  p.set_inhibit(power::kInhibitOta, false, 30);
  assert_result(RequestResult::Accepted, p.request_backlight(false, 40));
  assert_result(RequestResult::Accepted, p.request_deep_sleep(50));
  assert_result(RequestResult::InvalidInState, p.request_backlight(true, 60));
}

// Exclusive channel: the first update after taking control requests the level, 0 included; then only
// changes; a shared update (no owner) marks the channel for a new sync.
void test_backlight_channel_exclusive_sync()
{
  power::BacklightChannel ch;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(power::BacklightRequest::Off),
                        static_cast<int>(power::backlight_channel_update(ch, false, true)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(power::BacklightRequest::None),
                        static_cast<int>(power::backlight_channel_update(ch, false, true)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(power::BacklightRequest::On),
                        static_cast<int>(power::backlight_channel_update(ch, true, true)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(power::BacklightRequest::None),
                        static_cast<int>(power::backlight_channel_update(ch, true, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(power::BacklightRequest::On),
                        static_cast<int>(power::backlight_channel_update(ch, true, true)));
  ch = power::BacklightChannel{}; // Lua reload resets the channel: sync again
  TEST_ASSERT_EQUAL_INT(static_cast<int>(power::BacklightRequest::Off),
                        static_cast<int>(power::backlight_channel_update(ch, false, true)));
}

// Screen off, boost on: the CPU goes to the active clock at once.
void test_cpu_boost_raises_screen_off_clock()
{
  assert_step(Mode::Mhz240, power::State::ScreenOff, true, Mode::Auto);
}

// Screen off, boost off again: the CPU returns to the screen-off mode.
void test_cpu_boost_off_lowers_screen_off_clock()
{
  assert_step(Mode::Auto, power::State::ScreenOff, false, Mode::Mhz240);
}

// Screen off with the boost on: lowering the clocks keeps the active CPU clock (no step).
void test_cpu_boost_blocks_lowering()
{
  assert_no_step(power::State::ScreenOff, true, Mode::Mhz240);
}

// Screen on: the boost changes nothing, the clock is already the active one; ending it does not lower.
void test_cpu_boost_no_change_while_active()
{
  assert_no_step(power::State::Active, true, Mode::Mhz240);
  assert_no_step(power::State::Active, false, Mode::Mhz240);
}

// No boost: screen off lowers, wake raises, an equal mode needs no step.
void test_cpu_step_follows_state_without_boost()
{
  assert_step(Mode::Auto, power::State::ScreenOff, false, Mode::Mhz240);
  assert_step(Mode::Mhz240, power::State::Active, false, Mode::Auto);
  assert_no_step(power::State::ScreenOff, false, Mode::Auto);
}

// The screen-off configuration of the image gives Auto.
void test_cpu_screen_off_gives_auto()
{
  assert_mode(Mode::Auto, power::screen_profile(power::State::ScreenOff, clock_cfg()).cpu);
}

// A boost while Auto is in effect goes to the active clock.
void test_cpu_boost_in_auto_gives_active()
{
  assert_step(Mode::Mhz240, power::State::ScreenOff, true, Mode::Auto);
}

// The four setting texts map to their modes; any other text (and nullptr) is refused and leaves `out` alone.
void test_cpu_mode_from_setting()
{
  Mode out = Mode::Mhz160;
  TEST_ASSERT_TRUE(power::cpu_mode_from_setting("80", out));
  assert_mode(Mode::Mhz80, out);
  TEST_ASSERT_TRUE(power::cpu_mode_from_setting("160", out));
  assert_mode(Mode::Mhz160, out);
  TEST_ASSERT_TRUE(power::cpu_mode_from_setting("240", out));
  assert_mode(Mode::Mhz240, out);
  TEST_ASSERT_TRUE(power::cpu_mode_from_setting("auto", out));
  assert_mode(Mode::Auto, out);
  out = Mode::Mhz160;
  TEST_ASSERT_FALSE(power::cpu_mode_from_setting("", out));
  TEST_ASSERT_FALSE(power::cpu_mode_from_setting("AUTO", out));
  TEST_ASSERT_FALSE(power::cpu_mode_from_setting("2400", out));
  TEST_ASSERT_FALSE(power::cpu_mode_from_setting(nullptr, out));
  assert_mode(Mode::Mhz160, out);
}

// Lower-power order 80 < auto < 160 < 240, both argument orders; an unknown value never wins.
void test_lower_power_cpu_order()
{
  assert_mode(Mode::Mhz80, power::lower_power_cpu(Mode::Mhz80, Mode::Auto));
  assert_mode(Mode::Mhz80, power::lower_power_cpu(Mode::Auto, Mode::Mhz80));
  assert_mode(Mode::Auto, power::lower_power_cpu(Mode::Auto, Mode::Mhz160));
  assert_mode(Mode::Auto, power::lower_power_cpu(Mode::Mhz240, Mode::Auto));
  assert_mode(Mode::Mhz160, power::lower_power_cpu(Mode::Mhz240, Mode::Mhz160));
  assert_mode(Mode::Mhz240, power::lower_power_cpu(Mode::Mhz240, Mode::Mhz240));
  assert_mode(Mode::Mhz240, power::lower_power_cpu(static_cast<Mode>(0xFF), Mode::Mhz240));
  assert_mode(Mode::Mhz80, power::lower_power_cpu(Mode::Mhz80, static_cast<Mode>(0xFF)));
}

// The setting replaces the active clock and caps the screen-off one; the pixel clocks stay.
void test_with_cpu_setting_clock_sets()
{
  const Mode settings_[] = {Mode::Mhz80, Mode::Mhz160, Mode::Mhz240, Mode::Auto};
  const Mode off_want[] = {Mode::Mhz80, Mode::Auto, Mode::Auto, Mode::Auto};
  for (int i = 0; i < 4; ++i)
  {
    const power::ScreenProfileConfig c = power::with_cpu_setting(clock_cfg(), settings_[i]);
    assert_mode(settings_[i], c.active_cpu);
    assert_mode(off_want[i], c.screen_off_cpu);
    TEST_ASSERT_EQUAL_UINT32(15000000u, c.active_pclk_hz);
    TEST_ASSERT_EQUAL_UINT32(4300000u, c.screen_off_pclk_hz);
  }
}

// Transition table: every setting x screen state x boost gives the wanted clock (boost = the setting, as the
// active clock); from that clock no further step is wanted.
void test_cpu_step_table_for_every_setting()
{
  struct Row
  {
    Mode setting;
    power::State state;
    bool boost;
    Mode want;
  };
  const Row rows[] = {
      {Mode::Mhz80, power::State::Active, false, Mode::Mhz80},
      {Mode::Mhz80, power::State::Active, true, Mode::Mhz80},
      {Mode::Mhz80, power::State::ScreenOff, false, Mode::Mhz80},
      {Mode::Mhz80, power::State::ScreenOff, true, Mode::Mhz80},
      {Mode::Mhz160, power::State::Active, false, Mode::Mhz160},
      {Mode::Mhz160, power::State::Active, true, Mode::Mhz160},
      {Mode::Mhz160, power::State::ScreenOff, false, Mode::Auto},
      {Mode::Mhz160, power::State::ScreenOff, true, Mode::Mhz160},
      {Mode::Mhz240, power::State::Active, false, Mode::Mhz240},
      {Mode::Mhz240, power::State::Active, true, Mode::Mhz240},
      {Mode::Mhz240, power::State::ScreenOff, false, Mode::Auto},
      {Mode::Mhz240, power::State::ScreenOff, true, Mode::Mhz240},
      {Mode::Auto, power::State::Active, false, Mode::Auto},
      {Mode::Auto, power::State::Active, true, Mode::Auto},
      {Mode::Auto, power::State::ScreenOff, false, Mode::Auto},
      {Mode::Auto, power::State::ScreenOff, true, Mode::Auto},
  };
  for (const Row &r : rows)
  {
    const power::ScreenProfileConfig c = power::with_cpu_setting(clock_cfg(), r.setting);
    // From a clock that differs from every wanted one (an unknown value) a step to `want` is wanted.
    Mode out = Mode::Mhz160;
    TEST_ASSERT_TRUE(power::cpu_step(r.state, r.boost, static_cast<Mode>(0xFF), c, out));
    assert_mode(r.want, out);
    TEST_ASSERT_FALSE(power::cpu_step(r.state, r.boost, r.want, c, out));
  }
}

// Backlight retry (Z-866): a failed write is retried after the period, not before it, not while a wake delay is
// pending and not when the wanted level is in effect; the period is wrap-safe.
void test_backlight_retry_due()
{
  TEST_ASSERT_FALSE(power::backlight_retry_due(true, false, false, 1099, 1000, 100));
  TEST_ASSERT_TRUE(power::backlight_retry_due(true, false, false, 1100, 1000, 100));
  TEST_ASSERT_TRUE(power::backlight_retry_due(false, true, false, 1101, 1000, 100));
  TEST_ASSERT_FALSE(power::backlight_retry_due(true, false, true, 5000, 1000, 100));
  TEST_ASSERT_FALSE(power::backlight_retry_due(true, true, false, 5000, 1000, 100));
  TEST_ASSERT_FALSE(power::backlight_retry_due(false, false, false, 5000, 1000, 100));
  TEST_ASSERT_TRUE(power::backlight_retry_due(true, false, false, 50, UINT32_MAX - 49, 100));
  TEST_ASSERT_FALSE(power::backlight_retry_due(true, false, false, 48, UINT32_MAX - 49, 100));
}

// Pending module-output request (Z-866): both levels round-trip, None holds no request and leaves `on` unchanged.
void test_pending_backlight_round_trip()
{
  bool on = false;
  TEST_ASSERT_TRUE(power::pending_backlight_level(power::pending_backlight(true), on));
  TEST_ASSERT_TRUE(on);
  TEST_ASSERT_TRUE(power::pending_backlight_level(power::pending_backlight(false), on));
  TEST_ASSERT_FALSE(on);
  on = true;
  TEST_ASSERT_FALSE(power::pending_backlight_level(power::PendingBacklight::None, on));
  TEST_ASSERT_TRUE(on);
}

// Runs every test of the power policy.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_screen_turns_off_after_timeout);
  RUN_TEST(test_activity_postpones_screen_off);
  RUN_TEST(test_activity_wakes_screen);
  RUN_TEST(test_zero_timeout_never_turns_off);
  RUN_TEST(test_deep_sleep_after_screen_off_when_auto);
  RUN_TEST(test_deep_sleep_requires_auto_flag);
  RUN_TEST(test_both_transitions_in_one_update_when_late);
  RUN_TEST(test_deep_sleep_is_terminal);
  RUN_TEST(test_manual_requests);
  RUN_TEST(test_inhibit_blocks_transitions_and_requests);
  RUN_TEST(test_releasing_last_inhibit_restarts_timers);
  RUN_TEST(test_wake_is_allowed_while_inhibited);
  RUN_TEST(test_ota_verify_blocks_only_deep_sleep);
  RUN_TEST(test_releasing_ota_verify_restarts_only_deep_sleep_timer);
  RUN_TEST(test_ota_verify_with_other_inhibit_blocks_screen);
  RUN_TEST(test_grenton_inhibit_blocks_only_deep_sleep);
  RUN_TEST(test_releasing_grenton_inhibit_restarts_only_deep_sleep_timer);
  RUN_TEST(test_start_in_screen_off_after_timer_wake);
  RUN_TEST(test_initial_deep_sleep_is_coerced_to_active);
  RUN_TEST(test_millis_wraparound);
  RUN_TEST(test_ms_until_next_transition);
  RUN_TEST(test_config_change_restarts_counting);
  RUN_TEST(test_backlight_channel_only_change_requests);
  RUN_TEST(test_backlight_last_event_wins);
  RUN_TEST(test_external_backlight_is_the_only_control);
  RUN_TEST(test_releasing_external_backlight_restores_policy);
  RUN_TEST(test_external_backlight_respects_screen_inhibit);
  RUN_TEST(test_backlight_channel_exclusive_sync);
  RUN_TEST(test_screen_profile_active);
  RUN_TEST(test_screen_profile_screen_off);
  RUN_TEST(test_screen_profile_deep_sleep);
  RUN_TEST(test_screen_profile_uses_distinct_fields);
  RUN_TEST(test_profile_steps_all_fields_differ);
  RUN_TEST(test_profile_steps_none_when_equal);
  RUN_TEST(test_profile_steps_only_changed_fields);
  RUN_TEST(test_profile_steps_no_panel_cpu_only);
  RUN_TEST(test_profile_steps_wifi_power_save);
  RUN_TEST(test_profile_steps_wifi_only_on_change);
  RUN_TEST(test_cpu_boost_raises_screen_off_clock);
  RUN_TEST(test_cpu_boost_off_lowers_screen_off_clock);
  RUN_TEST(test_cpu_boost_blocks_lowering);
  RUN_TEST(test_cpu_boost_no_change_while_active);
  RUN_TEST(test_cpu_step_follows_state_without_boost);
  RUN_TEST(test_cpu_mode_from_setting);
  RUN_TEST(test_lower_power_cpu_order);
  RUN_TEST(test_with_cpu_setting_clock_sets);
  RUN_TEST(test_cpu_step_table_for_every_setting);
  RUN_TEST(test_cpu_screen_off_gives_auto);
  RUN_TEST(test_cpu_boost_in_auto_gives_active);
  RUN_TEST(test_wake_backlight_delay);
  RUN_TEST(test_screen_off_delay_without_display_is_never);
  RUN_TEST(test_start_state_screen_off_only_with_display);
  RUN_TEST(test_lcd_frame_us_at_15mhz);
  RUN_TEST(test_lcd_frame_us_at_screen_off_clock);
  RUN_TEST(test_lcd_frame_us_zero_pclk);
  RUN_TEST(test_apply_inhibit_sets_wanted_keeps_unmanaged);
  RUN_TEST(test_apply_inhibit_release_restarts_timer);
  RUN_TEST(test_apply_inhibit_unchanged_is_no_op);
  RUN_TEST(test_backlight_retry_due);
  RUN_TEST(test_pending_backlight_round_trip);
  return UNITY_END();
}

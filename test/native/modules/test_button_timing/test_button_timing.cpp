// Tests of the shared CLU button timing (lib/modules/button_timing): ROUND_INT_TO rounding, OnHold
// ticks, release classification with the DIN and PANEL_BUTTON thresholds and the replay
// rules of a state-change report (order of events, same value with and without INITIALIZED), the TF-Bus
// DIN gate and the InputType inversion.
// Run: bash .claude/skills/openclu-coding/test.sh test_button_timing

#include "button_timing.h"

#include <unity.h>

#include <cstdint>

using grenton::button_timing::Channel;
using grenton::button_timing::Event;
using grenton::button_timing::kDefaultHoldDelayMs;
using grenton::button_timing::kDinParams;
using grenton::button_timing::kPanelButtonParams;
using grenton::button_timing::kTimerStepMs;
using grenton::button_timing::Params;
using grenton::button_timing::ReportPlan;
using grenton::button_timing::classify_release;
using grenton::button_timing::plan_state_change;
using grenton::button_timing::round_to_step;
using grenton::button_timing::tick;

namespace
{

// Runs `ticks` timer steps on a pressed channel with the given hold features; returns how
// many of them fired OnHold.
int run_ticks(Channel &channel, int ticks, std::int64_t delay, std::int64_t interval)
{
  int holds = 0;
  for (int i = 0; i < ticks; ++i)
  {
    holds += tick(channel, true, delay, interval) ? 1 : 0;
  }
  return holds;
}

// Classifies a release with the counter set to `counter_ms`.
Event classify_at(std::uint32_t counter_ms, const Params &params)
{
  Channel channel;
  channel.counter_ms = counter_ms;
  return classify_release(channel, params);
}

// Renders a plan as text: V0/V1 = OnValueChange with its argument, N = OnSwitchOn,
// F = OnSwitchOff, S = OnShortPress, L = OnLongPress, C = OnClick, H = OnHold.
void render(const ReportPlan &plan, char (&out)[32])
{
  std::size_t n = 0;
  for (std::uint8_t i = 0; i < plan.count && n + 2 < sizeof out; ++i)
  {
    switch (plan.steps[i].event)
    {
    case Event::OnValueChange:
      out[n++] = 'V';
      out[n++] = static_cast<char>('0' + plan.steps[i].value);
      break;
    case Event::OnSwitchOn:
      out[n++] = 'N';
      break;
    case Event::OnSwitchOff:
      out[n++] = 'F';
      break;
    case Event::OnShortPress:
      out[n++] = 'S';
      break;
    case Event::OnLongPress:
      out[n++] = 'L';
      break;
    case Event::OnHold:
      out[n++] = 'H';
      break;
    case Event::OnClick:
      out[n++] = 'C';
      break;
    }
  }
  out[n] = '\0';
}

// Asserts the rendered plan and its store flag.
void expect_plan(const ReportPlan &plan, bool store, const char *expected)
{
  char out[32] = {};
  render(plan, out);
  TEST_ASSERT_EQUAL_STRING(expected, out);
  TEST_ASSERT_EQUAL(store, plan.store);
}

} // namespace

// Unity hook: nothing to prepare.
void setUp()
{
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// ROUND_INT_TO: multiples stay, below half rounds down, half and above rounds up.
void test_round_to_step_positive()
{
  TEST_ASSERT_EQUAL_UINT32(1000u, round_to_step(1000));
  TEST_ASSERT_EQUAL_UINT32(100u, round_to_step(149));
  TEST_ASSERT_EQUAL_UINT32(200u, round_to_step(150));
  TEST_ASSERT_EQUAL_UINT32(100u, round_to_step(50));
  TEST_ASSERT_EQUAL_UINT32(0u, round_to_step(49));
  TEST_ASSERT_EQUAL_UINT32(0u, round_to_step(0));
}

// ROUND_INT_TO with negative values: signed truncation, then taken as uint32 (-1 and -50 give
// 0, -151 and -200 give -100, -251 gives -200, as uint32).
void test_round_to_step_negative_wraps_like_clu()
{
  TEST_ASSERT_EQUAL_UINT32(0u, round_to_step(-1));
  TEST_ASSERT_EQUAL_UINT32(0u, round_to_step(-50));
  TEST_ASSERT_EQUAL_UINT32(static_cast<std::uint32_t>(-100), round_to_step(-151));
  TEST_ASSERT_EQUAL_UINT32(static_cast<std::uint32_t>(-100), round_to_step(-200));
  TEST_ASSERT_EQUAL_UINT32(static_cast<std::uint32_t>(-200), round_to_step(-251));
}

// tick: a released channel does not count and never fires.
void test_tick_released_does_nothing()
{
  Channel channel;
  TEST_ASSERT_FALSE(tick(channel, false, 0, 0));
  TEST_ASSERT_EQUAL_UINT32(0u, channel.counter_ms);
}

// tick: OnHold first at the rounded HoldDelay (900 ms nothing, 1000 ms fires).
void test_tick_hold_first_at_delay()
{
  Channel channel;
  TEST_ASSERT_EQUAL_INT(0, run_ticks(channel, 9, kDefaultHoldDelayMs, 500));
  TEST_ASSERT_TRUE(tick(channel, true, kDefaultHoldDelayMs, 500));
}

// tick: after the delay OnHold repeats every rounded HoldInterval (500: at 1000, 1500, 2000).
void test_tick_hold_repeats_every_interval()
{
  Channel channel;
  TEST_ASSERT_EQUAL_INT(3, run_ticks(channel, 20, kDefaultHoldDelayMs, 500));
  TEST_ASSERT_EQUAL_INT(1, run_ticks(channel, 5, kDefaultHoldDelayMs, 500));
}

// tick: an interval rounding to 0 fires only once.
void test_tick_hold_zero_interval_fires_once()
{
  Channel channel;
  TEST_ASSERT_EQUAL_INT(1, run_ticks(channel, 50, kDefaultHoldDelayMs, 40));
}

// tick: a negative HoldDelay rounds to a huge uint32, so OnHold never fires (unsigned BCC).
void test_tick_hold_negative_delay_never_fires()
{
  Channel channel;
  TEST_ASSERT_EQUAL_INT(0, run_ticks(channel, 100, -200, 500));
}

// tick: a negative HoldInterval gives a huge divisor; only the first hit matches.
void test_tick_hold_negative_interval_fires_once()
{
  Channel channel;
  TEST_ASSERT_EQUAL_INT(1, run_ticks(channel, 50, kDefaultHoldDelayMs, -200));
}

// DIN thresholds: counter 750 → OnClick, 751 → OnShortPress (>= 751, 0x9959a).
void test_din_short_threshold()
{
  TEST_ASSERT_EQUAL(Event::OnClick, classify_at(750, kDinParams));
  TEST_ASSERT_EQUAL(Event::OnShortPress, classify_at(751, kDinParams));
  TEST_ASSERT_EQUAL(Event::OnShortPress, classify_at(752, kDinParams));
}

// DIN in timer steps: 700 ms → OnClick, 800 ms → OnShortPress.
void test_din_short_threshold_in_steps()
{
  Channel channel;
  run_ticks(channel, 7, kDefaultHoldDelayMs, 500);
  TEST_ASSERT_EQUAL(Event::OnClick, classify_release(channel, kDinParams));
  run_ticks(channel, 8, kDefaultHoldDelayMs, 500);
  TEST_ASSERT_EQUAL(Event::OnShortPress, classify_release(channel, kDinParams));
}

// PANEL_BUTTON thresholds: counter 500 → OnClick, 501 → OnShortPress (> 500, 0x9bd52).
void test_panel_button_short_threshold()
{
  TEST_ASSERT_EQUAL(Event::OnClick, classify_at(500, kPanelButtonParams));
  TEST_ASSERT_EQUAL(Event::OnShortPress, classify_at(501, kPanelButtonParams));
  TEST_ASSERT_EQUAL(Event::OnShortPress, classify_at(600, kPanelButtonParams));
}

// Long threshold for both classes: 2000 → OnShortPress, 2001 → OnLongPress (> 2000).
void test_long_threshold_both_classes()
{
  TEST_ASSERT_EQUAL(Event::OnShortPress, classify_at(2000, kDinParams));
  TEST_ASSERT_EQUAL(Event::OnLongPress, classify_at(2001, kDinParams));
  TEST_ASSERT_EQUAL(Event::OnLongPress, classify_at(2100, kDinParams));
  TEST_ASSERT_EQUAL(Event::OnShortPress, classify_at(2000, kPanelButtonParams));
  TEST_ASSERT_EQUAL(Event::OnLongPress, classify_at(2001, kPanelButtonParams));
}

// classify_release clears the counter.
void test_classify_release_clears_counter()
{
  Channel channel;
  channel.counter_ms = 3000;
  classify_release(channel, kDinParams);
  TEST_ASSERT_EQUAL_UINT32(0u, channel.counter_ms);
}

// Parameters: defaults of the two classes.
void test_params_defaults()
{
  TEST_ASSERT_EQUAL_UINT32(500u, kDinParams.default_hold_interval_ms);
  TEST_ASSERT_EQUAL_UINT32(100u, kPanelButtonParams.default_hold_interval_ms);
  TEST_ASSERT_TRUE(kDinParams.same_zero_needs_initialized);
  TEST_ASSERT_FALSE(kPanelButtonParams.same_zero_needs_initialized);
  TEST_ASSERT_EQUAL_UINT32(1000u, kDefaultHoldDelayMs);
  TEST_ASSERT_EQUAL_UINT32(100u, kTimerStepMs);
}

// Press: OnValueChange(1) then OnSwitchOn; the channel becomes initialized.
void test_plan_press_order()
{
  Channel channel;
  expect_plan(plan_state_change(channel, kDinParams, false, true), true, "V1N");
  TEST_ASSERT_TRUE(channel.initialized);
}

// Release: OnValueChange(0) → class event → OnSwitchOff (not OnSwitchOff before the class).
void test_plan_release_order()
{
  Channel channel;
  channel.counter_ms = 300;
  expect_plan(plan_state_change(channel, kDinParams, true, false), true, "V0CF");
  channel.counter_ms = 900;
  expect_plan(plan_state_change(channel, kDinParams, true, false), true, "V0SF");
  channel.counter_ms = 2100;
  expect_plan(plan_state_change(channel, kPanelButtonParams, true, false), true, "V0LF");
}

// Same value 1: release events (class from the counter) then press events.
void test_plan_same_one_replays_release_then_press()
{
  Channel channel;
  channel.counter_ms = 800;
  expect_plan(plan_state_change(channel, kDinParams, true, true), true, "V0SFV1N");
  TEST_ASSERT_EQUAL_UINT32(0u, channel.counter_ms);
}

// DIN, same value 0, not initialized: nothing, nothing stored, still not initialized.
void test_plan_din_same_zero_not_initialized_is_silent()
{
  Channel channel;
  expect_plan(plan_state_change(channel, kDinParams, false, false), false, "");
  TEST_ASSERT_FALSE(channel.initialized);
}

// DIN, same value 0, initialized: press (1) then release (0) of length 0 → OnClick.
void test_plan_din_same_zero_initialized_replays_press()
{
  Channel channel;
  channel.initialized = true;
  expect_plan(plan_state_change(channel, kDinParams, false, false), true, "V1NV0CF");
}

// PANEL_BUTTON, same value 0: always replays the press, initialized or not.
void test_plan_panel_button_same_zero_always_replays()
{
  Channel channel;
  expect_plan(plan_state_change(channel, kPanelButtonParams, false, false), true, "V1NV0CF");
}

// TF-Bus gate truth table: 0→0 nothing, 0→1 report, 1→1 nothing, 1→0 report.
void test_gate_truth_table()
{
  std::uint32_t last = 0;
  TEST_ASSERT_FALSE(grenton::button_timing::tfbus_din_gate(last, 0, false));
  TEST_ASSERT_TRUE(grenton::button_timing::tfbus_din_gate(last, 0, true));
  TEST_ASSERT_EQUAL_UINT32(1u, last);
  TEST_ASSERT_FALSE(grenton::button_timing::tfbus_din_gate(last, 0, true));
  TEST_ASSERT_TRUE(grenton::button_timing::tfbus_din_gate(last, 0, false));
  TEST_ASSERT_EQUAL_UINT32(0u, last);
}

// The masked bit of DIN 3 is 8; after a reset (0) a first 0 gives nothing; idx 32 masks to 0 (ARM LSL).
void test_gate_index_mask_and_reset()
{
  std::uint32_t last = 0;
  TEST_ASSERT_TRUE(grenton::button_timing::tfbus_din_gate(last, 3, true));
  TEST_ASSERT_EQUAL_UINT32(8u, last);
  last = 0;
  TEST_ASSERT_FALSE(grenton::button_timing::tfbus_din_gate(last, 3, false));
  TEST_ASSERT_FALSE(grenton::button_timing::tfbus_din_gate(last, 32, true));
}

// InputType 1 stores ~x & 1: 0 → 1, 1 → 0, 8 (DIN 3 on) → 1 (CLU quirk).
void test_input_type_inverts_stored_bit()
{
  std::uint32_t last = 0;
  grenton::button_timing::tfbus_input_type_inverts(last);
  TEST_ASSERT_EQUAL_UINT32(1u, last);
  grenton::button_timing::tfbus_input_type_inverts(last);
  TEST_ASSERT_EQUAL_UINT32(0u, last);
  last = 8u;
  grenton::button_timing::tfbus_input_type_inverts(last);
  TEST_ASSERT_EQUAL_UINT32(1u, last);
}

// value_now: InputType 0 keeps the level, 1 and other values invert it.
void test_din_value_now()
{
  TEST_ASSERT_TRUE(grenton::button_timing::din_value_now(0, true));
  TEST_ASSERT_FALSE(grenton::button_timing::din_value_now(0, false));
  TEST_ASSERT_FALSE(grenton::button_timing::din_value_now(1, true));
  TEST_ASSERT_TRUE(grenton::button_timing::din_value_now(2, false));
}

// Unity entry point.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_round_to_step_positive);
  RUN_TEST(test_round_to_step_negative_wraps_like_clu);
  RUN_TEST(test_tick_released_does_nothing);
  RUN_TEST(test_tick_hold_first_at_delay);
  RUN_TEST(test_tick_hold_repeats_every_interval);
  RUN_TEST(test_tick_hold_zero_interval_fires_once);
  RUN_TEST(test_tick_hold_negative_delay_never_fires);
  RUN_TEST(test_tick_hold_negative_interval_fires_once);
  RUN_TEST(test_din_short_threshold);
  RUN_TEST(test_din_short_threshold_in_steps);
  RUN_TEST(test_panel_button_short_threshold);
  RUN_TEST(test_long_threshold_both_classes);
  RUN_TEST(test_classify_release_clears_counter);
  RUN_TEST(test_params_defaults);
  RUN_TEST(test_plan_press_order);
  RUN_TEST(test_plan_release_order);
  RUN_TEST(test_plan_same_one_replays_release_then_press);
  RUN_TEST(test_plan_din_same_zero_not_initialized_is_silent);
  RUN_TEST(test_plan_din_same_zero_initialized_replays_press);
  RUN_TEST(test_plan_panel_button_same_zero_always_replays);
  RUN_TEST(test_gate_truth_table);
  RUN_TEST(test_gate_index_mask_and_reset);
  RUN_TEST(test_input_type_inverts_stored_bit);
  RUN_TEST(test_din_value_now);
  return UNITY_END();
}

// Native tests of the module Inertion filter (lib/modules/din_module_filter): the byte the CLU sends, the window
// tables of IO_MODULE_DIN_8 2.0.2 and DIGITAL_IN_FM 1.1.4 (with A-42 and I-12), rise/fall timing, the IO8 refill
// and the DFM window grow, and the power-up states on the module grid; the windows on the 10 ms pin sample grid
// (operator 2026-10-19, Z-752; 10 ms 2026-10-20, Z-770; A-108), the press edges and lengths of 700/800/1000/2100 ms
// presses within one grid period of the module's, and the effect of a sample late within the 40 ms tolerance.
// Run: bash .claude/skills/openclu-coding/test.sh test_din_module_filter

#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>

#include "din_module_filter.h"

using din_module_filter::FilterKind;
using din_module_filter::ModuleFilter;

namespace
{

// Pin sample period of every board (board limit pin_sample_ms, 10 ms operator 2026-10-20, Z-770).
constexpr std::uint8_t kGridMs = 10;
// Module grid of `kind` (the filter steps exactly like the module there).
std::uint8_t module_ms(FilterKind kind)
{
  return din_module_filter::module_period_ms(kind);
}

// Window of an Inertion value in ms as the CLU sends it.
std::uint8_t io8_window(double inertion)
{
  return din_module_filter::window_samples(FilterKind::Io8, din_module_filter::inertia_byte(inertion));
}

// Same for DIGITAL_IN_FM.
std::uint8_t dfm_window(double inertion)
{
  return din_module_filter::window_samples(FilterKind::DigitalInFm, din_module_filter::inertia_byte(inertion));
}

// Feeds `count` samples of `level`; returns how many of them changed the output.
int feed(ModuleFilter &f, bool level, int count)
{
  int changes = 0;
  for (int i = 0; i < count; ++i)
  {
    changes += f.sample(level) ? 1 : 0;
  }
  return changes;
}

// IO8 filter after power-up, settled at 0, with Inertion `inertion`.
ModuleFilter io8_at_zero(double inertion)
{
  ModuleFilter f;
  f.reset_power_up(FilterKind::Io8, module_ms(FilterKind::Io8));
  feed(f, false, 2);
  f.set_inertia(din_module_filter::inertia_byte(inertion));
  return f;
}

// Times of the filter output rise and fall (ms, -1 = none) for a press of `press_ms` from `t0` (1 ms resolution),
// sampled every `sample_ms` from `phase_ms` with Inertion byte `byte` of `kind`: power-up, settled at 0, then the byte.
void press_edges(FilterKind kind, std::uint8_t byte, std::uint8_t sample_ms, std::int32_t phase_ms, std::int32_t t0,
                 std::int32_t press_ms, std::int32_t &rise, std::int32_t &fall)
{
  ModuleFilter f;
  f.reset_power_up(kind, sample_ms);
  // Longer than the DFM power-up window on every grid (25 module samples).
  feed(f, false, 30);
  f.set_inertia(byte);
  feed(f, false, 30);
  rise = -1;
  fall = -1;
  for (std::int32_t t = phase_ms; t < t0 + press_ms + 400; t += sample_ms)
  {
    const bool active = t >= t0 && t < t0 + press_ms;
    if (f.sample(active))
    {
      (f.output() ? rise : fall) = t;
    }
  }
}

// Largest difference (ms) between the pin sample grid and the module grid for one kind and byte over every press start
// within a grid period and every module sampling phase: rise, fall and the filtered press length.
std::int32_t worst_grid_error(FilterKind kind, std::uint8_t byte, std::int32_t press_ms)
{
  std::int32_t worst = 0;
  const std::uint8_t mod = module_ms(kind);
  for (std::int32_t start = 0; start < kGridMs; ++start)
  {
    for (std::int32_t mod_phase = 0; mod_phase < mod; ++mod_phase)
    {
      const std::int32_t t0 = 1000 + start;
      std::int32_t rise_m = 0;
      std::int32_t fall_m = 0;
      std::int32_t rise_g = 0;
      std::int32_t fall_g = 0;
      press_edges(kind, byte, mod, mod_phase, t0, press_ms, rise_m, fall_m);
      press_edges(kind, byte, kGridMs, 0, t0, press_ms, rise_g, fall_g);
      TEST_ASSERT_TRUE(rise_m >= 0 && fall_m >= 0 && rise_g >= 0 && fall_g >= 0);
      const std::int32_t errs[] = {std::abs(rise_g - rise_m), std::abs(fall_g - fall_m),
                                   std::abs((fall_g - rise_g) - (fall_m - rise_m))};
      for (const std::int32_t e : errs)
      {
        worst = e > worst ? e : worst;
      }
    }
  }
  return worst;
}

// Times of the filter output rise and fall (ms, -1 = none) on the pin sample grid for a press of `press_ms` from
// `t0`, like press_edges(), but the first sample due at or after `late_at` is taken `late_ms` late and the grid
// restarts from it (the cluplug pass late within the tolerance, Z-770).
void press_edges_late(FilterKind kind, std::uint8_t byte, std::int32_t t0, std::int32_t press_ms, std::int32_t late_at,
                      std::int32_t late_ms, std::int32_t &rise, std::int32_t &fall)
{
  ModuleFilter f;
  f.reset_power_up(kind, kGridMs);
  feed(f, false, 30);
  f.set_inertia(byte);
  feed(f, false, 30);
  rise = -1;
  fall = -1;
  bool delayed = false;
  for (std::int32_t t = 0; t < t0 + press_ms + 400; t += kGridMs)
  {
    if (!delayed && t >= late_at)
    {
      t += late_ms;
      delayed = true;
    }
    const bool active = t >= t0 && t < t0 + press_ms;
    if (f.sample(active))
    {
      (f.output() ? rise : fall) = t;
    }
  }
}

} // namespace

// Unity hooks (no shared state).
void setUp() {}
void tearDown() {}

// The byte: uint32 cut like __aeabi_d2uiz, / 10, one byte.
void test_inertia_byte()
{
  TEST_ASSERT_EQUAL_UINT8(0, din_module_filter::inertia_byte(0.0));
  TEST_ASSERT_EQUAL_UINT8(0, din_module_filter::inertia_byte(9.9));
  TEST_ASSERT_EQUAL_UINT8(0, din_module_filter::inertia_byte(-60.0));
  TEST_ASSERT_EQUAL_UINT8(0, din_module_filter::inertia_byte(std::nan("")));
  TEST_ASSERT_EQUAL_UINT8(50, din_module_filter::inertia_byte(500.0));
  TEST_ASSERT_EQUAL_UINT8(255, din_module_filter::inertia_byte(2559.0));
  TEST_ASSERT_EQUAL_UINT8(0, din_module_filter::inertia_byte(2560.0));
  // UINT32_MAX / 10 = 429496729 = 0x1999 9999 → byte 0x99.
  TEST_ASSERT_EQUAL_UINT8(0x99, din_module_filter::inertia_byte(1e12));
}

// IO8 table: 0-9 → 2, 10-49 → 1 (A-42 instead of the module's stuck output), 50 → 1, 100 → 2, 500 → 10,
// 1050 → 21, 1100 and 2559 → 21 (I-12), 2560 wraps to 2.
void test_io8_window_table()
{
  TEST_ASSERT_EQUAL_UINT8(2, io8_window(0));
  TEST_ASSERT_EQUAL_UINT8(2, io8_window(9));
  TEST_ASSERT_EQUAL_UINT8(1, io8_window(10));
  TEST_ASSERT_EQUAL_UINT8(1, io8_window(30));
  TEST_ASSERT_EQUAL_UINT8(1, io8_window(49));
  TEST_ASSERT_EQUAL_UINT8(1, io8_window(50));
  TEST_ASSERT_EQUAL_UINT8(1, io8_window(99));
  TEST_ASSERT_EQUAL_UINT8(2, io8_window(100));
  TEST_ASSERT_EQUAL_UINT8(10, io8_window(500));
  TEST_ASSERT_EQUAL_UINT8(21, io8_window(1050));
  TEST_ASSERT_EQUAL_UINT8(21, io8_window(1100));
  TEST_ASSERT_EQUAL_UINT8(21, io8_window(2559));
  TEST_ASSERT_EQUAL_UINT8(2, io8_window(2560));
}

// DFM table by the byte k: 0 -> 25, 1 -> 5, 10 -> 50, 11 -> 50 (110 > 100), 25 -> 50, 26 -> 2 (260 wraps to
// 4 ms), 35 -> 47 (94 ms), 36 -> 50 (104), 50 -> 50 (244), Inertion 2560 -> byte 0 -> 25; Inertion 80 -> 40 and
// 300 -> 22.
void test_dfm_window_table()
{
  const std::uint8_t k[] = {0, 1, 10, 11, 25, 26, 35, 36, 50};
  const std::uint8_t n[] = {25, 5, 50, 50, 50, 2, 47, 50, 50};
  for (std::size_t i = 0; i < sizeof k; ++i)
  {
    TEST_ASSERT_EQUAL_UINT8(n[i], din_module_filter::window_samples(FilterKind::DigitalInFm, k[i]));
  }
  TEST_ASSERT_EQUAL_UINT8(25, dfm_window(2560));
  TEST_ASSERT_EQUAL_UINT8(40, dfm_window(80));
  TEST_ASSERT_EQUAL_UINT8(22, dfm_window(300));
}

// Sample periods of the module grids.
void test_sample_periods()
{
  TEST_ASSERT_EQUAL_UINT8(5, din_module_filter::module_period_ms(FilterKind::Io8));
  TEST_ASSERT_EQUAL_UINT8(2, din_module_filter::module_period_ms(FilterKind::DigitalInFm));
}

// IO8 Inertion 500: 9 active samples give no rise, the 10th does; one inactive sample falls at once.
void test_io8_500_rise_and_fall()
{
  ModuleFilter f = io8_at_zero(500);
  TEST_ASSERT_EQUAL_INT(0, feed(f, true, 9));
  TEST_ASSERT_FALSE(f.output());
  TEST_ASSERT_TRUE(f.sample(true));
  TEST_ASSERT_TRUE(f.output());
  TEST_ASSERT_TRUE(f.sample(false));
  TEST_ASSERT_FALSE(f.output());
}

// IO8 Inertion 500: a 40 ms pulse (8 samples) is dropped.
void test_io8_short_pulse_dropped()
{
  ModuleFilter f = io8_at_zero(500);
  TEST_ASSERT_EQUAL_INT(0, feed(f, true, 8));
  TEST_ASSERT_EQUAL_INT(0, feed(f, false, 20));
  TEST_ASSERT_FALSE(f.output());
}

// IO8: a new Inertion during a pending rise refills with the output 0, so the rise starts again.
void test_io8_set_inertia_restarts_rise()
{
  ModuleFilter f = io8_at_zero(500);
  feed(f, true, 9);
  f.set_inertia(din_module_filter::inertia_byte(500));
  TEST_ASSERT_EQUAL_INT(0, feed(f, true, 9));
  TEST_ASSERT_TRUE(f.sample(true));
}

// IO8: a refill with output 1 keeps the output at 1 (no false edge).
void test_io8_refill_keeps_one()
{
  ModuleFilter f = io8_at_zero(0);
  feed(f, true, 2);
  TEST_ASSERT_TRUE(f.output());
  f.set_inertia(din_module_filter::inertia_byte(500));
  TEST_ASSERT_FALSE(f.sample(true));
  TEST_ASSERT_TRUE(f.output());
}

// IO8 Inertion 30 (A-42): one active sample rises (the module would stay at 1 for ever).
void test_io8_small_inertion_single_sample()
{
  ModuleFilter f = io8_at_zero(30);
  TEST_ASSERT_TRUE(f.sample(true));
  TEST_ASSERT_TRUE(f.sample(false));
  TEST_ASSERT_TRUE(f.sample(true));
}

// IO8 power-up: output 1 and a cleared window, so the first sample reports 0; the default window is 2 samples.
void test_io8_power_up()
{
  ModuleFilter f;
  f.reset_power_up(FilterKind::Io8, module_ms(FilterKind::Io8));
  TEST_ASSERT_TRUE(f.output());
  TEST_ASSERT_TRUE(f.sample(true));
  TEST_ASSERT_FALSE(f.output());
  TEST_ASSERT_TRUE(f.sample(true));
  TEST_ASSERT_TRUE(f.output());
}

// IO8 Inertion 1050 (21 samples): position 20 is the padding byte, not refilled, used as a window sample.
void test_io8_window_21()
{
  ModuleFilter f = io8_at_zero(1050);
  TEST_ASSERT_EQUAL_INT(0, feed(f, true, 20));
  TEST_ASSERT_TRUE(f.sample(true));
}

// DFM Inertion 500 (byte 50 → 100 ms, 50 samples): rise on the 50th active sample.
void test_dfm_500_rise()
{
  ModuleFilter f;
  f.reset_power_up(FilterKind::DigitalInFm, module_ms(FilterKind::DigitalInFm));
  feed(f, false, 25);
  f.set_inertia(50);
  TEST_ASSERT_EQUAL_INT(0, feed(f, true, 49));
  TEST_ASSERT_TRUE(f.sample(true));
  TEST_ASSERT_TRUE(f.sample(false));
}

// DFM Inertion 80 (40 samples, a multiple of 8): rises after 40 samples (A-42; the module never would).
void test_dfm_multiple_of_eight_works()
{
  ModuleFilter f;
  f.reset_power_up(FilterKind::DigitalInFm, module_ms(FilterKind::DigitalInFm));
  feed(f, false, 25);
  f.set_inertia(8);
  TEST_ASSERT_EQUAL_INT(0, feed(f, true, 39));
  TEST_ASSERT_TRUE(f.sample(true));
}

// DFM window grow 25 → 50: the new positions repeat the old samples, so 25 active samples before the change
// leave a window full of 1 and the output rises on the next active sample.
void test_dfm_grow_repeats_old_samples()
{
  ModuleFilter f;
  f.reset_power_up(FilterKind::DigitalInFm, module_ms(FilterKind::DigitalInFm));
  feed(f, false, 25);
  TEST_ASSERT_EQUAL_INT(1, feed(f, true, 25));
  TEST_ASSERT_TRUE(f.output());
  f.set_inertia(50);
  TEST_ASSERT_FALSE(f.sample(true));
  TEST_ASSERT_TRUE(f.output());
}

// DFM power-up: level 0 and no change before the first full window (25 samples); that window sets the level
// without a change; later changes are reported.
void test_dfm_power_up_settles_silently()
{
  ModuleFilter f;
  f.reset_power_up(FilterKind::DigitalInFm, module_ms(FilterKind::DigitalInFm));
  TEST_ASSERT_EQUAL_INT(0, feed(f, true, 25));
  TEST_ASSERT_TRUE(f.output());
  TEST_ASSERT_TRUE(f.sample(false));
}

// Grid windows: the module window time over the grid period, rounded up, at least 1, at most 63; the module grid
// itself and sample_ms 0 keep the module window.
void test_grid_window_table()
{
  TEST_ASSERT_EQUAL_UINT8(1, din_module_filter::grid_window(FilterKind::Io8, 1, kGridMs));
  TEST_ASSERT_EQUAL_UINT8(1, din_module_filter::grid_window(FilterKind::Io8, 2, kGridMs));
  TEST_ASSERT_EQUAL_UINT8(2, din_module_filter::grid_window(FilterKind::Io8, 3, kGridMs));
  TEST_ASSERT_EQUAL_UINT8(2, din_module_filter::grid_window(FilterKind::Io8, 4, kGridMs));
  TEST_ASSERT_EQUAL_UINT8(3, din_module_filter::grid_window(FilterKind::Io8, 5, kGridMs));
  TEST_ASSERT_EQUAL_UINT8(5, din_module_filter::grid_window(FilterKind::Io8, 10, kGridMs));
  TEST_ASSERT_EQUAL_UINT8(10, din_module_filter::grid_window(FilterKind::Io8, 20, kGridMs));
  TEST_ASSERT_EQUAL_UINT8(11, din_module_filter::grid_window(FilterKind::Io8, 21, kGridMs));
  TEST_ASSERT_EQUAL_UINT8(5, din_module_filter::grid_window(FilterKind::DigitalInFm, 25, kGridMs));
  TEST_ASSERT_EQUAL_UINT8(10, din_module_filter::grid_window(FilterKind::DigitalInFm, 50, kGridMs));
  TEST_ASSERT_EQUAL_UINT8(1, din_module_filter::grid_window(FilterKind::DigitalInFm, 4, kGridMs));
  TEST_ASSERT_EQUAL_UINT8(1, din_module_filter::grid_window(FilterKind::DigitalInFm, 5, kGridMs));
  TEST_ASSERT_EQUAL_UINT8(2, din_module_filter::grid_window(FilterKind::DigitalInFm, 6, kGridMs));
  TEST_ASSERT_EQUAL_UINT8(3, din_module_filter::grid_window(FilterKind::Io8, 10, 20));
  TEST_ASSERT_EQUAL_UINT8(6, din_module_filter::grid_window(FilterKind::Io8, 21, 20));
  TEST_ASSERT_EQUAL_UINT8(1, din_module_filter::grid_window(FilterKind::DigitalInFm, 0, kGridMs));
  TEST_ASSERT_EQUAL_UINT8(10, din_module_filter::grid_window(FilterKind::Io8, 10, 5));
  TEST_ASSERT_EQUAL_UINT8(10, din_module_filter::grid_window(FilterKind::Io8, 10, 0));
  TEST_ASSERT_EQUAL_UINT8(63, din_module_filter::grid_window(FilterKind::DigitalInFm, 50, 1));
}

// Power-up on the 10 ms grid: IO8 window 1 (10 ms), DFM window 5 (50 ms) and silent until 5 samples; the grid is
// kept by the filter.
void test_grid_power_up()
{
  ModuleFilter io8;
  io8.reset_power_up(FilterKind::Io8, kGridMs);
  TEST_ASSERT_EQUAL_UINT8(1, io8.window());
  TEST_ASSERT_EQUAL_UINT8(kGridMs, io8.sample_ms());
  TEST_ASSERT_TRUE(io8.output());
  TEST_ASSERT_TRUE(io8.sample(false));
  TEST_ASSERT_TRUE(io8.sample(true));
  ModuleFilter dfm;
  dfm.reset_power_up(FilterKind::DigitalInFm, kGridMs);
  TEST_ASSERT_EQUAL_UINT8(5, dfm.window());
  TEST_ASSERT_EQUAL_INT(0, feed(dfm, true, 4));
  TEST_ASSERT_FALSE(dfm.output());
  TEST_ASSERT_EQUAL_INT(0, feed(dfm, true, 1));
  TEST_ASSERT_TRUE(dfm.output());
  TEST_ASSERT_TRUE(dfm.sample(false));
}

// 10 ms grid, IO8 Inertion 500 (byte 50: 10 module samples, 50 ms): 5 samples; 4 active give no rise, the 5th does,
// one inactive falls; the 105 ms window (Inertion 1050) has 11 samples and its last one is not refilled (I-12 on the
// grid).
void test_grid_io8_windows()
{
  ModuleFilter f;
  f.reset_power_up(FilterKind::Io8, kGridMs);
  feed(f, false, 2);
  f.set_inertia(din_module_filter::inertia_byte(500));
  TEST_ASSERT_EQUAL_UINT8(5, f.window());
  TEST_ASSERT_EQUAL_INT(0, feed(f, true, 4));
  TEST_ASSERT_TRUE(f.sample(true));
  TEST_ASSERT_TRUE(f.sample(false));
  f.set_inertia(din_module_filter::inertia_byte(1050));
  TEST_ASSERT_EQUAL_UINT8(11, f.window());
  TEST_ASSERT_EQUAL_INT(0, feed(f, true, 10));
  TEST_ASSERT_TRUE(f.sample(true));
}

// 10 ms grid, DFM Inertion 500 (100 ms): 10 samples; the grow from the 5-sample power-up window repeats old samples.
void test_grid_dfm_windows()
{
  ModuleFilter f;
  f.reset_power_up(FilterKind::DigitalInFm, kGridMs);
  feed(f, false, 5);
  f.set_inertia(50);
  TEST_ASSERT_EQUAL_UINT8(10, f.window());
  TEST_ASSERT_EQUAL_INT(0, feed(f, true, 9));
  TEST_ASSERT_TRUE(f.sample(true));
}

// Button presses of 700, 800, 1000 and 2100 ms (the OnClick / OnShortPress border 751, HoldDelay 1000 and the
// OnLongPress border 2000 of the CLU, button_timing.h) through the filter on the 10 ms grid: for every OM Inertion
// (0-500 ms, bytes 0-50) of both modules, every press start within a grid period and every module sampling phase, the
// rise, the fall and the filtered press length differ from the module grid's by at most one grid period (worst 9 ms
// at 10 ms), so each threshold is reached within one sample period of the module.
void test_grid_press_thresholds_within_one_period()
{
  const std::int32_t presses[] = {700, 800, 1000, 2100};
  const FilterKind kinds[] = {FilterKind::Io8, FilterKind::DigitalInFm};
  std::int32_t worst = 0;
  for (const FilterKind kind : kinds)
  {
    for (std::uint8_t byte = 0; byte <= 50; ++byte)
    {
      for (const std::int32_t press : presses)
      {
        const std::int32_t e = worst_grid_error(kind, byte, press);
        worst = e > worst ? e : worst;
      }
    }
  }
  TEST_ASSERT_LESS_OR_EQUAL_INT32(kGridMs, worst);
}

// A sample late by the whole tolerance (30 ms past due, 40 ms between two reads, Z-770) anywhere around the rise or
// the fall of a 700/800/1000/2100 ms press, for every OM Inertion of both modules and every press start within a
// grid period: each edge and the press length move from the on-time grid's by at most the lateness (30 ms; with the
// grid's own error of up to 9 ms against the module, under 40 ms), so a press 40 ms or more from a CLU border (751,
// 1000, 2000) stays on its side.
void test_grid_late_sample_within_tolerance()
{
  constexpr std::int32_t kLateMs = 3 * kGridMs;
  const std::int32_t presses[] = {700, 800, 1000, 2100};
  const FilterKind kinds[] = {FilterKind::Io8, FilterKind::DigitalInFm};
  std::int32_t worst = 0;
  for (const FilterKind kind : kinds)
  {
    for (std::uint8_t byte = 0; byte <= 50; byte += 5)
    {
      for (const std::int32_t press : presses)
      {
        for (std::int32_t start = 0; start < kGridMs; start += 3)
        {
          const std::int32_t t0 = 1000 + start;
          std::int32_t rise_g = 0;
          std::int32_t fall_g = 0;
          press_edges(kind, byte, kGridMs, 0, t0, press, rise_g, fall_g);
          const std::int32_t edges[] = {rise_g, fall_g};
          for (const std::int32_t edge : edges)
          {
            for (std::int32_t at = edge - 6 * kGridMs; at <= edge; at += kGridMs / 2)
            {
              std::int32_t rise_l = 0;
              std::int32_t fall_l = 0;
              press_edges_late(kind, byte, t0, press, at, kLateMs, rise_l, fall_l);
              TEST_ASSERT_TRUE(rise_l >= 0 && fall_l >= 0);
              const std::int32_t errs[] = {std::abs(rise_l - rise_g), std::abs(fall_l - fall_g),
                                           std::abs((fall_l - rise_l) - (fall_g - rise_g))};
              for (const std::int32_t e : errs)
              {
                worst = e > worst ? e : worst;
              }
            }
          }
        }
      }
    }
  }
  TEST_ASSERT_LESS_OR_EQUAL_INT32(kLateMs, worst);
  TEST_ASSERT_GREATER_THAN_INT32(0, worst);
}

// Unity entry point.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_inertia_byte);
  RUN_TEST(test_io8_window_table);
  RUN_TEST(test_dfm_window_table);
  RUN_TEST(test_sample_periods);
  RUN_TEST(test_io8_500_rise_and_fall);
  RUN_TEST(test_io8_short_pulse_dropped);
  RUN_TEST(test_io8_set_inertia_restarts_rise);
  RUN_TEST(test_io8_refill_keeps_one);
  RUN_TEST(test_io8_small_inertion_single_sample);
  RUN_TEST(test_io8_power_up);
  RUN_TEST(test_io8_window_21);
  RUN_TEST(test_dfm_500_rise);
  RUN_TEST(test_dfm_multiple_of_eight_works);
  RUN_TEST(test_dfm_grow_repeats_old_samples);
  RUN_TEST(test_dfm_power_up_settles_silently);
  RUN_TEST(test_grid_window_table);
  RUN_TEST(test_grid_power_up);
  RUN_TEST(test_grid_io8_windows);
  RUN_TEST(test_grid_dfm_windows);
  RUN_TEST(test_grid_press_thresholds_within_one_period);
  RUN_TEST(test_grid_late_sample_within_tolerance);
  return UNITY_END();
}

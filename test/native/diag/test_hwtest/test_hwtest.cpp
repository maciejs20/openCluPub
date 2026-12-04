// Native tests of the full hardware test decisions (lib/diag/diag_hwtest, Z-1016): step plan, patterns, chunk size,
// progress, verdicts and the job state machine.
// Run: bash .claude/skills/openclu-coding/test.sh test_hwtest
#include <unity.h>

#include <cstdint>
#include <cstring>

#include "hwtest_model.h"

using namespace hwtest_model;

namespace
{

constexpr Features kNone{false, false, false, false, false};
constexpr Features kAll{true, true, true, true, true};

} // namespace

// Resets nothing: the tests keep no shared state.
void setUp() {}

// Nothing to clean up.
void tearDown() {}

// A board without optional parts runs the five common steps in order.
void test_plan_minimal()
{
  const Plan p = plan(kNone);
  TEST_ASSERT_EQUAL_UINT8(5, p.count);
  TEST_ASSERT_EQUAL(Step::CluPause, p.steps[0]);
  TEST_ASSERT_EQUAL(Step::InternalRam, p.steps[1]);
  TEST_ASSERT_EQUAL(Step::Flash, p.steps[2]);
  TEST_ASSERT_EQUAL(Step::AppImage, p.steps[3]);
  TEST_ASSERT_EQUAL(Step::Partitions, p.steps[4]);
}

// A board with every part runs all ten steps in order.
void test_plan_full()
{
  const Plan p = plan(kAll);
  const Step want[] = {Step::CluPause, Step::InternalRam, Step::Psram, Step::Flash,  Step::AppImage,
                       Step::Partitions, Step::I2c,       Step::Rtc,   Step::EthPhy, Step::OneWire};
  TEST_ASSERT_EQUAL_UINT8(10, p.count);
  for (std::size_t i = 0; i < 10; ++i)
  {
    TEST_ASSERT_EQUAL(want[i], p.steps[i]);
  }
}

// Each optional feature adds exactly its own step.
void test_plan_single_features()
{
  TEST_ASSERT_EQUAL(Step::Psram, plan({true, false, false, false, false}).steps[2]);
  TEST_ASSERT_EQUAL(Step::I2c, plan({false, true, false, false, false}).steps[5]);
  TEST_ASSERT_EQUAL(Step::Rtc, plan({false, false, true, false, false}).steps[5]);
  TEST_ASSERT_EQUAL(Step::EthPhy, plan({false, false, false, true, false}).steps[5]);
  TEST_ASSERT_EQUAL(Step::OneWire, plan({false, false, false, false, true}).steps[5]);
  TEST_ASSERT_EQUAL_UINT8(6, plan({false, false, false, false, true}).count);
}

// API names of steps, verdicts and states.
void test_names()
{
  TEST_ASSERT_EQUAL_STRING("clu_pause", step_name(Step::CluPause));
  TEST_ASSERT_EQUAL_STRING("ram", step_name(Step::InternalRam));
  TEST_ASSERT_EQUAL_STRING("psram", step_name(Step::Psram));
  TEST_ASSERT_EQUAL_STRING("flash", step_name(Step::Flash));
  TEST_ASSERT_EQUAL_STRING("app_image", step_name(Step::AppImage));
  TEST_ASSERT_EQUAL_STRING("partitions", step_name(Step::Partitions));
  TEST_ASSERT_EQUAL_STRING("i2c", step_name(Step::I2c));
  TEST_ASSERT_EQUAL_STRING("rtc", step_name(Step::Rtc));
  TEST_ASSERT_EQUAL_STRING("ethernet_phy", step_name(Step::EthPhy));
  TEST_ASSERT_EQUAL_STRING("onewire", step_name(Step::OneWire));
  TEST_ASSERT_EQUAL_STRING("?", step_name(static_cast<Step>(99)));
  TEST_ASSERT_EQUAL_STRING("pass", verdict_name(Verdict::Pass));
  TEST_ASSERT_EQUAL_STRING("warn", verdict_name(Verdict::Warn));
  TEST_ASSERT_EQUAL_STRING("fail", verdict_name(Verdict::Fail));
  TEST_ASSERT_EQUAL_STRING("?", verdict_name(static_cast<Verdict>(9)));
  TEST_ASSERT_EQUAL_STRING("idle", state_name(State::Idle));
  TEST_ASSERT_EQUAL_STRING("running", state_name(State::Running));
  TEST_ASSERT_EQUAL_STRING("done", state_name(State::Done));
  TEST_ASSERT_EQUAL_STRING("?", state_name(static_cast<State>(9)));
}

// The three patterns write the exact words.
void test_pattern_words()
{
  TEST_ASSERT_EQUAL_HEX32(0x55555555u, pattern_word(Pattern::Fives, 0x1000, 3));
  TEST_ASSERT_EQUAL_HEX32(0xAAAAAAAAu, pattern_word(Pattern::Tens, 0x1000, 3));
  TEST_ASSERT_EQUAL_HEX32(0x100Cu, pattern_word(Pattern::Address, 0x1000, 3));
}

// A filled block checks without errors under every pattern.
void test_fill_and_check_clean()
{
  std::uint32_t buf[16];
  for (std::uint8_t k = 0; k < kPatternCount; ++k)
  {
    const auto pat = static_cast<Pattern>(k);
    fill(buf, 16, pat, 0x3FC80000u);
    TEST_ASSERT_EQUAL_size_t(0, count_errors(buf, 16, pat, 0x3FC80000u));
  }
}

// Every damaged word counts once; a check with another base counts address errors.
void test_check_counts_errors()
{
  std::uint32_t buf[8];
  fill(buf, 8, Pattern::Tens, 0);
  buf[0] ^= 1u;
  buf[7] = 0;
  TEST_ASSERT_EQUAL_size_t(2, count_errors(buf, 8, Pattern::Tens, 0));
  fill(buf, 8, Pattern::Address, 0x100);
  TEST_ASSERT_EQUAL_size_t(8, count_errors(buf, 8, Pattern::Address, 0x200));
  TEST_ASSERT_EQUAL_size_t(0, count_errors(buf, 0, Pattern::Address, 0x200));
}

// Chunk size: limited by the free bytes over the reserve, the largest block and the maximum; boundaries of the
// reserve and of the minimum.
void test_next_chunk()
{
  TEST_ASSERT_EQUAL_size_t(4096, next_chunk(100000, 50000, 10000, 4096, 1024));
  TEST_ASSERT_EQUAL_size_t(2000, next_chunk(100000, 2002, 10000, 4096, 1024));
  TEST_ASSERT_EQUAL_size_t(1500, next_chunk(11500, 50000, 10000, 4096, 1024));
  TEST_ASSERT_EQUAL_size_t(0, next_chunk(10000, 50000, 10000, 4096, 1024));
  TEST_ASSERT_EQUAL_size_t(0, next_chunk(9000, 50000, 10000, 4096, 1024));
  TEST_ASSERT_EQUAL_size_t(1024, next_chunk(11024, 50000, 10000, 4096, 1024));
  TEST_ASSERT_EQUAL_size_t(0, next_chunk(11023, 50000, 10000, 4096, 1024));
}

// Progress: start 0, inside a step proportional, capped at 99 while running, 100 at the end.
void test_progress()
{
  TEST_ASSERT_EQUAL_UINT8(0, progress(0, 4, 0, 0));
  TEST_ASSERT_EQUAL_UINT8(25, progress(1, 4, 0, 0));
  TEST_ASSERT_EQUAL_UINT8(37, progress(1, 4, 50, 100));
  TEST_ASSERT_EQUAL_UINT8(50, progress(1, 4, 200, 100));
  TEST_ASSERT_EQUAL_UINT8(99, progress(3, 4, 100, 100));
  TEST_ASSERT_EQUAL_UINT8(100, progress(4, 4, 0, 0));
  TEST_ASSERT_EQUAL_UINT8(100, progress(0, 0, 0, 0));
}

// Count verdict: nothing tested or any error fails.
void test_count_verdict()
{
  TEST_ASSERT_EQUAL(Verdict::Pass, count_verdict(1, 0));
  TEST_ASSERT_EQUAL(Verdict::Fail, count_verdict(0, 0));
  TEST_ASSERT_EQUAL(Verdict::Fail, count_verdict(10, 1));
}

// PSRAM verdict: a chip below the variant fails (boundary at equal), otherwise the count verdict.
void test_psram_verdict()
{
  TEST_ASSERT_EQUAL(Verdict::Fail, psram_verdict(8191, 8192, 100, 0));
  TEST_ASSERT_EQUAL(Verdict::Pass, psram_verdict(8192, 8192, 100, 0));
  TEST_ASSERT_EQUAL(Verdict::Fail, psram_verdict(8193, 8192, 100, 1));
  TEST_ASSERT_EQUAL(Verdict::Fail, psram_verdict(8192, 8192, 0, 0));
}

// I2C verdict: broken scan fails, empty bus warns, any address passes.
void test_i2c_verdict()
{
  TEST_ASSERT_EQUAL(Verdict::Fail, i2c_verdict(false, 3));
  TEST_ASSERT_EQUAL(Verdict::Warn, i2c_verdict(true, 0));
  TEST_ASSERT_EQUAL(Verdict::Pass, i2c_verdict(true, 1));
}

// RTC verdict: silent chip fails, invalid time warns.
void test_rtc_verdict()
{
  TEST_ASSERT_EQUAL(Verdict::Fail, rtc_verdict(false, true));
  TEST_ASSERT_EQUAL(Verdict::Warn, rtc_verdict(true, false));
  TEST_ASSERT_EQUAL(Verdict::Pass, rtc_verdict(true, true));
}

// 1-Wire verdict: no bus or all ok passes, one bus short warns.
void test_onewire_verdict()
{
  TEST_ASSERT_EQUAL(Verdict::Pass, onewire_verdict(0, 0));
  TEST_ASSERT_EQUAL(Verdict::Pass, onewire_verdict(2, 2));
  TEST_ASSERT_EQUAL(Verdict::Warn, onewire_verdict(2, 1));
}

// Start from idle runs the plan; a second start while running is refused and changes nothing.
void test_start_once()
{
  Job job;
  TEST_ASSERT_TRUE(start(job, kNone, 100));
  TEST_ASSERT_EQUAL(State::Running, job.state);
  TEST_ASSERT_EQUAL(Step::CluPause, current(job));
  skip_step(job, 150);
  TEST_ASSERT_FALSE(start(job, kAll, 200));
  TEST_ASSERT_EQUAL_UINT8(5, job.steps.count);
  TEST_ASSERT_EQUAL_UINT8(1, job.index);
  TEST_ASSERT_EQUAL_UINT32(100, job.started_ms);
}

// A full run: results in order, the worst verdict overall, Done with its duration; a restart after Done clears it.
void test_run_to_done_and_restart()
{
  Job job;
  start(job, kNone, 1000);
  job.done = 5;
  job.total = 10;
  skip_step(job, 1100);
  TEST_ASSERT_EQUAL_UINT32(0, job.done);
  TEST_ASSERT_EQUAL_UINT32(0, job.total);
  finish_step(job, Verdict::Pass, "ram ok", 1200);
  finish_step(job, Verdict::Warn, "flash", 1300);
  finish_step(job, Verdict::Pass, nullptr, 1400);
  TEST_ASSERT_EQUAL(State::Running, job.state);
  finish_step(job, Verdict::Pass, "p", 1500);
  TEST_ASSERT_EQUAL(State::Done, job.state);
  TEST_ASSERT_EQUAL_UINT32(500, job.duration_ms);
  TEST_ASSERT_EQUAL(Verdict::Warn, job.overall);
  TEST_ASSERT_EQUAL_UINT8(4, job.result_count);
  TEST_ASSERT_EQUAL(Step::InternalRam, job.results[0].step);
  TEST_ASSERT_EQUAL_STRING("ram ok", job.results[0].detail);
  TEST_ASSERT_EQUAL(Step::Flash, job.results[1].step);
  TEST_ASSERT_EQUAL_STRING("", job.results[2].detail);
  TEST_ASSERT_EQUAL(Step::CluPause, current(job));
  // Ignored after Done.
  finish_step(job, Verdict::Fail, "x", 1600);
  skip_step(job, 1600);
  TEST_ASSERT_EQUAL_UINT8(4, job.result_count);
  TEST_ASSERT_EQUAL(Verdict::Warn, job.overall);
  TEST_ASSERT_TRUE(start(job, kAll, 2000));
  TEST_ASSERT_EQUAL_UINT8(0, job.result_count);
  TEST_ASSERT_EQUAL(Verdict::Pass, job.overall);
}

// A fail is never lowered by a later pass; a long detail is cut to fit.
void test_overall_keeps_worst_and_cuts_detail()
{
  Job job;
  start(job, kNone, 0);
  skip_step(job, 0);
  char longtext[200];
  std::memset(longtext, 'x', sizeof longtext - 1);
  longtext[sizeof longtext - 1] = '\0';
  finish_step(job, Verdict::Fail, longtext, 1);
  finish_step(job, Verdict::Pass, "ok", 2);
  TEST_ASSERT_EQUAL(Verdict::Fail, job.overall);
  TEST_ASSERT_EQUAL_size_t(kDetailCap - 1, std::strlen(job.results[0].detail));
}

// Z-1026/Z-1031: the test window is the run and less than `after_ms` after its end; none before the first end.
void test_in_test_window_boundaries()
{
  using hwtest_model::in_test_window;
  TEST_ASSERT_TRUE(in_test_window(true, 0, 5000, 10000));
  TEST_ASSERT_FALSE(in_test_window(false, 0, 5000, 10000));
  TEST_ASSERT_TRUE(in_test_window(false, 1000, 10999, 10000));
  TEST_ASSERT_FALSE(in_test_window(false, 1000, 11000, 10000));
  TEST_ASSERT_FALSE(in_test_window(false, 1000, 11001, 10000));
}

// The window after an end just before the clock wrap still holds after the wrap.
void test_in_test_window_across_wrap()
{
  TEST_ASSERT_TRUE(hwtest_model::in_test_window(false, 0xFFFFF000u, 0x00000100u, 10000));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_plan_minimal);
  RUN_TEST(test_plan_full);
  RUN_TEST(test_plan_single_features);
  RUN_TEST(test_names);
  RUN_TEST(test_pattern_words);
  RUN_TEST(test_fill_and_check_clean);
  RUN_TEST(test_check_counts_errors);
  RUN_TEST(test_next_chunk);
  RUN_TEST(test_progress);
  RUN_TEST(test_count_verdict);
  RUN_TEST(test_psram_verdict);
  RUN_TEST(test_i2c_verdict);
  RUN_TEST(test_rtc_verdict);
  RUN_TEST(test_onewire_verdict);
  RUN_TEST(test_start_once);
  RUN_TEST(test_run_to_done_and_restart);
  RUN_TEST(test_overall_keeps_worst_and_cuts_detail);
  RUN_TEST(test_in_test_window_boundaries);
  RUN_TEST(test_in_test_window_across_wrap);
  return UNITY_END();
}

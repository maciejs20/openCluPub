// Native tests of the time-windowed burst of dropped CLU frames (lib/clu/grenton_task_loop/src/drop_burst.h, Z-1027).
// Run: bash .claude/skills/openclu-coding/test.sh test_drop_burst

#include <unity.h>

#include "drop_burst.h"

using grenton::task_loop::DropBurst;

namespace
{
// Window of the tests; the firmware value is cfg::kCluDropBurstWindowMs.
constexpr std::uint32_t kWindow = 60000;

// Records `n` drops `step_ms` apart starting at `start_ms`; returns the time of the last one.
std::uint32_t drops(DropBurst &b, std::uint32_t n, std::uint32_t start_ms, std::uint32_t step_ms)
{
  std::uint32_t t = start_ms;
  for (std::uint32_t i = 0; i < n; ++i)
  {
    t = start_ms + i * step_ms;
    b.on_drop(t);
  }
  return t;
}
} // namespace

// Unity hooks (no shared state).
void setUp() {}
void tearDown() {}

// No drop: no burst.
void test_no_drop_reads_zero()
{
  const DropBurst b(kWindow);
  TEST_ASSERT_EQUAL_UINT32(0, b.open_burst(1000));
}

// 20 drops each 1 s apart form one burst of 20.
void test_drops_inside_window_add_up()
{
  DropBurst b(kWindow);
  const std::uint32_t last = drops(b, 20, 1000, 1000);
  TEST_ASSERT_EQUAL_UINT32(20, b.open_burst(last));
}

// Gap one below the window: the drop still extends the burst.
void test_gap_below_window_extends()
{
  DropBurst b(kWindow);
  const std::uint32_t last = drops(b, 2, 0, kWindow - 1);
  TEST_ASSERT_EQUAL_UINT32(2, b.open_burst(last));
}

// Gap exactly the window: the drop starts a new burst at 1.
void test_gap_at_window_starts_new_burst()
{
  DropBurst b(kWindow);
  const std::uint32_t last = drops(b, 2, 0, kWindow);
  TEST_ASSERT_EQUAL_UINT32(1, b.open_burst(last));
}

// Gap above the window: the drop starts a new burst at 1; drops hours apart never add up.
void test_gap_above_window_starts_new_burst()
{
  DropBurst b(kWindow);
  const std::uint32_t last = drops(b, 25, 0, 3600000);
  TEST_ASSERT_EQUAL_UINT32(1, b.open_burst(last));
}

// Reading: the burst reads its count one below the window after the last drop, 0 at and above it.
void test_open_burst_ends_after_quiet_window()
{
  DropBurst b(kWindow);
  const std::uint32_t last = drops(b, 20, 500, 10);
  TEST_ASSERT_EQUAL_UINT32(20, b.open_burst(last + kWindow - 1));
  TEST_ASSERT_EQUAL_UINT32(0, b.open_burst(last + kWindow));
  TEST_ASSERT_EQUAL_UINT32(0, b.open_burst(last + kWindow + 1));
}

// A handled frame ends the burst; the next drop starts a second burst at 1.
void test_handled_frame_ends_burst()
{
  DropBurst b(kWindow);
  const std::uint32_t last = drops(b, 20, 0, 10);
  b.on_handled();
  TEST_ASSERT_EQUAL_UINT32(0, b.open_burst(last));
  b.on_drop(last + 10);
  TEST_ASSERT_EQUAL_UINT32(1, b.open_burst(last + 10));
}

// A second burst after a quiet window counts from 1 again and reaches 20 on its own.
void test_second_burst_counts_from_one()
{
  DropBurst b(kWindow);
  const std::uint32_t first = drops(b, 15, 0, 100);
  const std::uint32_t last = drops(b, 20, first + kWindow, 100);
  TEST_ASSERT_EQUAL_UINT32(20, b.open_burst(last));
}

// The clock wraps at 2^32 ms: a burst across the wrap still adds up.
void test_burst_across_clock_wrap()
{
  DropBurst b(kWindow);
  b.on_drop(0xFFFFFF00u);
  b.on_drop(0x00000100u);
  TEST_ASSERT_EQUAL_UINT32(2, b.open_burst(0x00000200u));
}

// Unity runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_no_drop_reads_zero);
  RUN_TEST(test_drops_inside_window_add_up);
  RUN_TEST(test_gap_below_window_extends);
  RUN_TEST(test_gap_at_window_starts_new_burst);
  RUN_TEST(test_gap_above_window_starts_new_burst);
  RUN_TEST(test_open_burst_ends_after_quiet_window);
  RUN_TEST(test_handled_frame_ends_burst);
  RUN_TEST(test_second_burst_counts_from_one);
  RUN_TEST(test_burst_across_clock_wrap);
  return UNITY_END();
}

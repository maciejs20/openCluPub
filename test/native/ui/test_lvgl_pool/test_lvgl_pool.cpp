// Native tests of the LVGL own pool growth decision (lib/ui/ui_lvgl_pool, 0.2.14).
// Run: bash .claude/skills/openclu-coding/test.sh test_lvgl_pool
#include <unity.h>

#include "lvgl_pool.h"

using lvgl_pool::Step;

namespace
{
// The firmware limits (cfg::kLvglPool*, kLvglChunkRetryMs): 64 KB low water, 128 KB chunks, 6 chunks, 10 s retry.
constexpr lvgl_pool::Limits kLimits{64u * 1024u, 128u * 1024u, 6, 10000};
// No failed chunk.
constexpr lvgl_pool::ChunkFailure kNoFail{};
} // namespace

// Unity hooks: no shared state.
void setUp() {}
void tearDown() {}

// At or above the low-water mark nothing happens, whatever the chunk count.
void test_no_step_at_or_above_low_water()
{
  TEST_ASSERT_EQUAL(Step::None, lvgl_pool::next_step(64u * 1024u, 0, kLimits, kNoFail));
  TEST_ASSERT_EQUAL(Step::None, lvgl_pool::next_step(200000, 6, kLimits, kNoFail));
}

// One byte below the mark a chunk is added while chunks remain.
void test_add_chunk_below_low_water()
{
  TEST_ASSERT_EQUAL(Step::AddChunk, lvgl_pool::next_step(64u * 1024u - 1u, 0, kLimits, kNoFail));
  TEST_ASSERT_EQUAL(Step::AddChunk, lvgl_pool::next_step(0, 5, kLimits, kNoFail));
}

// With all chunks added the pool reports its limit instead of growing.
void test_at_limit_after_max_chunks()
{
  TEST_ASSERT_EQUAL(Step::AtLimit, lvgl_pool::next_step(1000, 6, kLimits, kNoFail));
  TEST_ASSERT_EQUAL(Step::AtLimit, lvgl_pool::next_step(1000, 7, kLimits, kNoFail));
}

// A failed chunk waits for the retry (below the delay), is tried again at and after it, and a success clears it.
void test_failed_chunk_retried_after_delay()
{
  lvgl_pool::ChunkFailure f{true, 0};
  TEST_ASSERT_EQUAL(Step::Wait, lvgl_pool::next_step(1000, 2, kLimits, f));
  f.since_ms = 9999;
  TEST_ASSERT_EQUAL(Step::Wait, lvgl_pool::next_step(1000, 2, kLimits, f));
  f.since_ms = 10000;
  TEST_ASSERT_EQUAL(Step::AddChunk, lvgl_pool::next_step(1000, 2, kLimits, f));
  f.since_ms = 10001;
  TEST_ASSERT_EQUAL(Step::AddChunk, lvgl_pool::next_step(1000, 2, kLimits, f));
  // The retry succeeded: the firmware clears the failure, the next step follows the free bytes again.
  f = lvgl_pool::ChunkFailure{};
  TEST_ASSERT_EQUAL(Step::AddChunk, lvgl_pool::next_step(1000, 3, kLimits, f));
  TEST_ASSERT_EQUAL(Step::None, lvgl_pool::next_step(200000, 3, kLimits, f));
}

// A failed chunk with enough free memory needs nothing; at the chunk limit the limit is reported first.
void test_failed_chunk_none_and_limit()
{
  const lvgl_pool::ChunkFailure f{true, 0};
  TEST_ASSERT_EQUAL(Step::None, lvgl_pool::next_step(64u * 1024u, 2, kLimits, f));
  TEST_ASSERT_EQUAL(Step::AtLimit, lvgl_pool::next_step(1000, 6, kLimits, f));
}

// Total = initial + chunks * chunk; a value past 32 bits is clamped.
void test_total_bytes()
{
  TEST_ASSERT_EQUAL_UINT32(256u * 1024u, lvgl_pool::total_bytes(256u * 1024u, 128u * 1024u, 0));
  TEST_ASSERT_EQUAL_UINT32(1024u * 1024u, lvgl_pool::total_bytes(256u * 1024u, 128u * 1024u, 6));
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, lvgl_pool::total_bytes(UINT32_MAX, 1, 1));
}

// Runs the suite.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_no_step_at_or_above_low_water);
  RUN_TEST(test_add_chunk_below_low_water);
  RUN_TEST(test_at_limit_after_max_chunks);
  RUN_TEST(test_failed_chunk_retried_after_delay);
  RUN_TEST(test_failed_chunk_none_and_limit);
  RUN_TEST(test_total_bytes);
  return UNITY_END();
}

// Native tests of the save retry with backoff (lib/clu/grenton_task_loop/src/save_retry.h, Z-154).
// Run: bash .claude/skills/openclu-coding/test.sh test_save_retry

#include <unity.h>

#include "save_retry.h"

using grenton::task_loop::SaveRetry;

// Unity hooks (no shared state).
void setUp() {}
void tearDown() {}

// Without a failure every pass may save.
void test_due_without_failure()
{
  SaveRetry retry(5000);
  TEST_ASSERT_TRUE(retry.due(0));
  TEST_ASSERT_TRUE(retry.due(123));
  TEST_ASSERT_FALSE(retry.failing());
}

// After a failure the next attempt waits exactly the backoff: 4999 ms not due, 5000 ms due.
void test_failure_waits_for_backoff()
{
  SaveRetry retry(5000);
  retry.note_failure(1000);
  TEST_ASSERT_FALSE(retry.due(1000));
  TEST_ASSERT_FALSE(retry.due(5999));
  TEST_ASSERT_TRUE(retry.due(6000));
  TEST_ASSERT_TRUE(retry.failing());
}

// The failure is reported once per episode; a success ends it (reported once) and the next failure is
// a new episode.
void test_failure_logged_once_per_episode()
{
  SaveRetry retry(5000);
  TEST_ASSERT_TRUE(retry.note_failure(0));
  TEST_ASSERT_FALSE(retry.note_failure(5000));
  TEST_ASSERT_FALSE(retry.note_failure(10000));
  TEST_ASSERT_TRUE(retry.note_success());
  TEST_ASSERT_FALSE(retry.failing());
  TEST_ASSERT_FALSE(retry.note_success());
  TEST_ASSERT_TRUE(retry.note_failure(20000));
}

// Each failed retry restarts the backoff from its own time.
void test_failed_retry_restarts_backoff()
{
  SaveRetry retry(5000);
  retry.note_failure(0);
  retry.note_failure(5000);
  TEST_ASSERT_FALSE(retry.due(9999));
  TEST_ASSERT_TRUE(retry.due(10000));
}

// The backoff is wrap-safe across the 32-bit millisecond counter.
void test_backoff_across_clock_wrap()
{
  SaveRetry retry(5000);
  retry.note_failure(0xFFFFF000u);
  TEST_ASSERT_FALSE(retry.due(0x00000000u));
  TEST_ASSERT_TRUE(retry.due(0x00000388u));
}

// Test runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_due_without_failure);
  RUN_TEST(test_failure_waits_for_backoff);
  RUN_TEST(test_failure_logged_once_per_episode);
  RUN_TEST(test_failed_retry_restarts_backoff);
  RUN_TEST(test_backoff_across_clock_wrap);
  return UNITY_END();
}

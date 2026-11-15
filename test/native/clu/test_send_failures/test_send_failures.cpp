// Native tests of the failed UDP send counter (lib/clu/grenton_task_loop/src/send_failures.h, 0.2.7).
// Run: bash .claude/skills/openclu-coding/test.sh test_send_failures

#include <cerrno>
#include <unity.h>

#include "send_failures.h"

using grenton::task_loop::SendFailures;
using grenton::task_loop::SendNote;

// Unity hooks (no shared state).
void setUp() {}
void tearDown() {}

// Successful sends log nothing and count nothing.
void test_success_without_failure_is_silent()
{
  SendFailures f;
  TEST_ASSERT_EQUAL(static_cast<int>(SendNote::None), static_cast<int>(f.on_send(true)));
  TEST_ASSERT_EQUAL(static_cast<int>(SendNote::None), static_cast<int>(f.on_send(true)));
  TEST_ASSERT_EQUAL_UINT32(0, f.total());
  TEST_ASSERT_EQUAL_UINT32(0, f.burst());
}

// A burst of 7 failures (the board log of 0.2.6 showed 4-7 per cycle): only the first is logged, all counted.
void test_burst_logs_first_failure_only()
{
  SendFailures f;
  TEST_ASSERT_EQUAL(static_cast<int>(SendNote::FirstFailure), static_cast<int>(f.on_send(false)));
  for (int i = 0; i < 6; ++i)
  {
    TEST_ASSERT_EQUAL(static_cast<int>(SendNote::None), static_cast<int>(f.on_send(false)));
  }
  TEST_ASSERT_EQUAL_UINT32(7, f.total());
  TEST_ASSERT_EQUAL_UINT32(7, f.burst());
}

// The first success after a burst is logged once with the burst size; the next success is silent.
void test_recovery_logged_once_with_count()
{
  SendFailures f;
  f.on_send(false);
  f.on_send(false);
  f.on_send(false);
  TEST_ASSERT_EQUAL(static_cast<int>(SendNote::Recovered), static_cast<int>(f.on_send(true)));
  TEST_ASSERT_EQUAL_UINT32(3, f.burst());
  TEST_ASSERT_EQUAL(static_cast<int>(SendNote::None), static_cast<int>(f.on_send(true)));
  TEST_ASSERT_EQUAL_UINT32(3, f.total());
}

// A second burst is logged again from its first failure and counts from 1; the total keeps growing.
void test_second_burst_starts_again()
{
  SendFailures f;
  f.on_send(false);
  f.on_send(false);
  f.on_send(true);
  TEST_ASSERT_EQUAL(static_cast<int>(SendNote::FirstFailure), static_cast<int>(f.on_send(false)));
  TEST_ASSERT_EQUAL_UINT32(1, f.burst());
  TEST_ASSERT_EQUAL_UINT32(3, f.total());
  TEST_ASSERT_EQUAL(static_cast<int>(SendNote::Recovered), static_cast<int>(f.on_send(true)));
  TEST_ASSERT_EQUAL_UINT32(1, f.burst());
}

// ENOMEM is retried up to the limit and no further; a limit of 0 never retries.
void test_retry_enomem_bounded()
{
  TEST_ASSERT_TRUE(grenton::task_loop::should_retry_send(ENOMEM, 0, 3));
  TEST_ASSERT_TRUE(grenton::task_loop::should_retry_send(ENOMEM, 2, 3));
  TEST_ASSERT_FALSE(grenton::task_loop::should_retry_send(ENOMEM, 3, 3));
  TEST_ASSERT_FALSE(grenton::task_loop::should_retry_send(ENOMEM, 0, 0));
}

// Other errno values (and no error) are never retried.
void test_retry_other_errno_never()
{
  TEST_ASSERT_FALSE(grenton::task_loop::should_retry_send(EHOSTUNREACH, 0, 3));
  TEST_ASSERT_FALSE(grenton::task_loop::should_retry_send(EAGAIN, 0, 3));
  TEST_ASSERT_FALSE(grenton::task_loop::should_retry_send(0, 0, 3));
}

// Unity entry point.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_success_without_failure_is_silent);
  RUN_TEST(test_burst_logs_first_failure_only);
  RUN_TEST(test_recovery_logged_once_with_count);
  RUN_TEST(test_second_burst_starts_again);
  RUN_TEST(test_retry_enomem_bounded);
  RUN_TEST(test_retry_other_errno_never);
  return UNITY_END();
}

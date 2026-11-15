// Tests of lib/clu/grenton_task_loop/volume_usage.h: the byte count of volume a: and of the CLU log kept
// without a directory walk per log line (Z-104).
// Run: bash .claude/skills/openclu-coding/test.sh test_volume_usage

#include <unity.h>

#include "volume_usage.h"

using grenton::task_loop::VolumeUsage;

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// A new counter is empty.
void test_starts_empty()
{
  const VolumeUsage u;
  TEST_ASSERT_EQUAL_UINT(0, u.total());
  TEST_ASSERT_EQUAL_UINT(0, u.log_bytes());
}

// A walk sets both numbers; appended entries grow both by the bytes written.
void test_recount_then_appends()
{
  VolumeUsage u;
  u.recounted(1000, 100);
  u.appended(7);
  u.appended(2);
  TEST_ASSERT_EQUAL_UINT(1009, u.total());
  TEST_ASSERT_EQUAL_UINT(109, u.log_bytes());
}

// Clearing the log removes exactly its size from the volume; a later entry starts from 0.
void test_truncate_then_append()
{
  VolumeUsage u;
  u.recounted(1000, 300);
  u.log_truncated();
  TEST_ASSERT_EQUAL_UINT(700, u.total());
  TEST_ASSERT_EQUAL_UINT(0, u.log_bytes());
  u.appended(4);
  TEST_ASSERT_EQUAL_UINT(704, u.total());
  TEST_ASSERT_EQUAL_UINT(4, u.log_bytes());
}

// A new walk replaces the kept numbers (e.g. after a TFTP upload of a file into a:).
void test_recount_replaces()
{
  VolumeUsage u;
  u.recounted(10, 5);
  u.appended(5);
  u.recounted(50, 0);
  TEST_ASSERT_EQUAL_UINT(50, u.total());
  TEST_ASSERT_EQUAL_UINT(0, u.log_bytes());
}

// A log size above the total (inconsistent walk) is capped, so a truncate never wraps the total.
void test_log_capped_by_total()
{
  VolumeUsage u;
  u.recounted(10, 20);
  TEST_ASSERT_EQUAL_UINT(10, u.log_bytes());
  u.log_truncated();
  TEST_ASSERT_EQUAL_UINT(0, u.total());
}

// Since 0.2.25 the store total holds a: and m: (TFTP writes to m: count against the 2 MB limit); the log, which
// lies in a:, is capped by a: alone; appends and a truncate still adjust the sum.
void test_recount_counts_m_volume()
{
  grenton::task_loop::VolumeUsage u;
  u.recounted(1000, 500, 200);
  TEST_ASSERT_EQUAL_UINT32(1500, u.total());
  TEST_ASSERT_EQUAL_UINT32(200, u.log_bytes());
  u.recounted(100, 900, 300);
  TEST_ASSERT_EQUAL_UINT32(1000, u.total());
  TEST_ASSERT_EQUAL_UINT32(100, u.log_bytes());
  u.appended(10);
  TEST_ASSERT_EQUAL_UINT32(1010, u.total());
  u.log_truncated();
  TEST_ASSERT_EQUAL_UINT32(900, u.total());
  u.recounted(0, 0, 0);
  TEST_ASSERT_EQUAL_UINT32(0, u.total());
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_starts_empty);
  RUN_TEST(test_recount_then_appends);
  RUN_TEST(test_truncate_then_append);
  RUN_TEST(test_recount_replaces);
  RUN_TEST(test_log_capped_by_total);
  RUN_TEST(test_recount_counts_m_volume);
  return UNITY_END();
}

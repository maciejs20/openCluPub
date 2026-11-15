// Native tests of lib/tfbus/tfbus_stats: bucket edges (fine, coarse, overflow), the empty histogram, min/avg/max,
// the p99.9 rank rule, the overflow percentile, the summary, reset and the counter defaults.
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_stats
#include <unity.h>

#include "tfbus_stats.h"

using namespace tfbus::stats;

void setUp() {}
void tearDown() {}

namespace
{

// Bucket counts and edges: 200 fine, 15 coarse, 1 overflow.
void test_bucket_layout()
{
  TEST_ASSERT_EQUAL_UINT32(200, kFineBuckets);
  TEST_ASSERT_EQUAL_UINT32(15, kCoarseBuckets);
  TEST_ASSERT_EQUAL_UINT32(216, kBucketCount);
  TEST_ASSERT_EQUAL_UINT32(215, kOverflowBucket);
}

// Values at and around every edge land in the right bucket.
void test_bucket_of_edges()
{
  TEST_ASSERT_EQUAL_UINT32(0, bucket_of(0));
  TEST_ASSERT_EQUAL_UINT32(0, bucket_of(24));
  TEST_ASSERT_EQUAL_UINT32(1, bucket_of(25));
  TEST_ASSERT_EQUAL_UINT32(199, bucket_of(4999));
  TEST_ASSERT_EQUAL_UINT32(200, bucket_of(5000));
  TEST_ASSERT_EQUAL_UINT32(200, bucket_of(5999));
  TEST_ASSERT_EQUAL_UINT32(201, bucket_of(6000));
  TEST_ASSERT_EQUAL_UINT32(214, bucket_of(19999));
  TEST_ASSERT_EQUAL_UINT32(215, bucket_of(20000));
  TEST_ASSERT_EQUAL_UINT32(215, bucket_of(UINT32_MAX));
}

// Upper bounds: exclusive end of each bucket; none (0) for overflow and past it.
void test_bucket_upper()
{
  TEST_ASSERT_EQUAL_UINT32(25, bucket_upper_us(0));
  TEST_ASSERT_EQUAL_UINT32(5000, bucket_upper_us(199));
  TEST_ASSERT_EQUAL_UINT32(6000, bucket_upper_us(200));
  TEST_ASSERT_EQUAL_UINT32(20000, bucket_upper_us(214));
  TEST_ASSERT_EQUAL_UINT32(0, bucket_upper_us(215));
  TEST_ASSERT_EQUAL_UINT32(0, bucket_upper_us(500));
}

// Empty statistics: every figure 0.
void test_empty()
{
  const Latency l;
  TEST_ASSERT_EQUAL_UINT32(0, l.count());
  TEST_ASSERT_EQUAL_UINT32(0, l.min_us());
  TEST_ASSERT_EQUAL_UINT32(0, l.avg_us());
  TEST_ASSERT_EQUAL_UINT32(0, l.max_us());
  TEST_ASSERT_EQUAL_UINT32(0, l.percentile(kP999));
  const Summary s = l.summary();
  TEST_ASSERT_EQUAL_UINT32(0, s.count);
  TEST_ASSERT_EQUAL_UINT32(0, s.min_us);
  TEST_ASSERT_EQUAL_UINT32(0, s.p999_us);
  TEST_ASSERT_EQUAL_UINT32(0, l.bucket(kBucketCount));
}

// min, max, mean rounded down, count and the bucket counts.
void test_min_avg_max()
{
  Latency l;
  l.add(300);
  l.add(430);
  l.add(301);
  TEST_ASSERT_EQUAL_UINT32(3, l.count());
  TEST_ASSERT_EQUAL_UINT32(300, l.min_us());
  TEST_ASSERT_EQUAL_UINT32(430, l.max_us());
  TEST_ASSERT_EQUAL_UINT32(343, l.avg_us());  // 1031 / 3
  TEST_ASSERT_EQUAL_UINT32(2, l.bucket(12));
  TEST_ASSERT_EQUAL_UINT32(1, l.bucket(17));
}

// p99.9 of 1000 values: rank 999, so one outlier at 12 ms does not move it; two do.
void test_p999_rank()
{
  Latency l;
  for (int i = 0; i < 999; ++i)
  {
    l.add(310);
  }
  l.add(12000);
  TEST_ASSERT_EQUAL_UINT32(325, l.percentile(kP999));
  TEST_ASSERT_EQUAL_UINT32(12000, l.percentile(1000));
  Latency m;
  for (int i = 0; i < 998; ++i)
  {
    m.add(310);
  }
  m.add(12000);
  m.add(14500);
  TEST_ASSERT_EQUAL_UINT32(13000, m.percentile(kP999));
  TEST_ASSERT_EQUAL_UINT32(14500, m.percentile(1001));
}

// A bucket bound above the largest value gives the largest value; one value: every percentile is it.
void test_percentile_capped_by_max()
{
  Latency l;
  l.add(100);
  TEST_ASSERT_EQUAL_UINT32(100, l.percentile(kP999));
  TEST_ASSERT_EQUAL_UINT32(100, l.percentile(0));
  l.add(5500);
  TEST_ASSERT_EQUAL_UINT32(125, l.percentile(500));
  TEST_ASSERT_EQUAL_UINT32(5500, l.percentile(kP999));
}

// Overflow bucket: the percentile is the largest value seen.
void test_overflow_percentile()
{
  Latency l;
  l.add(25000);
  l.add(21000);
  TEST_ASSERT_EQUAL_UINT32(2, l.bucket(kOverflowBucket));
  TEST_ASSERT_EQUAL_UINT32(25000, l.percentile(kP999));
  const Summary s = l.summary();
  TEST_ASSERT_EQUAL_UINT32(2, s.count);
  TEST_ASSERT_EQUAL_UINT32(21000, s.min_us);
  TEST_ASSERT_EQUAL_UINT32(23000, s.avg_us);
  TEST_ASSERT_EQUAL_UINT32(25000, s.max_us);
  TEST_ASSERT_EQUAL_UINT32(25000, s.p999_us);
}

// reset() empties everything; the next value starts min again.
void test_reset()
{
  Latency l;
  l.add(50);
  l.add(9000);
  l.reset();
  TEST_ASSERT_EQUAL_UINT32(0, l.count());
  TEST_ASSERT_EQUAL_UINT32(0, l.max_us());
  TEST_ASSERT_EQUAL_UINT32(0, l.bucket(2));
  l.add(700);
  TEST_ASSERT_EQUAL_UINT32(700, l.min_us());
}

// A large sum does not overflow the mean.
void test_avg_large_sum()
{
  Latency l;
  for (int i = 0; i < 4; ++i)
  {
    l.add(UINT32_MAX);
  }
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, l.avg_us());
}

// Counters start at 0.
void test_counters_default()
{
  const Stats s;
  TEST_ASSERT_EQUAL_UINT32(0, s.counters.frames_received);
  TEST_ASSERT_EQUAL_UINT32(0, s.counters.xor_errors);
  TEST_ASSERT_EQUAL_UINT32(0, s.counters.guard_trips);
  TEST_ASSERT_EQUAL_UINT32(0, s.counters.line_errors);
  TEST_ASSERT_TRUE(sizeof(Stats) < 1024);
}

}  // namespace

// Z-838: the longest loop pass of the samples 120, 9000, 300; 0 before the first and in a fresh Stats.
void test_loop_busy_max()
{
  Stats s;
  TEST_ASSERT_EQUAL_UINT32(0, s.loop_busy.max_us());
  s.loop_busy.add(120);
  s.loop_busy.add(9000);
  s.loop_busy.add(300);
  TEST_ASSERT_EQUAL_UINT32(9000, s.loop_busy.max_us());
}

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_bucket_layout);
  RUN_TEST(test_bucket_of_edges);
  RUN_TEST(test_bucket_upper);
  RUN_TEST(test_empty);
  RUN_TEST(test_min_avg_max);
  RUN_TEST(test_p999_rank);
  RUN_TEST(test_percentile_capped_by_max);
  RUN_TEST(test_overflow_percentile);
  RUN_TEST(test_reset);
  RUN_TEST(test_avg_large_sum);
  RUN_TEST(test_counters_default);
  RUN_TEST(test_loop_busy_max);
  return UNITY_END();
}

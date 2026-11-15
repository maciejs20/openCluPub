// Native tests of clu_number (lib/clu/clu_number): the __aeabi_d2uiz boundaries of clu_d2uiz, the one conversion
// every CLU object library uses (Z-865, A5-04). Run: bash .claude/skills/openclu-coding/test.sh test_clu_number

#include "clu_number.h"

#include <unity.h>

#include <cmath>
#include <limits>

// Nothing to reset: the functions under test are pure.
void setUp() {}

// Nothing to clean up.
void tearDown() {}

// -0.0, 0 and negatives give 0.
void test_d2uiz_zero_and_negative_give_zero()
{
  TEST_ASSERT_EQUAL_UINT32(0u, grenton::runtime::clu_d2uiz(-0.0));
  TEST_ASSERT_EQUAL_UINT32(0u, grenton::runtime::clu_d2uiz(0.0));
  TEST_ASSERT_EQUAL_UINT32(0u, grenton::runtime::clu_d2uiz(-1.5));
  TEST_ASSERT_EQUAL_UINT32(0u, grenton::runtime::clu_d2uiz(-std::numeric_limits<double>::infinity()));
}

// NaN gives 0.
void test_d2uiz_nan_gives_zero()
{
  TEST_ASSERT_EQUAL_UINT32(0u, grenton::runtime::clu_d2uiz(std::nan("")));
}

// The fraction is cut toward zero just below, at and above the uint32 maximum.
void test_d2uiz_upper_boundary()
{
  TEST_ASSERT_EQUAL_UINT32(0u, grenton::runtime::clu_d2uiz(0.9));
  TEST_ASSERT_EQUAL_UINT32(4294967294u, grenton::runtime::clu_d2uiz(4294967294.9));
  TEST_ASSERT_EQUAL_UINT32(4294967295u, grenton::runtime::clu_d2uiz(4294967295.0));
  TEST_ASSERT_EQUAL_UINT32(4294967295u, grenton::runtime::clu_d2uiz(4294967296.0));
}

// Large values and +inf saturate to 0xFFFFFFFF.
void test_d2uiz_saturates()
{
  TEST_ASSERT_EQUAL_UINT32(4294967295u, grenton::runtime::clu_d2uiz(1e20));
  TEST_ASSERT_EQUAL_UINT32(4294967295u, grenton::runtime::clu_d2uiz(std::numeric_limits<double>::infinity()));
}

// Runs the clu_number tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_d2uiz_zero_and_negative_give_zero);
  RUN_TEST(test_d2uiz_nan_gives_zero);
  RUN_TEST(test_d2uiz_upper_boundary);
  RUN_TEST(test_d2uiz_saturates);
  return UNITY_END();
}

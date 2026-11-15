// MFS long file name character rule (mfs::lfn_char): the characters MFS_is_valid_lfn allows and refuses.
// Run: bash .claude/skills/openclu-coding/test.sh test_mfs_name

#include "mfs_name.h"

#include <unity.h>

#include <cstring>

void setUp() {}
void tearDown() {}

// Letters, digits, space and the punctuation names made on port 24 use are allowed.
void test_allowed_characters()
{
  const char *allowed = "+#$!()'~&@{} azAZ09._-";
  for (std::size_t i = 0; i < std::strlen(allowed); ++i)
  {
    TEST_ASSERT_TRUE_MESSAGE(mfs::lfn_char(allowed[i]), &allowed[i]);
  }
}

// The nine reserved characters, control characters and DEL are refused.
void test_refused_characters()
{
  const char *refused = "\"*/:<>?\\|";
  for (std::size_t i = 0; i < std::strlen(refused); ++i)
  {
    TEST_ASSERT_FALSE_MESSAGE(mfs::lfn_char(refused[i]), &refused[i]);
  }
  TEST_ASSERT_FALSE(mfs::lfn_char('\x1f'));
  TEST_ASSERT_FALSE(mfs::lfn_char('\x7f'));
  TEST_ASSERT_FALSE(mfs::lfn_char('\0'));
}

// Runs the MFS name tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_allowed_characters);
  RUN_TEST(test_refused_characters);
  return UNITY_END();
}

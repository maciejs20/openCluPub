// Native tests of the TFTP open window (F-71): when the server opened by req_start_ftp has to close.
// Run: bash .claude/skills/openclu-coding/test.sh test_tftp_window

#include "tftp_window.h"

#include <unity.h>

#include <cstdint>

void setUp() {}
void tearDown() {}

// Closes only strictly after 120 000 ms from the start: not at 120 000, yes at 120 001.
void test_closes_strictly_after_window()
{
  TEST_ASSERT_FALSE(tftp::close_due(true, 1000, 1000, false));
  TEST_ASSERT_FALSE(tftp::close_due(true, 1000, 121000, false));
  TEST_ASSERT_TRUE(tftp::close_due(true, 1000, 121001, false));
}

// An open transfer holds the server open past the window; it closes once the transfer ends.
void test_open_transfer_delays_close()
{
  TEST_ASSERT_FALSE(tftp::close_due(true, 0, 500000, true));
  TEST_ASSERT_TRUE(tftp::close_due(true, 0, 500000, false));
}

// A closed server never has to close; the window survives a wrap of the millisecond clock.
void test_disabled_and_clock_wrap()
{
  TEST_ASSERT_FALSE(tftp::close_due(false, 0, 500000, false));
  TEST_ASSERT_FALSE(tftp::close_due(true, 0xFFFFFF00u, 0x00000100u, false));
  TEST_ASSERT_TRUE(tftp::close_due(true, 0xFFFFFF00u, 120000u + 0x100u + 1u, false));
}

// Runs the TFTP window tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_closes_strictly_after_window);
  RUN_TEST(test_open_transfer_delays_close);
  RUN_TEST(test_disabled_and_clock_wrap);
  return UNITY_END();
}

// Native tests of the host-side decisions of the IO_MODULE_DIN_8 model (lib/tfbus/tfbus_io8 tfbus_io8_drive.h): the
// active inputs of active-low pins, the port word of an active-low output device and when the outputs are written.
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_io8_drive
#include <unity.h>

#include "tfbus_io8_drive.h"

namespace io8 = tfbus::io8;

// No shared state.
void setUp() {}
// Nothing to clean up.
void tearDown() {}

// An active-low pin is active when low, another pin when high.
void test_active_inputs()
{
  TEST_ASSERT_EQUAL_HEX8(0xFF, io8::active_inputs(0x00, 0xFF));
  TEST_ASSERT_EQUAL_HEX8(0x00, io8::active_inputs(0xFF, 0xFF));
  TEST_ASSERT_EQUAL_HEX8(0x0E, io8::active_inputs(0xF1, 0xFF));
  TEST_ASSERT_EQUAL_HEX8(0x81, io8::active_inputs(0x81, 0x00));
  TEST_ASSERT_EQUAL_HEX8(0x03, io8::active_inputs(0x02, 0x01));
}

// An active-low device gets the inverted mask (all off = 0xFF), another the mask itself.
void test_port_word()
{
  TEST_ASSERT_EQUAL_HEX8(0xFF, io8::port_word(0x00, true));
  TEST_ASSERT_EQUAL_HEX8(0xFE, io8::port_word(0x01, true));
  TEST_ASSERT_EQUAL_HEX8(0x01, io8::port_word(0x01, false));
}

// The first write is due at once; after a good write only a changed mask is due.
void test_write_on_start_and_change()
{
  io8::OutputDrive d(1000);
  TEST_ASSERT_TRUE(d.due(0x00, 0));
  d.done(0x00, true, 0);
  TEST_ASSERT_FALSE(d.due(0x00, 5000));
  TEST_ASSERT_TRUE(d.due(0x04, 5000));
  d.done(0x04, true, 5000);
  TEST_ASSERT_FALSE(d.due(0x04, 5001));
  TEST_ASSERT_FALSE(d.failed());
}

// A failed write is retried with the same mask only after the retry time (not before), a changed mask at once; a good
// write clears the failure.
void test_retry_after_failure()
{
  io8::OutputDrive d(1000);
  d.done(0x01, false, 100);
  TEST_ASSERT_TRUE(d.failed());
  TEST_ASSERT_FALSE(d.due(0x01, 1099));
  TEST_ASSERT_TRUE(d.due(0x01, 1100));
  TEST_ASSERT_TRUE(d.due(0x02, 200));
  d.done(0x01, true, 1100);
  TEST_ASSERT_FALSE(d.failed());
  TEST_ASSERT_FALSE(d.due(0x01, 3000));
}

// The sample grid: first call samples, then every 10 ms (not at 9); a call 5 ms late samples and keeps the grid; a
// call a period or more late restarts the grid from it.
void test_sample_clock()
{
  io8::SampleClock c(10);
  TEST_ASSERT_EQUAL_UINT32(0, c.ms_to_next(100));
  TEST_ASSERT_TRUE(c.due(100));
  TEST_ASSERT_EQUAL_UINT32(10, c.ms_to_next(100));
  TEST_ASSERT_FALSE(c.due(109));
  TEST_ASSERT_TRUE(c.due(110));
  TEST_ASSERT_TRUE(c.due(125));
  TEST_ASSERT_EQUAL_UINT32(5, c.ms_to_next(125));
  TEST_ASSERT_TRUE(c.due(130));
  TEST_ASSERT_TRUE(c.due(150));
  TEST_ASSERT_FALSE(c.due(159));
  TEST_ASSERT_TRUE(c.due(160));
}

// Runs the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_active_inputs);
  RUN_TEST(test_port_word);
  RUN_TEST(test_write_on_start_and_change);
  RUN_TEST(test_retry_after_failure);
  RUN_TEST(test_sample_clock);
  return UNITY_END();
}

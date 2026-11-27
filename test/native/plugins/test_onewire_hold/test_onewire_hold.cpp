// Purpose: host tests of the 1-Wire channel hold (Z-233) of lib/plugins/onewire_model channel_hold.h, run on the PC:
// pio test -e native -f native/plugins/test_onewire_hold.  A fake pair of RMT channels counts enables and disables;
// every path (single, nested, repeated operations, failed enable, close without open, stop inside an operation)
// must end with the channels disabled and every enable paired with one disable.
#include <unity.h>

#include "channel_hold.h"

using onewire_model::ChannelHold;

namespace
{

// Fake RMT channel pair driven the way onewire_bus::Bus drives the real one.
struct FakeChannels
{
  bool on = false;
  int enables = 0;
  int disables = 0;
  bool fail_enable = false;
};

ChannelHold s_hold;
FakeChannels s_ch;

// Opens one operation like Bus::acquire(): enables the channels when the hold asks for it.
void open_op()
{
  if (s_hold.enter())
  {
    ++s_ch.enables;
    s_ch.on = !s_ch.fail_enable;
    s_hold.enabled(s_ch.on);
  }
}

// Closes one operation like Bus::release_hold(): disables the channels when the hold asks for it.
void close_op()
{
  if (s_hold.leave())
  {
    TEST_ASSERT_TRUE(s_ch.on);
    ++s_ch.disables;
    s_ch.on = false;
  }
}

} // namespace

// Fresh hold and fake channels before every test.
void setUp()
{
  s_hold = ChannelHold{};
  s_ch = FakeChannels{};
}

// Nothing to release.
void tearDown() {}

// A new hold is idle: no operation open, channels counted as disabled.
void test_initial_state_idle()
{
  TEST_ASSERT_EQUAL_UINT16(0, s_hold.depth());
  TEST_ASSERT_FALSE(s_hold.active());
}

// One operation enables the channels while it runs and disables them when it ends.
void test_single_operation_enables_then_disables()
{
  open_op();
  TEST_ASSERT_TRUE(s_hold.active());
  TEST_ASSERT_TRUE(s_ch.on);
  close_op();
  TEST_ASSERT_FALSE(s_hold.active());
  TEST_ASSERT_FALSE(s_ch.on);
  TEST_ASSERT_EQUAL_INT(1, s_ch.enables);
  TEST_ASSERT_EQUAL_INT(1, s_ch.disables);
  TEST_ASSERT_EQUAL_UINT16(0, s_hold.depth());
}

// Nested operations (plugin step around reset, write, read, write_byte inside write) enable once and disable only
// when the outermost one ends.
void test_nested_operations_pair_once()
{
  open_op();
  open_op();
  open_op();
  TEST_ASSERT_EQUAL_UINT16(3, s_hold.depth());
  close_op();
  TEST_ASSERT_TRUE(s_ch.on);
  close_op();
  TEST_ASSERT_TRUE(s_ch.on);
  TEST_ASSERT_EQUAL_INT(0, s_ch.disables);
  close_op();
  TEST_ASSERT_FALSE(s_ch.on);
  TEST_ASSERT_EQUAL_INT(1, s_ch.enables);
  TEST_ASSERT_EQUAL_INT(1, s_ch.disables);
}

// Inner operations in a row inside one outer operation keep the channels enabled between them.
void test_inner_operations_in_row_keep_enabled()
{
  open_op();
  for (int i = 0; i < 4; ++i)
  {
    open_op();
    close_op();
    TEST_ASSERT_TRUE(s_ch.on);
  }
  close_op();
  TEST_ASSERT_FALSE(s_ch.on);
  TEST_ASSERT_EQUAL_INT(1, s_ch.enables);
  TEST_ASSERT_EQUAL_INT(1, s_ch.disables);
}

// Repeated operations each enable and disable again: the channels are disabled between them.
void test_repeated_operations_disable_between()
{
  for (int i = 0; i < 3; ++i)
  {
    open_op();
    TEST_ASSERT_TRUE(s_ch.on);
    close_op();
    TEST_ASSERT_FALSE(s_ch.on);
  }
  TEST_ASSERT_EQUAL_INT(3, s_ch.enables);
  TEST_ASSERT_EQUAL_INT(3, s_ch.disables);
}

// A failed enable leaves the hold inactive, nothing is disabled at the end, and the next operation tries again.
void test_failed_enable_not_disabled_and_retried()
{
  s_ch.fail_enable = true;
  open_op();
  TEST_ASSERT_FALSE(s_hold.active());
  open_op();
  TEST_ASSERT_EQUAL_INT(1, s_ch.enables);
  close_op();
  close_op();
  TEST_ASSERT_EQUAL_INT(0, s_ch.disables);
  TEST_ASSERT_EQUAL_UINT16(0, s_hold.depth());
  s_ch.fail_enable = false;
  open_op();
  TEST_ASSERT_TRUE(s_hold.active());
  TEST_ASSERT_EQUAL_INT(2, s_ch.enables);
  close_op();
  TEST_ASSERT_EQUAL_INT(1, s_ch.disables);
  TEST_ASSERT_FALSE(s_ch.on);
}

// A close without an open is ignored: no disable, the count stays 0, the next operation still pairs.
void test_close_without_open_ignored()
{
  TEST_ASSERT_FALSE(s_hold.leave());
  TEST_ASSERT_EQUAL_UINT16(0, s_hold.depth());
  open_op();
  close_op();
  TEST_ASSERT_EQUAL_INT(1, s_ch.enables);
  TEST_ASSERT_EQUAL_INT(1, s_ch.disables);
}

// Stop while an operation is open: the caller must disable the enabled channels; the late close changes nothing.
void test_stop_inside_operation_disables_once()
{
  open_op();
  open_op();
  TEST_ASSERT_TRUE(s_hold.stop());
  TEST_ASSERT_FALSE(s_hold.active());
  TEST_ASSERT_EQUAL_UINT16(0, s_hold.depth());
  TEST_ASSERT_FALSE(s_hold.leave());
  TEST_ASSERT_FALSE(s_hold.leave());
}

// Stop of an idle bus (channels disabled): nothing to disable, also on a second stop.
void test_stop_idle_nothing_to_disable()
{
  TEST_ASSERT_FALSE(s_hold.stop());
  open_op();
  close_op();
  TEST_ASSERT_FALSE(s_hold.stop());
  TEST_ASSERT_FALSE(s_hold.stop());
}

// Stop after a failed enable: the channels are not enabled, so nothing to disable.
void test_stop_after_failed_enable_nothing_to_disable()
{
  s_ch.fail_enable = true;
  open_op();
  TEST_ASSERT_FALSE(s_hold.stop());
  TEST_ASSERT_EQUAL_UINT16(0, s_hold.depth());
}

// Runs the tests of the channel hold.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_initial_state_idle);
  RUN_TEST(test_single_operation_enables_then_disables);
  RUN_TEST(test_nested_operations_pair_once);
  RUN_TEST(test_inner_operations_in_row_keep_enabled);
  RUN_TEST(test_repeated_operations_disable_between);
  RUN_TEST(test_failed_enable_not_disabled_and_retried);
  RUN_TEST(test_close_without_open_ignored);
  RUN_TEST(test_stop_inside_operation_disables_once);
  RUN_TEST(test_stop_idle_nothing_to_disable);
  RUN_TEST(test_stop_after_failed_enable_nothing_to_disable);
  return UNITY_END();
}

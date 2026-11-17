// Tests of lib/clu/openclu_start: the start step of Grenton, plugins and MQTT and Grenton after the plugins.
// Run: test.sh test_openclu_start

#include <unity.h>

#include <cstdint>

#include "openclu_start.h"

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// Start step: wait while undecided or unread, start once when normal, skip in service mode and after the start.
void test_start_step()
{
  using net_uplink::StartStep;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StartStep::Wait),
                        static_cast<int>(net_uplink::start_step(false, true, false, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StartStep::Wait),
                        static_cast<int>(net_uplink::start_step(true, false, false, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StartStep::Start),
                        static_cast<int>(net_uplink::start_step(true, true, false, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StartStep::Skip),
                        static_cast<int>(net_uplink::start_step(true, true, true, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StartStep::Skip),
                        static_cast<int>(net_uplink::start_step(true, true, false, true)));
}

// Grenton after the plugins: waits while they start, starts when they are ready, at the limit (one below waits) and
// at once without plugins; the wait is wrap-safe across the millis() overflow.
void test_grenton_after_plugins()
{
  TEST_ASSERT_FALSE(net_uplink::grenton_may_start(true, false, 1000, 1000, 5000));
  TEST_ASSERT_FALSE(net_uplink::grenton_may_start(true, false, 1000, 5999, 5000));
  TEST_ASSERT_TRUE(net_uplink::grenton_may_start(true, false, 1000, 6000, 5000));
  TEST_ASSERT_TRUE(net_uplink::grenton_may_start(true, true, 1000, 1001, 5000));
  TEST_ASSERT_TRUE(net_uplink::grenton_may_start(false, false, 1000, 1000, 5000));
  TEST_ASSERT_FALSE(net_uplink::grenton_may_start(true, false, 0xFFFFFF00u, 0x00000100u, 5000));
  TEST_ASSERT_TRUE(net_uplink::grenton_may_start(true, false, 0xFFFFFF00u, 0x00001288u, 5000));
}

// Grenton waits for the uplink address, at most the wait limit (exact boundary and timer wrap).
void test_grenton_after_net()
{
  TEST_ASSERT_FALSE(net_uplink::grenton_net_ready(false, 1000, 1000, 30000));
  TEST_ASSERT_FALSE(net_uplink::grenton_net_ready(false, 1000, 30999, 30000));
  TEST_ASSERT_TRUE(net_uplink::grenton_net_ready(false, 1000, 31000, 30000));
  TEST_ASSERT_TRUE(net_uplink::grenton_net_ready(true, 1000, 1000, 30000));
  TEST_ASSERT_FALSE(net_uplink::grenton_net_ready(false, 0xFFFFFF00u, 0x00000100u, 30000));
  TEST_ASSERT_TRUE(net_uplink::grenton_net_ready(false, 0xFFFFFF00u, 0x00007630u, 30000));
}

// Runs the tests of this suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_start_step);
  RUN_TEST(test_grenton_after_plugins);
  RUN_TEST(test_grenton_after_net);
  return UNITY_END();
}

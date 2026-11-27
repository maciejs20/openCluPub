// Purpose: host tests of the start hold-off of the MQTT client (src/plugins/mqtt/mqtt_session.cpp) and of the 1-Wire
// bus restart (src/plugins/onewire/onewire_plugin.cpp), R-1, run on the PC:
// pio test -e native -f native/plugins/test_start_retry.  Both wait on retry_gate::RetryGate (platform
// lib/core/core_retry_gate) with their cfg interval; a start never refused must be due at every uptime, also between
// 2^31 and 2^32 ms (24.86 to 49.7 days), where the former deadline 0 read as "not yet".
#include <unity.h>

#include <cstdint>

#include "ms_clock.h"
#include "retry_gate.h"

using retry_gate::RetryGate;

namespace
{

// First clock reading where the signed difference to 0 turns negative.
constexpr uint32_t kHalf = 0x80000000u;
// Interval given by the caller (the firmware passes cfg::kMqttReconnectMs or cfg::kOneWireRestartMs).
constexpr uint32_t kInterval = 5000;

RetryGate s_gate{kInterval};

} // namespace

// Fresh gate for every test, as a new session or bus state gets it.
void setUp()
{
  s_gate = RetryGate{kInterval};
}

// Nothing to clean up.
void tearDown()
{
}

// The defect of R-1: a deadline of 0 checked wrap-safe reads as not reached in the upper half of the clock.
void test_former_deadline_zero_blocked_above_half()
{
  TEST_ASSERT_TRUE(ms_clock::reached(kHalf - 1, 0));
  TEST_ASSERT_FALSE(ms_clock::reached(kHalf, 0));
  TEST_ASSERT_FALSE(ms_clock::reached(0xFFFFFFFFu, 0));
}

// A start never refused is due at start, just below and at 2^31, in the upper half and just before the wrap.
void test_never_refused_due_at_every_uptime()
{
  const uint32_t clocks[] = {0u, kHalf - 1, kHalf, 0xC0000000u, 0xFFFFFFFFu};
  for (const uint32_t now : clocks)
  {
    TEST_ASSERT_TRUE(s_gate.due(now));
  }
}

// A refused start waits the interval: not due 1 ms before, due at the interval (upper clock half).
void test_refused_start_waits_interval()
{
  const uint32_t now = kHalf + 100;
  s_gate.mark(now);
  TEST_ASSERT_FALSE(s_gate.due(now));
  TEST_ASSERT_FALSE(s_gate.due(now + kInterval - 1));
  TEST_ASSERT_TRUE(s_gate.due(now + kInterval));
}

// A refused start waits the interval also when it crosses the clock wrap.
void test_refused_start_waits_across_wrap()
{
  const uint32_t now = 0u - 10u;
  s_gate.mark(now);
  TEST_ASSERT_FALSE(s_gate.due(5u));
  TEST_ASSERT_FALSE(s_gate.due(now + kInterval - 1));
  TEST_ASSERT_TRUE(s_gate.due(now + kInterval));
}

// A successful start or a configuration change (reset) after a refusal makes the next start due at once.
void test_reset_after_refusal_due_at_once()
{
  s_gate.mark(kHalf + 7);
  s_gate.reset();
  TEST_ASSERT_TRUE(s_gate.due(kHalf + 8));
}

// Runs the start hold-off tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_former_deadline_zero_blocked_above_half);
  RUN_TEST(test_never_refused_due_at_every_uptime);
  RUN_TEST(test_refused_start_waits_interval);
  RUN_TEST(test_refused_start_waits_across_wrap);
  RUN_TEST(test_reset_after_refusal_due_at_once);
  return UNITY_END();
}

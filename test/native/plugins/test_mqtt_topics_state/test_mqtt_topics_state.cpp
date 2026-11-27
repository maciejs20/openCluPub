// Purpose: host tests of the MQTT topic state across a settings change (lib/plugins/mqtt_model mqtt_topics_state.h),
// R-5 and the default channel topics after a prefix change, run on the PC:
// pio test -e native -f native/plugins/test_mqtt_topics_state.
#include <unity.h>

#include <ArduinoJson.h>

#include <cstring>

// mqtt_runtime.h only lets the chain dependency finder reach board_spec's ArduinoJson; the library builds whole.
#include "mqtt_runtime.h"
#include "mqtt_topics_state.h"

using mqtt_model::AvailabilityTopic;
using mqtt_model::refresh_step;
using mqtt_model::RefreshStep;

namespace
{

// Small buffer: "abc/status" (10 characters) fits with its NUL, one more character does not.
AvailabilityTopic<11> s_topic;

// Session state as the plugin keeps it: the broker settings in effect and the announced topic.
struct FakeSession
{
  char settings_topic[32] = {};
  AvailabilityTopic<32> announced;
};

FakeSession s_ss;

} // namespace

// Fresh state for every test.
void setUp()
{
  s_topic = AvailabilityTopic<11>{};
  s_ss = FakeSession{};
}

// Nothing to clean up.
void tearDown()
{
}

// Nothing started: no topic for "offline".
void test_nothing_announced_at_start()
{
  TEST_ASSERT_EQUAL_STRING("", s_topic.topic());
}

// A prefix change after the start keeps "offline" on the topic of the start (the old prefix).
void test_prefix_change_keeps_old_topic_for_stop()
{
  std::strcpy(s_ss.settings_topic, "old/status");
  s_ss.announced.started(s_ss.settings_topic);
  std::strcpy(s_ss.settings_topic, "new/status"); // load_broker() overwrote the settings in effect
  TEST_ASSERT_EQUAL_STRING("old/status", s_ss.announced.topic());
  s_ss.announced.stopped();
  TEST_ASSERT_EQUAL_STRING("", s_ss.announced.topic());
  s_ss.announced.started(s_ss.settings_topic); // the restart announces the new topic
  TEST_ASSERT_EQUAL_STRING("new/status", s_ss.announced.topic());
}

// Topic length at the buffer limit fits, one character more is refused and leaves nothing announced.
void test_topic_length_boundary()
{
  TEST_ASSERT_TRUE(s_topic.started("abc/statu"));
  TEST_ASSERT_EQUAL_STRING("abc/statu", s_topic.topic());
  TEST_ASSERT_TRUE(s_topic.started("abc/status"));
  TEST_ASSERT_EQUAL_STRING("abc/status", s_topic.topic());
  TEST_ASSERT_FALSE(s_topic.started("abcd/status"));
  TEST_ASSERT_EQUAL_STRING("", s_topic.topic());
}

// A null topic announces nothing.
void test_null_topic_announces_nothing()
{
  TEST_ASSERT_TRUE(s_topic.started(nullptr));
  TEST_ASSERT_EQUAL_STRING("", s_topic.topic());
}

// No change: neither copy nor rebind.
void test_refresh_nothing_moved()
{
  const RefreshStep r = refresh_step(false, false, false);
  TEST_ASSERT_FALSE(r.copy);
  TEST_ASSERT_FALSE(r.rebind);
}

// Moved port outputs: copy and rebind.
void test_refresh_outputs_moved()
{
  const RefreshStep r = refresh_step(true, false, false);
  TEST_ASSERT_TRUE(r.copy);
  TEST_ASSERT_TRUE(r.rebind);
}

// Moved inputs of the mirror only: copy without rebinding.
void test_refresh_inputs_only_copy()
{
  const RefreshStep r = refresh_step(false, true, false);
  TEST_ASSERT_TRUE(r.copy);
  TEST_ASSERT_FALSE(r.rebind);
}

// Taken broker settings (prefix change) with unchanged ports: copy and rebind, so default topics take the new prefix.
void test_refresh_settings_taken_rebinds()
{
  const RefreshStep r = refresh_step(false, false, true);
  TEST_ASSERT_TRUE(r.copy);
  TEST_ASSERT_TRUE(r.rebind);
}

// Runs the topic state tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_nothing_announced_at_start);
  RUN_TEST(test_prefix_change_keeps_old_topic_for_stop);
  RUN_TEST(test_topic_length_boundary);
  RUN_TEST(test_null_topic_announces_nothing);
  RUN_TEST(test_refresh_nothing_moved);
  RUN_TEST(test_refresh_outputs_moved);
  RUN_TEST(test_refresh_inputs_only_copy);
  RUN_TEST(test_refresh_settings_taken_rebinds);
  return UNITY_END();
}

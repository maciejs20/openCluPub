// Purpose: host tests of the notifier MQTT port logic of lib/plugins/mqtt_model (mqtt_notify.h): the acknowledged id
// ring, the answer topic match and the answer subscription decision. Run: .claude/skills/openclu-coding/test.sh
// plugins/test_mqtt_notify
#include <unity.h>

#include <ArduinoJson.h>

#include "mqtt_notify.h"
// mqtt_notify.h includes no other header of its library; mqtt_runtime.h lets the dependency finder (chain mode) see
// the library's ArduinoJson dependency, which board_spec (built with the library) needs.
#include "mqtt_runtime.h"

using namespace mqtt_model;

namespace
{

// Ring size of the product without the alarm gateway (cfg::kMqttAckSlots: 8 + board::kGateAlarm.command_queue).
constexpr std::size_t kSlots = 8;
// Outbox of the alarm gateway on the gatealarm boards (board::kGateAlarm.command_queue).
constexpr std::size_t kGatewayQueue = 16;

} // namespace

// Nothing to reset: every test builds its own objects.
void setUp() {}
// Nothing to clean up.
void tearDown() {}

// A stored id is found, another is not.
void test_ack_insert_contains()
{
  AckSet<kSlots> s;
  TEST_ASSERT_TRUE(s.insert(7));
  TEST_ASSERT_TRUE(s.contains(7));
  TEST_ASSERT_FALSE(s.contains(8));
}

// Id 0 and negative ids are refused and never found.
void test_ack_refuses_zero_and_negative()
{
  AckSet<kSlots> s;
  TEST_ASSERT_FALSE(s.insert(0));
  TEST_ASSERT_FALSE(s.insert(-1));
  TEST_ASSERT_FALSE(s.contains(0));
  TEST_ASSERT_FALSE(s.contains(-1));
}

// R-7: the notifier's id stays findable after a whole gateway outbox and 7 more acks arrive before it looks; without
// the gateway's share the ring has already lost it.
void test_ack_survives_gateway_burst()
{
  AckSet<kSlots + kGatewayQueue> with_share;
  AckSet<kSlots> without_share;
  with_share.insert(1000);
  without_share.insert(1000);
  for (int id = 1; id <= static_cast<int>(kGatewayQueue + kSlots - 1); ++id)
  {
    with_share.insert(id);
    without_share.insert(id);
  }
  TEST_ASSERT_TRUE(with_share.contains(1000));
  TEST_ASSERT_FALSE(without_share.contains(1000));
  with_share.insert(500); // one more than the ring holds: the oldest (the notifier's) goes
  TEST_ASSERT_FALSE(with_share.contains(1000));
}

// The ninth id overwrites the oldest; the other seven stay.
void test_ack_overwrites_oldest()
{
  AckSet<kSlots> s;
  for (int id = 1; id <= 8; ++id)
  {
    s.insert(id);
  }
  TEST_ASSERT_TRUE(s.contains(1));
  s.insert(9);
  TEST_ASSERT_FALSE(s.contains(1));
  for (int id = 2; id <= 9; ++id)
  {
    TEST_ASSERT_TRUE(s.contains(id));
  }
}

// clear() forgets every id and starts the ring again.
void test_ack_clear()
{
  AckSet<kSlots> s;
  s.insert(3);
  s.clear();
  TEST_ASSERT_FALSE(s.contains(3));
  s.insert(4);
  TEST_ASSERT_TRUE(s.contains(4));
}

// Exact topic matches; a longer, shorter or different one does not.
void test_topic_exact_match()
{
  const char t[] = "openclu/notify/result";
  TEST_ASSERT_TRUE(answer_topic_match(t, 21, "openclu/notify/result", 96));
  TEST_ASSERT_FALSE(answer_topic_match(t, 20, "openclu/notify/result", 96));
  TEST_ASSERT_FALSE(answer_topic_match(t, 21, "openclu/notify/resulx", 96));
  TEST_ASSERT_FALSE(answer_topic_match("openclu/notify/result/x", 23, "openclu/notify/result", 96));
}

// Length bound: a wanted topic at the bound matches, one above it never does.
void test_topic_length_bound()
{
  TEST_ASSERT_TRUE(answer_topic_match("abcd", 4, "abcd", 4));
  TEST_ASSERT_FALSE(answer_topic_match("abcd", 4, "abcd", 3));
}

// Empty wanted topic, null, zero and negative lengths never match.
void test_topic_empty_and_invalid()
{
  TEST_ASSERT_FALSE(answer_topic_match("", 0, "", 96));
  TEST_ASSERT_FALSE(answer_topic_match(nullptr, 4, "abcd", 96));
  TEST_ASSERT_FALSE(answer_topic_match("abcd", -1, "abcd", 96));
}

// Disconnected: nothing, whatever the topics.
void test_sub_disconnected_none()
{
  TEST_ASSERT_EQUAL(SubAction::None, subscription_action(false, "", "a/notify/result"));
  TEST_ASSERT_EQUAL(SubAction::None, subscription_action(false, "a", "b"));
}

// Connected, nothing subscribed, a topic wanted: subscribe; none wanted: nothing.
void test_sub_subscribe()
{
  TEST_ASSERT_EQUAL(SubAction::Subscribe, subscription_action(true, "", "a/notify/result"));
  TEST_ASSERT_EQUAL(SubAction::None, subscription_action(true, "", ""));
}

// Connected, same topic: nothing; another topic: resubscribe; none wanted: unsubscribe.
void test_sub_change()
{
  TEST_ASSERT_EQUAL(SubAction::None, subscription_action(true, "a", "a"));
  TEST_ASSERT_EQUAL(SubAction::Resubscribe, subscription_action(true, "a", "b"));
  TEST_ASSERT_EQUAL(SubAction::Unsubscribe, subscription_action(true, "a", ""));
}

// Runs every test.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_ack_insert_contains);
  RUN_TEST(test_ack_refuses_zero_and_negative);
  RUN_TEST(test_ack_overwrites_oldest);
  RUN_TEST(test_ack_survives_gateway_burst);
  RUN_TEST(test_ack_clear);
  RUN_TEST(test_topic_exact_match);
  RUN_TEST(test_topic_length_bound);
  RUN_TEST(test_topic_empty_and_invalid);
  RUN_TEST(test_sub_disconnected_none);
  RUN_TEST(test_sub_subscribe);
  RUN_TEST(test_sub_change);
  return UNITY_END();
}

// openClu's MQTT port of the fault notifier (notify/notify_port.h): notify::Port over the MQTT plugin client
// (plugins/mqtt/mqtt_client.h: QoS 1 publish, PUBACK ring, answer slot) and the owner pass. Built only with
// board::kFeatures.notify (scripts/build/features.py).
// Writers and readers: every static here is written and read by the cluio task only.

#include "notify/notify_port.h"

#include <cstring>
#include <string_view>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "mqtt_notify.h"
#include "notify/notify.h"
#include "plugins/mqtt/mqtt_client.h"
#include "plugins/mqtt/mqtt_owner.h"

namespace
{

constexpr const char *kTag = "notify";

// The plugin client as the notifier's MQTT side.
class MqttPort final : public notify::Port
{
public:
  // QoS 1, retain false; the message id or a negative value.
  int publish(std::string_view topic, std::string_view payload) override
  {
    return plugins::mqtt::publish_qos1(topic, payload);
  }
  // One of the last acknowledged ids.
  bool acked(int id) override { return plugins::mqtt::acked(id); }
};

MqttPort s_port;
// The answer topic subscribed in the current broker session ("" = none).
char s_subscribed[cfg::kMqttTopicMax + 1] = {};
// The subscription must be checked (after a connect, a settings change or a failed call).
bool s_sync = false;
bool s_was_connected = false;
uint32_t s_generation = 0;
// Buffer of one answer (PSRAM first, allocated at the first answer check, kept for the run).
psram::Array<char> s_answer;
// A refused subscribe or unsubscribe is logged once until one succeeds.
bool s_sub_reported = false;
// Dropped answers already logged (plugins::mqtt::dropped_answers()).
uint32_t s_drops_logged = 0;

// Performs one subscription action; true when the client took every call.
bool apply(mqtt_model::SubAction action, const char *current)
{
  using mqtt_model::SubAction;
  if (action == SubAction::None)
  {
    return true;
  }
  if ((action == SubAction::Resubscribe || action == SubAction::Unsubscribe) &&
      !plugins::mqtt::unsubscribe(s_subscribed))
  {
    return false;
  }
  s_subscribed[0] = '\0';
  // The slot follows the wanted topic before the subscription, so the first answer already finds it.
  if (!plugins::mqtt::set_answer_topic(current))
  {
    return false;
  }
  if (action == SubAction::Unsubscribe)
  {
    return true;
  }
  if (!plugins::mqtt::subscribe(current, 1))
  {
    return false;
  }
  std::strcpy(s_subscribed, current);
  return true;
}

// Brings the answer subscription in step with notify::answer_topic(); a busy topic or a refused call keeps s_sync for
// the next pass.
void sync_subscription()
{
  char current[cfg::kMqttTopicMax + 1];
  const int n = notify::answer_topic(current, sizeof current);
  if (n < 0)
  {
    return;
  }
  const mqtt_model::SubAction action = mqtt_model::subscription_action(true, s_subscribed, current);
  if (!apply(action, current))
  {
    if (!s_sub_reported)
    {
      LOGW(kTag, "answer subscription refused");
      s_sub_reported = true;
    }
    return;
  }
  s_sub_reported = false;
  s_sync = false;
}

// Hands a waiting answer to the notifier; logs answers the client dropped since the last pass (state change only).
void take_answer()
{
  const uint32_t drops = plugins::mqtt::dropped_answers();
  if (drops != s_drops_logged)
  {
    LOGW(kTag, "answers dropped: %u (too long, split or slot busy)", static_cast<unsigned>(drops - s_drops_logged));
    s_drops_logged = drops;
  }
  if (!s_answer)
  {
    s_answer = psram::make_array<char>(cfg::kNotifyAnswerMax);
    if (!s_answer)
    {
      return;
    }
  }
  const int n = plugins::mqtt::take_answer(s_answer.get(), cfg::kNotifyAnswerMax);
  if (n >= 0)
  {
    notify::on_answer(std::string_view(s_answer.get(), static_cast<std::size_t>(n)));
  }
}

} // namespace

namespace notify_port
{

// See notify/notify_port.h. A new broker session starts without subscriptions (esp-mqtt clean session), so a
// disconnect forgets the subscribed topic and the next connect subscribes again.
void pass(bool mqtt_enabled)
{
  supervisor::mark(plugins::mqtt_owner::kTask, supervisor::Stage::NotifyPass);
  const bool connected = mqtt_enabled && plugins::mqtt::connected();
  const uint32_t generation = notify::settings_generation();
  if (!connected)
  {
    s_subscribed[0] = '\0';
  }
  else
  {
    if (!s_was_connected || generation != s_generation)
    {
      s_sync = true;
    }
    if (s_sync)
    {
      sync_subscription();
    }
    take_answer();
  }
  s_was_connected = connected;
  s_generation = generation;
  notify::pass(s_port, nullptr, mqtt_enabled, connected);
}

} // namespace notify_port

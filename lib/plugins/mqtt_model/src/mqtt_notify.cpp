// Pure decisions of the notifier MQTT port (mqtt_notify.h): answer topic match and the answer subscription action.

#include "mqtt_notify.h"

#include <cstring>

namespace mqtt_model
{

// Exact comparison bounded by `max_len`.
bool answer_topic_match(const char *topic, int topic_len, std::string_view want, std::size_t max_len)
{
  if (topic == nullptr || topic_len <= 0 || want.empty() || want.size() > max_len)
  {
    return false;
  }
  if (static_cast<std::size_t>(topic_len) != want.size())
  {
    return false;
  }
  return std::memcmp(topic, want.data(), want.size()) == 0;
}

// Table: disconnected → None; same topic → None; none wanted → Unsubscribe (or None when nothing subscribed);
// nothing subscribed → Subscribe; another topic → Resubscribe.
SubAction subscription_action(bool connected, std::string_view subscribed, std::string_view current)
{
  if (!connected || subscribed == current)
  {
    return SubAction::None;
  }
  if (current.empty())
  {
    return SubAction::Unsubscribe;
  }
  return subscribed.empty() ? SubAction::Subscribe : SubAction::Resubscribe;
}

} // namespace mqtt_model

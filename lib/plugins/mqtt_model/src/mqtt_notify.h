#pragma once

// MQTT side of the fault notifier port (platform/docs/contract.md §31, docs/architektura.md), kept free
// of the client library so it runs in a native test:
//   - AckSet: the message ids the broker acknowledged (PUBACK), a small ring the client task writes and the MQTT owner
//     task reads,
//   - answer_topic_match: whether a received message is the notifier answer,
//   - subscription_action: what the owner does with the answer subscription after a connect or a settings change.
//
// Threads: AckSet has one writer (insert) and any number of readers (contains); every slot is a std::atomic<int>
// written with store and read with load only (no read-modify-write, so the object may also live in PSRAM, though the
// product keeps it in internal RAM). The functions are pure, any task.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace mqtt_model
{

// Ring of the last N acknowledged message ids; insert overwrites the oldest.
template <std::size_t N>
class AckSet
{
  static_assert(N > 0 && N <= 255, "AckSet holds 1..255 ids");

public:
  // Records `id`; false (nothing stored) for 0 or a negative id, never a QoS 1 message id. One writer.
  bool insert(int id)
  {
    if (id <= 0)
    {
      return false;
    }
    ids_[next_].store(id, std::memory_order_release);
    next_ = static_cast<uint8_t>((next_ + 1) % N);
    return true;
  }

  // True when `id` (> 0) is one of the last N recorded ids. Any task.
  bool contains(int id) const
  {
    if (id <= 0)
    {
      return false;
    }
    for (const std::atomic<int> &slot : ids_)
    {
      if (slot.load(std::memory_order_acquire) == id)
      {
        return true;
      }
    }
    return false;
  }

  // Forgets every id (a new client session numbers its messages again). Writer only, while no insert runs.
  void clear()
  {
    for (std::atomic<int> &slot : ids_)
    {
      slot.store(0, std::memory_order_release);
    }
    next_ = 0;
  }

private:
  std::atomic<int> ids_[N] = {};
  uint8_t next_ = 0; // written only by the writer
};

// True when the received topic (`topic`, `topic_len` bytes, not NUL-terminated) is exactly `want` (non-empty, at most
// `max_len` bytes). A negative or longer topic never matches.
bool answer_topic_match(const char *topic, int topic_len, std::string_view want, std::size_t max_len);

// What the owner does with the answer subscription.
enum class SubAction : uint8_t
{
  None = 0,
  Subscribe,   // subscribe `current`
  Resubscribe, // unsubscribe `subscribed`, then subscribe `current`
  Unsubscribe, // unsubscribe `subscribed` (no answer awaited any more)
};

// Decision from the connection, the topic subscribed now ("" = none) and the topic the notifier wants now ("" = none).
// Not connected: None (the broker forgets the subscription with the session; the owner clears `subscribed`).
SubAction subscription_action(bool connected, std::string_view subscribed, std::string_view current);

} // namespace mqtt_model

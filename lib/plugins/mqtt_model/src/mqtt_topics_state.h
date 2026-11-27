#pragma once

// Topic state of the MQTT plugin across a settings change (docs/clu-plugins.md 12.5, 12.7):
//   - AvailabilityTopic: the "<prefix>/status" topic the running client announced (last will and "online"); a prefix
//     or client id change must send "offline" there, not to the new topic, or the old one keeps a retained
//     "online" for good (a clean disconnect fires no last will),
//   - refresh_step: when the channels are bound again; the default channel topics are built from the prefix, so a
//     taken settings change binds them again even when the port outputs did not move.
//
// Pure logic, no shared state: each object is used by one task (the MQTT owner task).

#include <cstddef>
#include <cstdio>

namespace mqtt_model
{

// Availability topic of the running client, `N` bytes with the NUL.
template <std::size_t N>
class AvailabilityTopic
{
public:
  // The client starts with `topic` as its last will topic; false (nothing announced) when it does not fit.
  bool started(const char *topic)
  {
    const int n = std::snprintf(topic_, N, "%s", topic != nullptr ? topic : "");
    if (n < 0 || static_cast<std::size_t>(n) >= N)
    {
      topic_[0] = '\0';
      return false;
    }
    return true;
  }

  // The client stopped: nothing is announced any more.
  void stopped()
  {
    topic_[0] = '\0';
  }

  // Topic of "online" after a connection and of "offline" at the stop: the one of the start, "" when none.
  const char *topic() const
  {
    return topic_;
  }

private:
  char topic_[N] = {};
};

// What the binding refresh of one pass does.
struct RefreshStep
{
  bool copy = false;   // copy the port-outputs snapshot
  bool rebind = false; // bind every channel again (topics, ports) and re-check the bindings
};

// `outputs_moved`: the port-outputs seq differs from the bound one; `inputs_moved`: the input mirror wants inputs and
// their seq moved (copy only); `settings_taken`: broker settings were taken since the last binding.
constexpr RefreshStep refresh_step(bool outputs_moved, bool inputs_moved, bool settings_taken)
{
  const bool rebind = outputs_moved || settings_taken;
  return RefreshStep{rebind || inputs_moved, rebind};
}

} // namespace mqtt_model

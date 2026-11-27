// GATE ALARM command queue (docs/gate-alarm/alarm.md 4.1, D13): bounded, a newer command for the same target
// replaces the pending one, at most `per_target_per_s` commands per target leave in any 1000 ms window, and released
// commands are watched for confirmation (the mapped value reaching the expected value within `unconfirmed_ms`).
// Not thread-safe; one owning task (the task that publishes on MQTT).
#pragma once

#include "bewave_command.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace bewave_map
{

// One queued command.
struct Command
{
  TargetKind kind = TargetKind::Zone;
  std::uint16_t nr = 0; // zone Nr, device id or scene Nr
  Action action = Action::Arm;
};

// Counters shown on the dashboard.
struct QueueCounters
{
  std::uint32_t sent = 0;
  std::uint32_t coalesced = 0;
  std::uint32_t refused = 0;
  std::uint32_t dropped = 0;
  std::uint32_t unconfirmed = 0;
};

// Result of Queue::push.
enum class PushResult : std::uint8_t
{
  Queued,
  Coalesced, // replaced a pending command of the same target
  Full,
};

// Window of the per-target rate limit (D13: "per second").
inline constexpr std::uint32_t kRateWindowMs = 1000;

class Queue
{
public:
  Queue(std::uint16_t depth, std::uint8_t per_target_per_s, std::uint32_t unconfirmed_ms)
      : depth_(depth), per_s_(per_target_per_s), unconfirmed_ms_(unconfirmed_ms)
  {
  }

  // True when push would refuse `c` (no pending command of its target and no free place).
  bool full_for(const Command &c) const;
  // Queues `c` or replaces the pending command of its target (counted coalesced).
  PushResult push(const Command &c);
  // Releases the oldest command whose target is under the rate limit at `now_ms`; false when none. A held command
  // stays queued.
  bool take_ready(std::uint32_t now_ms, Command &out);
  // Puts a released command that could not be published back at the head of the queue (not counted); a newer
  // pending command of the same target wins and `c` is dropped silently.
  void restore(const Command &c);
  // Records `c` as published at `now_ms`: counted sent, counted against its target's rate and watched for
  // confirmation (scene START is not watched). A released command that is not published is not recorded.
  void mark_sent(const Command &c, std::uint32_t now_ms);
  // Confirmation watch: `value_of` returns the mapped value of a target (-1 unknown). A value equal to the expected
  // one confirms (also when it was equal already at release); still different `unconfirmed_ms` after release counts
  // `unconfirmed` once. Scene START is never watched.
  void watch(std::uint32_t now_ms, const std::function<std::int8_t(const Command &)> &value_of);

  std::size_t size() const { return pending_.size(); }
  QueueCounters &counters() { return counters_; }
  const QueueCounters &counters() const { return counters_; }

  // Expected value of a watched action: Arm/SwitchOn 1, Disarm/SwitchOff 0.
  static std::int8_t expected(Action a) { return (a == Action::Arm || a == Action::SwitchOn) ? 1 : 0; }

private:
  // Release time of one command of a target.
  struct Sent
  {
    TargetKind kind;
    std::uint16_t nr;
    std::uint32_t at_ms;
  };
  // A released command waiting for confirmation.
  struct Watched
  {
    Command cmd;
    std::uint32_t at_ms;
  };

  bool under_rate(const Command &c, std::uint32_t now_ms);

  std::uint16_t depth_;
  std::uint8_t per_s_;
  std::uint32_t unconfirmed_ms_;
  std::vector<Command> pending_; // oldest first
  std::vector<Sent> history_;
  std::vector<Watched> watched_;
  QueueCounters counters_;
};

} // namespace bewave_map

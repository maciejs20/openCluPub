#pragma once

// Counter of failed UDP sends of the Grenton module (0.2.7): every failed datagram is counted (shown on the
// dashboard as /api/status grenton.udp_send_failed), but only the first failure of a burst is logged and the
// end of the burst is logged once with the number of failures in it ("recovered after N failures").  A burst
// runs from a failed send to the next successful one.  Pure state, no logging; one owner task (grenton).
// should_retry_send() (0.2.11) decides whether a refused datagram is sent again before it counts as failed.

#include <cstdint>

namespace grenton::task_loop
{

// What the caller logs after one send.
enum class SendNote : std::uint8_t
{
  None,         // nothing to log
  FirstFailure, // the first failure of a burst: log it with errno and the free internal RAM
  Recovered,    // a send succeeded after a burst: log "recovered after burst() failures"
};

// Whether a datagram that sendto() refused with `err` is sent again: only ENOMEM (no Wi-Fi TX buffer, a
// transient full queue) and only while `retries_done` < `max_retries`.  Any other errno is final at once.
bool should_retry_send(int err, std::uint8_t retries_done, std::uint8_t max_retries);

// Burst state machine of failed sends (see the file comment); one owner task.
class SendFailures
{
public:
  // Records the result of one send.  Returns what to log.
  SendNote on_send(bool ok);
  // Failed sends since start (saturates at UINT32_MAX).
  std::uint32_t total() const { return total_; }
  // Failures of the running burst, or of the burst that the last Recovered note ended.
  std::uint32_t burst() const { return burst_; }

private:
  std::uint32_t total_ = 0;
  std::uint32_t burst_ = 0;
  bool failing_ = false;
};

} // namespace grenton::task_loop

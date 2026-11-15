#pragma once

// Retransmission timer of one TFTP transaction, like RTCS TFTP_timeout_* of CLU 5.15.24 (N:163215-163300): first
// timeout 100 ms, Karn/Jacobson update of the smoothed round trip from packets that were not retransmitted, the timeout
// doubled (at most 1000 ms) on every expiry.  Pure logic without a clock of its own: every call takes the current
// millisecond time.  Used by tftp::Server only, from one task; wraps of the clock are handled by unsigned difference.

#include <cstdint>

namespace tftp
{

// TFTP_timeout_init: first timeout and smoothed round trip (ms).
constexpr std::uint32_t kTimerInitialMs = 100;
// TFTP_timeout_left: cap of the doubled timeout after an expiry (ms).
constexpr std::uint32_t kTimerMaxMs = 1000;

class Timer
{
public:
  // TFTP_timeout_init: start of the measured interval at `now_ms`, timeout and smoothed round trip 100 ms, deviation
  // 0; returns the timeout.
  std::uint32_t init(std::uint32_t now_ms)
  {
    start_ = now_ms;
    valid_ = true;
    timeout_ = kTimerInitialMs;
    srtt_ = static_cast<std::int32_t>(kTimerInitialMs);
    rttvar_ = 0;
    return timeout_;
  }

  // TFTP_timeout_restart (a repeated packet of the peer): new interval start, the round trip of this interval is not
  // measured; returns the unchanged timeout.
  std::uint32_t restart(std::uint32_t now_ms)
  {
    start_ = now_ms;
    valid_ = false;
    return timeout_;
  }

  // TFTP_timeout_update (the expected packet came): when the interval was not a retransmission, the measured round
  // trip moves srtt by err/8 and rttvar by (|err| - rttvar)/4 (arithmetic shifts, both at least 1) and the timeout
  // becomes srtt + 4 * rttvar (no cap here, as on the CLU); then a new measured interval starts.  Returns the timeout.
  std::uint32_t update(std::uint32_t now_ms)
  {
    if (valid_)
    {
      std::int32_t err = static_cast<std::int32_t>(now_ms - start_) - srtt_;
      srtt_ += err >> 3;
      if (srtt_ == 0)
      {
        srtt_ = 1;
      }
      if (err < 0)
      {
        err = -err;
      }
      rttvar_ += (err - rttvar_) >> 2;
      if (rttvar_ == 0)
      {
        rttvar_ = 1;
      }
      timeout_ = static_cast<std::uint32_t>(srtt_ + rttvar_ * 4);
    }
    start_ = now_ms;
    valid_ = true;
    return timeout_;
  }

  // TFTP_timeout_left: true when the timeout has run out at `now_ms` (at least `timeout` ms since the interval start);
  // the interval then starts again unmeasured and the timeout doubles up to kTimerMaxMs.
  bool expire(std::uint32_t now_ms)
  {
    if (now_ms - start_ < timeout_)
    {
      return false;
    }
    start_ = now_ms;
    valid_ = false;
    const std::uint32_t doubled = timeout_ * 2u;
    timeout_ = doubled > kTimerMaxMs ? kTimerMaxMs : doubled;
    return true;
  }

  // Milliseconds left until the timeout runs out at `now_ms` (0 when it already has).
  std::uint32_t left_ms(std::uint32_t now_ms) const
  {
    const std::uint32_t used = now_ms - start_;
    return used >= timeout_ ? 0u : timeout_ - used;
  }

  // Current timeout in milliseconds.
  std::uint32_t timeout() const
  {
    return timeout_;
  }

private:
  std::uint32_t start_ = 0;
  bool valid_ = false;
  std::uint32_t timeout_ = kTimerInitialMs;
  std::int32_t srtt_ = static_cast<std::int32_t>(kTimerInitialMs);
  std::int32_t rttvar_ = 0;
};

} // namespace tftp

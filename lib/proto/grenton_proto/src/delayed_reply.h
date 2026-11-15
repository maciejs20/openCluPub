#pragma once

// Countdown of the delayed resp_refresh_modules answer (pure logic, no hardware).  The CLU arms it
// with the discovery delay formula when req_refresh_modules arrives and counts it down in its UDP
// timer only while no discovery answer is waiting (`else if` in Udp_TimerEvent), so a pending
// discovery pauses it (F-09b).  The owner calls step() from its loop; one thread only.

#include <cstdint>

namespace grenton::proto
{

class PausableCountdown
{
public:
  // Starts (or restarts) the countdown of `delay_ms` at time `now_ms`.
  void arm(std::uint32_t delay_ms, std::uint32_t now_ms)
  {
    armed_ = true;
    left_ms_ = delay_ms;
    last_ms_ = now_ms;
  }

  // Stops the countdown without firing.
  void cancel()
  {
    armed_ = false;
    left_ms_ = 0;
  }

  // True while the countdown runs.
  bool armed() const
  {
    return armed_;
  }

  // Milliseconds still to count; 0 when not armed.
  std::uint32_t left_ms() const
  {
    return armed_ ? left_ms_ : 0;
  }

  // Advances to `now_ms`.  Time that passes while `paused` is not counted.  Returns true once, when
  // the countdown reaches zero (it is then disarmed).
  bool step(std::uint32_t now_ms, bool paused)
  {
    if (!armed_)
    {
      return false;
    }
    const std::uint32_t elapsed = now_ms - last_ms_;
    last_ms_ = now_ms;
    if (paused)
    {
      return false;
    }
    left_ms_ = elapsed >= left_ms_ ? 0 : left_ms_ - elapsed;
    if (left_ms_ != 0)
    {
      return false;
    }
    armed_ = false;
    return true;
  }

private:
  bool armed_ = false;
  std::uint32_t left_ms_ = 0;
  std::uint32_t last_ms_ = 0;
};

} // namespace grenton::proto

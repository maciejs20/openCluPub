// Transmit guard of the TF-Bus module (tfbus_guard.h): character time, transmission limit, send permission, the
// latched timing trip and the receive blanking window.
#include "tfbus_guard.h"

namespace tfbus::guard
{

namespace
{

// µs per second.
constexpr uint64_t kUsPerS = 1000000;

}  // namespace

// Any waiting byte means the CLU has moved on.
bool request_is_stale(std::size_t bytes_after_frame) noexcept
{
  return bytes_after_frame > 0;
}

// A queued event is dated back to the start of the pass that kept the task from it.
uint64_t arrival_upper_bound(uint64_t dequeue_us, uint64_t loop_start_us, bool was_waiting) noexcept
{
  return was_waiting ? loop_start_us : dequeue_us;
}

// 10 bits × 1e6 / baud, rounded up.
uint32_t char_us(uint32_t baud) noexcept
{
  const uint64_t b = baud == 0 ? 1 : baud;
  return static_cast<uint32_t>((kBitsPerChar * kUsPerS + b - 1) / b);
}

// (len + 1) characters of 10 bits, rounded up as a whole, plus the margin.
uint32_t tx_limit_us(uint8_t len, uint32_t baud, uint32_t margin_us) noexcept
{
  const uint64_t b = baud == 0 ? 1 : baud;
  const uint64_t bits = (static_cast<uint64_t>(len) + 1) * kBitsPerChar;
  return static_cast<uint32_t>((bits * kUsPerS + b - 1) / b + margin_us);
}

// Limit in µs rounded up to ms, plus one tick.
uint32_t tx_wait_ms(uint8_t len, uint32_t baud, uint32_t margin_us) noexcept
{
  constexpr uint32_t kUsPerMs = 1000;
  return (tx_limit_us(len, baud, margin_us) + kUsPerMs - 1) / kUsPerMs + 1;
}

// Only replies, sent or refused for the closed window.
bool latency_counts(Reason reason, Verdict v) noexcept
{
  return reason == Reason::Reply && (v == Verdict::Ok || v == Verdict::OutsideWindow);
}

// Character time taken once from the line rate.
Guard::Guard(const Config &config) noexcept : config_(config), char_us_(char_us(config.baud)) {}

// Opens the reply window.
void Guard::on_request(uint64_t now_us) noexcept
{
  has_request_ = true;
  request_us_ = now_us;
}

// Rules in a fixed order: trip, listen only, length, busy, reply window.
Verdict Guard::may_send(Reason reason, uint8_t len, uint64_t now_us) const noexcept
{
  if (tripped())
  {
    return Verdict::Tripped;
  }
  if (!config_.transmit)
  {
    return Verdict::ListenOnly;
  }
  if (len == 0 || len > kMaxFrameLen)
  {
    return Verdict::BadLength;
  }
  if (transmitting_)
  {
    return Verdict::Busy;
  }
  if (reason == Reason::Reply)
  {
    const bool in_window =
        has_request_ && now_us >= request_us_ && now_us - request_us_ <= config_.reply_window_us;
    if (!in_window)
    {
      return Verdict::OutsideWindow;
    }
  }
  return Verdict::Ok;
}

// Starts tracking a transmission: limit from its length, blanking from now on.
void Guard::on_tx_start(uint8_t len, uint64_t now_us) noexcept
{
  transmitting_ = true;
  has_tx_ = true;
  tx_start_us_ = now_us;
  tx_limit_us_ = tx_limit_us(len, config_.baud, config_.trip_margin_us);
}

// Ends the transmission and checks its duration.
Trip Guard::on_tx_done(uint64_t now_us) noexcept
{
  if (transmitting_)
  {
    finish(now_us);
  }
  return trip_;
}

// Trips a transmission that has run past its limit.
Trip Guard::check(uint64_t now_us) noexcept
{
  if (transmitting_ && now_us >= tx_start_us_ && now_us - tx_start_us_ > tx_limit_us_)
  {
    finish(now_us);
  }
  return trip_;
}

// A failed wait without a trip still closes the transmission.
TxEnd Guard::end_tx(bool wait_ok, uint64_t now_us) noexcept
{
  TxEnd e;
  if (wait_ok)
  {
    e.trip = on_tx_done(now_us);
    return e;
  }
  e.trip = check(now_us);
  if (transmitting_)
  {
    finish(now_us);
    e.wait_timeout = true;
    e.trip = trip_;
  }
  return e;
}

// From TX start until the blanking end; nothing before the first transmission.
bool Guard::rx_blanked(uint64_t now_us) const noexcept
{
  if (!has_tx_)
  {
    return false;
  }
  return transmitting_ || now_us < blank_end_us_;
}

// Duration (a clock going backwards counts as 0), latched trip above the limit, blanking until one character later.
void Guard::finish(uint64_t now_us) noexcept
{
  transmitting_ = false;
  const uint64_t took = now_us >= tx_start_us_ ? now_us - tx_start_us_ : 0;
  last_tx_us_ = took > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(took);
  if (took > tx_limit_us_)
  {
    trip_ = Trip::Overrun;
  }
  blank_end_us_ = now_us + char_us_;
}

}  // namespace tfbus::guard

// Modbus RTU master transaction state machine (see modbus_transaction.h): frame build, deadline, echo discard and
// the response parse.

#include "modbus_transaction.h"

#include <cstring>

namespace modbus_rtu
{
namespace
{

// Least characters assumed still to come while the response length is not known yet (address, function, count).
constexpr std::size_t kMinRemaining = 3;

// True for the single writes whose normal response equals the request.
bool is_single_write(Function fc)
{
  return fc == Function::WriteSingleCoil || fc == Function::WriteSingleRegister;
}

// Error of a finished parse.
TxError error_of(ParseResult r)
{
  switch (r)
  {
  case ParseResult::Ok: return TxError::None;
  case ParseResult::Exception: return TxError::Exception;
  case ParseResult::Crc: return TxError::Crc;
  case ParseResult::Length: return TxError::Length;
  case ParseResult::Function: return TxError::Function;
  case ParseResult::Frame:
  case ParseResult::Incomplete: break;
  }
  return TxError::Frame;
}

// True when `a` is at or after `b` on the wrapping millisecond clock.
bool reached(uint32_t a, uint32_t b)
{
  return static_cast<int32_t>(a - b) >= 0;
}

} // namespace

// API text of the bus statistics (docs/api.md rs485[].last_error) and of the owner's result.
const char *tx_error_name(TxError e)
{
  switch (e)
  {
  case TxError::None: return "none";
  case TxError::Timeout: return "timeout";
  case TxError::Crc: return "crc";
  case TxError::Frame:
  case TxError::Length:
  case TxError::Function: return "frame"; // one API text for every frame fault (docs/api.md)
  case TxError::Exception: return "exception";
  case TxError::Aborted: return "aborted";
  }
  return "none";
}

// Only from Idle / Done / Error: one transaction in flight per bus.
bool Transaction::start(const Request &r, const SerialParams &serial, uint16_t timeout_ms, bool echo_possible,
                        EchoMode echo)
{
  if (state_ == TxState::Tx || state_ == TxState::Wait)
  {
    return false;
  }
  const std::size_t n = build_request(r, frame_, sizeof frame_);
  if (n == 0)
  {
    return false;
  }
  request_ = r;
  response_ = Response{};
  frame_len_ = n;
  rx_len_ = 0;
  char_us_ = timing(serial).char_us;
  timeout_ms_ = timeout_ms;
  echo_possible_ = echo_possible;
  echo_ = echo;
  echo_stripped_ = false;
  error_ = TxError::None;
  state_ = TxState::Tx;
  return true;
}

// The deadline counts from the end of the transmission.
void Transaction::sent(uint32_t now_ms)
{
  if (state_ != TxState::Tx)
  {
    return;
  }
  deadline_ms_ = now_ms + timeout_ms_;
  state_ = TxState::Wait;
}

// A broadcast expects nothing (its echo is dropped); more than echo + largest frame is a frame error.
void Transaction::receive(const uint8_t *data, std::size_t n, uint32_t now_ms)
{
  if (state_ != TxState::Wait || n == 0 || request_.unit == kBroadcast)
  {
    return;
  }
  if (rx_len_ + n > sizeof rx_)
  {
    finish(TxError::Length);
    return;
  }
  std::memcpy(rx_ + rx_len_, data, n);
  rx_len_ += n;
  strip_echo();
  try_parse(now_ms);
}

// Echo rules of the header comment; the stripped copy leaves the response at the start of the buffer.
void Transaction::strip_echo()
{
  if (!echo_possible_ || echo_stripped_ || echo_ == EchoMode::Absent || rx_len_ < frame_len_ ||
      std::memcmp(rx_, frame_, frame_len_) != 0)
  {
    return;
  }
  // FC 5/6 with an unknown mode: one copy may be the response itself; only bytes after it prove the echo.
  if (is_single_write(request_.fc) && echo_ == EchoMode::Unknown && rx_len_ == frame_len_)
  {
    return;
  }
  std::memmove(rx_, rx_ + frame_len_, rx_len_ - frame_len_);
  rx_len_ -= frame_len_;
  echo_stripped_ = true;
}

// True while the buffer may still be (the start of) the echo: a proper prefix of the sent frame, or for FC 5/6 a
// whole copy that only following bytes or the deadline can classify.
bool Transaction::holds_for_echo() const
{
  const bool candidate = echo_possible_ && !echo_stripped_ && echo_ != EchoMode::Absent && rx_len_ <= frame_len_ &&
                         std::memcmp(rx_, frame_, rx_len_) == 0;
  return candidate && (rx_len_ < frame_len_ || is_single_write(request_.fc));
}

// Moves the deadline to the time the remaining characters of a started response need plus the timeout.  Not while
// only the echo arrived (the response has not started).
void Transaction::extend_deadline(uint32_t now_ms)
{
  if (rx_len_ == 0)
  {
    return;
  }
  const std::size_t want = expected_response_length(request_, rx_, rx_len_);
  const std::size_t remaining = want > rx_len_ ? want - rx_len_ : kMinRemaining;
  const uint32_t next = now_ms + static_cast<uint32_t>((remaining * char_us_ + 999u) / 1000u) + timeout_ms_;
  if (reached(next, deadline_ms_))
  {
    deadline_ms_ = next;
  }
}

// Holds for a possible echo; otherwise parses: incomplete moves the deadline, a frame (normal or exception) teaches
// the echo mode, any other result ends the transaction.
void Transaction::try_parse(uint32_t now_ms)
{
  if (holds_for_echo())
  {
    return;
  }
  const ParseResult r = parse_response(request_, rx_, rx_len_, response_);
  if (r == ParseResult::Incomplete)
  {
    extend_deadline(now_ms);
    return;
  }
  if ((r == ParseResult::Ok || r == ParseResult::Exception) && echo_possible_ && echo_ == EchoMode::Unknown)
  {
    echo_ = echo_stripped_ ? EchoMode::Present : EchoMode::Absent;
  }
  finish(error_of(r));
}

// At the deadline: broadcast done, a lone FC 5/6 copy is the response (no echo on this bus), else timeout.
void Transaction::poll(uint32_t now_ms)
{
  if (state_ != TxState::Wait || !reached(now_ms, deadline_ms_))
  {
    return;
  }
  if (request_.unit == kBroadcast)
  {
    finish(TxError::None);
    return;
  }
  const bool lone_copy = echo_possible_ && !echo_stripped_ && echo_ == EchoMode::Unknown &&
                         is_single_write(request_.fc) && rx_len_ == frame_len_ &&
                         std::memcmp(rx_, frame_, frame_len_) == 0;
  if (lone_copy && parse_response(request_, rx_, rx_len_, response_) == ParseResult::Ok)
  {
    echo_ = EchoMode::Absent;
    finish(TxError::None);
    return;
  }
  finish(TxError::Timeout);
}

// Only a transaction in flight.
void Transaction::abort()
{
  if (state_ == TxState::Tx || state_ == TxState::Wait)
  {
    finish(TxError::Aborted);
  }
}

// Idle; the result fields stay until the next start().
void Transaction::reset()
{
  state_ = TxState::Idle;
}

// Done for None, Error otherwise.
void Transaction::finish(TxError e)
{
  error_ = e;
  state_ = e == TxError::None ? TxState::Done : TxState::Error;
}

} // namespace modbus_rtu

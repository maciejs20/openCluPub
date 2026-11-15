#pragma once

// One Modbus RTU master transaction as a state machine without I/O: idle -> tx -> wait -> done | error.  The bus
// owner (src/plugins/rs485/) writes frame() to the UART, calls sent() when the transmitter is empty, feeds what
// arrives with receive() and calls poll() with the clock; the wait is a deadline, never a block.  One instance per
// bus; not thread safe (the owner's task only).
//
// Echo: a bus without a DE line (the board UART, auto-direction converters) may receive its own request before
// the response.  With `echo_possible` a leading copy of the sent frame is discarded.  For FC 5/6 the normal response
// equals the request, so the bus remembers what it saw (EchoMode): Present -> the first copy is the echo, Absent ->
// no discard; Unknown -> a single copy followed by the deadline is taken as the response (the bus then learns
// Absent), two copies as echo + response (Present).  Any other function teaches the mode from its first response.
//
// Deadline: `timeout_ms` after sent() for the first response byte; while a response arrives the deadline moves to
// the time its remaining characters need plus the timeout.  A broadcast (unit 0) expects no response: it ends Done
// at the deadline (the turnaround delay).

#include <cstddef>
#include <cstdint>

#include "modbus_frame.h"

namespace modbus_rtu
{

enum class TxState : uint8_t
{
  Idle = 0,
  Tx,    // frame() waits to be written / is being sent
  Wait,  // waiting for the response (deadline)
  Done,  // response parsed (response())
  Error, // error()
};

// Failure of a transaction; Aborted when the bus was reconfigured or stopped with the transaction in flight.
enum class TxError : uint8_t
{
  None = 0,
  Timeout,
  Crc,
  Frame,
  Exception,
  Aborted,
  Length,   // response longer than expected or with a wrong byte count (GATE ErrorCode -4)
  Function, // response with another function code (GATE ErrorCode -5)
};

// What the bus knows about receiving its own request.
enum class EchoMode : uint8_t
{
  Unknown = 0,
  Present,
  Absent,
};

// English name of an error ("none", "timeout", "crc", "frame", "exception", "aborted") – also the API text.
const char *tx_error_name(TxError e);

class Transaction
{
public:
  // Builds the frame of `r` and enters Tx.  false (state unchanged) for an invalid request or a transaction in
  // flight (Tx / Wait).
  bool start(const Request &r, const SerialParams &serial, uint16_t timeout_ms, bool echo_possible, EchoMode echo);

  const uint8_t *frame() const { return frame_; }
  std::size_t frame_length() const { return frame_len_; }

  // The transmitter is empty at `now_ms`: Tx -> Wait with the deadline.
  void sent(uint32_t now_ms);

  // Bytes received at `now_ms` (Wait only; other states drop them).  May end the transaction.
  void receive(const uint8_t *data, std::size_t n, uint32_t now_ms);

  // Clock: at the deadline Wait ends (timeout, broadcast done, or the FC 5/6 single copy with an unknown echo).
  void poll(uint32_t now_ms);

  // Ends a transaction in flight with TxError::Aborted.
  void abort();

  // Back to Idle after the owner took the result.
  void reset();

  TxState state() const { return state_; }
  TxError error() const { return error_; }
  const Request &request() const { return request_; }
  const Response &response() const { return response_; }
  // Echo mode the bus should keep after this transaction (its input when nothing was learnt).
  EchoMode echo_learnt() const { return echo_; }

private:
  // Removes a complete leading echo from the buffer when the echo rules allow it.
  void strip_echo();
  // True while the received bytes may still be the echo.
  bool holds_for_echo() const;
  // Moves the deadline while a response arrives.
  void extend_deadline(uint32_t now_ms);
  // Parses the buffer; ends the transaction on a complete frame or an error.
  void try_parse(uint32_t now_ms);
  void finish(TxError e);

  Request request_{};
  Response response_{};
  uint8_t frame_[kMaxAdu] = {};
  std::size_t frame_len_ = 0;
  uint8_t rx_[kMaxAdu * 2] = {};
  std::size_t rx_len_ = 0;
  uint32_t char_us_ = 0;
  uint32_t deadline_ms_ = 0;
  uint16_t timeout_ms_ = 0;
  TxState state_ = TxState::Idle;
  TxError error_ = TxError::None;
  EchoMode echo_ = EchoMode::Unknown;
  bool echo_possible_ = false;
  bool echo_stripped_ = false;
};

} // namespace modbus_rtu

#pragma once

// Trace of the TFTP flow per transaction (Z-862, audit A3-07): a request that opens a transaction (RRQ/WRQ) and an
// ERROR the server sends get a trace line of their own; every other packet (DATA, ACK) is only counted and one summary
// line follows when the transaction ends, so a 600 KB upload logs a few lines instead of one per block.  Pure logic,
// no logging; used by the grenton task only.

#include <cstdint>
#include <optional>

namespace tftp
{

// RFC 1350 opcodes the trace looks at.
constexpr std::uint8_t kTraceOpRrq = 1;
constexpr std::uint8_t kTraceOpWrq = 2;
constexpr std::uint8_t kTraceOpError = 5;

// Packets of one finished transaction.
struct TraceTally
{
  std::uint32_t in = 0;
  std::uint32_t out = 0;
};

class TransferTrace
{
public:
  // Counts one received packet (opcode `in_op`) and the answer sent to it (opcode `out_op`, 0 when none); returns
  // true when this packet gets its own trace line (a request or an ERROR answer).
  bool on_packet(std::uint8_t in_op, std::uint8_t out_op)
  {
    ++tally_.in;
    if (out_op != 0)
    {
      ++tally_.out;
    }
    return in_op == kTraceOpRrq || in_op == kTraceOpWrq || out_op == kTraceOpError;
  }

  // Takes the transaction state after a packet or a timer step (`open`: the server still holds a transaction).
  // Returns the counts once, when a transaction that was open has ended (counts reset); nullopt otherwise.
  std::optional<TraceTally> after(bool open)
  {
    const bool ended = was_open_ && !open;
    was_open_ = open;
    if (!ended)
    {
      return std::nullopt;
    }
    const TraceTally done = tally_;
    tally_ = {};
    return done;
  }

  // Call before on_packet() when that packet closed the open transaction and started the next one (the server stays
  // busy, so after() cannot see the end, Z-888).  Returns the counts of the closed transaction (counts reset, so that
  // packet counts for the next one); nullopt when none was open.
  std::optional<TraceTally> on_replaced()
  {
    return after(false);
  }

private:
  TraceTally tally_{};
  bool was_open_ = false;
};

} // namespace tftp

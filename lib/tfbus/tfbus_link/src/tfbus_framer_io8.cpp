// IO8 receive step of the TF-Bus framer (tfbus_framer_steps.h): the decisions of IO_MODULE_DIN_8 2.0.2
// `FrameParser__rx_byte` 0x4350, with the length lookup of `TfBus__find_table` 0x3720 (`ReqTable__knows` 0x44EE,
// `ReqTable__payload_len` 0x452E, `HwObjTable__knows` 0x463A).  No inter-byte time-out: a stale partial frame is
// pushed out by the next frame's XOR failure.
#include "tfbus_framer_steps.h"

#include "tfbus_xor.h"

namespace tfbus::link::detail
{

namespace
{

// Index of the first AA at or after `from`, or count when there is none.
uint8_t next_sync(const RxBuffer &rx, uint8_t from) noexcept
{
  uint8_t i = from;
  while (i < rx.count && rx.buf[i] != kSync)
  {
    ++i;
  }
  return i;
}

}  // namespace

// Handler table first, then the known list; a record frame (0xF0 only) takes its length from byte 3.
int io8_payload_len(const uint8_t *frame) noexcept
{
  const uint8_t code = frame[2];
  if (code == kCodeRecords)
  {
    return frame[3];
  }
  const int handler = table_len(kIo8Handlers, code);
  return handler >= 0 ? handler : table_len(kKnownList, code);
}

// One IO8 parser pass after an appended byte; any thread that owns rx.
bool io8_step(RxBuffer &rx, Frame &out) noexcept
{
  if (rx.count < 2)
  {
    return false;
  }
  // Byte 0 not AA: drop up to the first AA (all bytes when there is none).
  if (rx.buf[0] != kSync)
  {
    rx.drop(next_sync(rx, 0));
  }
  if (rx.count < kFrameOverhead)
  {
    return false;
  }
  bool done = false;
  const int n = rx.buf[1] == kReplyAddress ? -1 : io8_payload_len(rx.buf.data());
  if (n >= 0 && n + kFrameOverhead < kMaxFrameLimit)
  {
    if (rx.count < n + kFrameOverhead)
    {
      return false;
    }
    // The module checks the last received byte against the XOR of all before it.
    if (!xor_ok(rx.buf.data(), rx.count))
    {
      ++rx.xor_errors;
      rx.drop(next_sync(rx, 1));
      return false;
    }
    rx.take(rx.count, out);
    done = true;
  }
  // Address 0, unknown code, too long a frame or a frame handed over: the buffer is cleared.
  rx.clear();
  return done;
}

}  // namespace tfbus::link::detail

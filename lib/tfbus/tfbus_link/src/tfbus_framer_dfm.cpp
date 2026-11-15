// DFM receive step of the TF-Bus framer (tfbus_framer_steps.h): the decisions of DIGITAL_IN_FM 1.1.4
// `tfb_rx_parse` 0x40e4 (code base C, behaviour of DIGITAL_INPUT_MINI_FM) with `map_cmd_accepts` 0x2b36 /
// `map_cmd_payload_len` 0x2b58 and the record map for codes 0x10 and 0xF0.
//
// Clear/shift rule of `tfb_rx_parse` 0x40e4 (from the code):
// - with >= 2 bytes the sync point is the first AA followed by a byte other than AA, searched while index + 2 <
//   count; the bytes before it are dropped; with no sync point all bytes but the last two are dropped;
// - with >= 4 bytes: address 0, an unknown code, a length n with n + 4 >= 31 and a wrong XOR all clear the whole
//   buffer (no shift to the next AA, unlike IO8); fewer than n + 4 bytes wait; a right XOR hands the frame over and
//   clears.
// - No inter-byte time-out: the parser reads no clock.
#include "tfbus_framer_steps.h"

#include "tfbus_xor.h"

namespace tfbus::link::detail
{

namespace
{

// True when byte i is AA and byte i + 1 is not AA.
bool sync_at(const RxBuffer &rx, uint8_t i) noexcept
{
  return rx.buf[i] == kSync && rx.buf[i + 1] != kSync;
}

// Drops the bytes before the sync point (`tfb_rx_parse` 0x40e4 search loop).
void resync(RxBuffer &rx) noexcept
{
  uint8_t i = 0;
  bool found = sync_at(rx, 0);
  while (!found && i + 2 < rx.count)
  {
    ++i;
    found = sync_at(rx, i);
  }
  if (i != 0)
  {
    rx.drop(i);
  }
}

}  // namespace

// Record codes 0x10 and 0xF0 take the length from byte 3; other codes only from the 22-entry list.
int dfm_payload_len(const uint8_t *frame) noexcept
{
  const uint8_t code = frame[2];
  if (code == kCodeRecords || code == kCodeRecordsAlt)
  {
    return frame[3];
  }
  return table_len(kKnownList, code);
}

// One DFM parser pass after an appended byte; any thread that owns rx.
bool dfm_step(RxBuffer &rx, Frame &out) noexcept
{
  if (rx.count > 1)
  {
    resync(rx);
  }
  if (rx.count < kFrameOverhead)
  {
    return false;
  }
  bool done = false;
  const int n = rx.buf[1] == kReplyAddress ? -1 : dfm_payload_len(rx.buf.data());
  if (n >= 0 && n + kFrameOverhead < kMaxFrameLimit)
  {
    if (rx.count < n + kFrameOverhead)
    {
      return false;
    }
    if (xor_ok(rx.buf.data(), rx.count))
    {
      rx.take(rx.count, out);
      done = true;
    }
    else
    {
      ++rx.xor_errors;
    }
  }
  rx.clear();
  return done;
}

}  // namespace tfbus::link::detail

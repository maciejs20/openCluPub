#pragma once

// Receive buffer of one TF-Bus framer (lib/tfbus/tfbus_link): the 30 bytes every imitated module keeps
// (tfbus_codes.h kRxBufferSize) with the append, drop-front and clear steps the module parsers use.
//
// Plain value type owned by one Framer: the thread that feeds the framer.

#include <array>
#include <cstdint>
#include <cstring>

#include "tfbus_codes.h"
#include "tfbus_frame.h"

namespace tfbus::link
{

// Bytes received so far and their count.
struct RxBuffer
{
  std::array<uint8_t, kRxBufferSize> buf{};
  uint8_t count = 0;
  // Frames the parser step dropped for a wrong XOR since construction (statistics only: no module keeps it, and
  // clear() leaves it).  Wraps at 2^32.
  uint32_t xor_errors = 0;

  // Appends a byte while the buffer has room; a byte past 30 is not taken (DFM reads at most 30 - count bytes,
  // SP appends while count < 30).
  void append(uint8_t b) noexcept
  {
    if (count < kRxBufferSize)
    {
      buf[count] = b;
      ++count;
    }
  }

  // Drops the first n bytes (n <= count) and moves the rest to the front.
  void drop(uint8_t n) noexcept
  {
    count = static_cast<uint8_t>(count - n);
    std::memmove(buf.data(), buf.data() + n, count);
  }

  // Empties the buffer and clears its bytes (IO8 `FrameParser__rx_byte` 0x4350 memclr after every frame).
  void clear() noexcept
  {
    count = 0;
    buf.fill(0);
  }

  // Copies the first n bytes into a frame.
  void take(uint8_t n, Frame &out) const noexcept
  {
    out = Frame{};
    std::memcpy(out.bytes.data(), buf.data(), n);
    out.len = n;
  }
};

}  // namespace tfbus::link

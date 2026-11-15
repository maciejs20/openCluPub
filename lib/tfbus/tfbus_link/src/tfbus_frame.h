#pragma once

// One TF-Bus frame of lib/tfbus/tfbus_link: a fixed 32-byte buffer and its length, used for the master frames the
// framers hand over and for the replies the builders write (docs/tfbus-spec.md §2).  Bytes past `len` are zero, so a
// handler that reads past the payload sees zeros like the IO8 module, which clears its buffer after every frame
// (IO8 `FrameParser__rx_byte` 0x4350).
//
// Plain value type, no heap: any thread, one owner at a time.

#include <array>
#include <cstdint>

#include "tfbus_codes.h"

namespace tfbus::link
{

// A frame: `AA addr code payload… XOR` (master) or `AA 00 L data… XOR` (reply).
struct Frame
{
  std::array<uint8_t, kFrameCapacity> bytes{};
  uint8_t len = 0;

  // Address byte (byte 1).
  uint8_t addr() const noexcept { return bytes[1]; }
  // Request code of a master frame (byte 2).
  uint8_t code() const noexcept { return bytes[2]; }
  // First payload byte of a master frame (byte 3).
  const uint8_t *payload() const noexcept { return bytes.data() + 3; }
  // Payload length of a master frame (length without AA, address, code and XOR).
  uint8_t payload_len() const noexcept
  {
    return len >= kFrameOverhead ? static_cast<uint8_t>(len - kFrameOverhead) : 0;
  }
};

}  // namespace tfbus::link

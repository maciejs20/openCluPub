#pragma once

// TF-Bus frame check byte (docs/tfbus-spec.md §2): XOR of every earlier byte of the frame, AA included
// (SP `tfb_xor` 0x6654, IO8 `FrameParser__rx_byte` 0x4350, DFM `tfb_rx_parse` 0x40e4).
//
// Pure functions: any thread.

#include <cstddef>
#include <cstdint>

namespace tfbus::link
{

// Returns the XOR of the `n` bytes at `data` (0 for n = 0).
uint8_t xor_of(const uint8_t *data, std::size_t n) noexcept;

// Returns true when the last of the `len` bytes at `data` is the XOR of the bytes before it; false for len 0.
bool xor_ok(const uint8_t *data, std::size_t len) noexcept;

}  // namespace tfbus::link

#pragma once

// 1-Wire slot timing as RMT symbols (docs/clu-plugins.md 13.2): what the transmitter sends for a reset,
// a written bit and a read slot, and how the received symbols (the loop-back of the same pin) decode into
// a presence pulse and bits.  Times in microseconds (the driver runs the RMT at 1 MHz); standard speed
// values of Maxim AN126 (A 6, C 60, D 10, E 9, H 480, I 70) with the read sampled at 15 us.
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <cstddef>
#include <cstdint>

namespace onewire_model
{

// One RMT symbol: `level0` for `dur0` us, then `level1` for `dur1` us (the hardware word layout is
// filled by the driver).
struct Symbol
{
  uint16_t dur0 = 0;
  uint8_t level0 = 0;
  uint16_t dur1 = 0;
  uint8_t level1 = 0;
};

constexpr uint16_t kResetLowUs = 480;      // H: reset pulse
constexpr uint16_t kResetReleaseUs = 480;  // after the reset: presence window and recovery
constexpr uint16_t kWrite1LowUs = 6;       // A: a 1 (and a read slot) starts with a short low
constexpr uint16_t kWrite1HighUs = 64;     // B: rest of the slot released
constexpr uint16_t kWrite0LowUs = 60;      // C: a 0 holds the line low for the slot
constexpr uint16_t kWrite0HighUs = 10;     // D: recovery
constexpr uint16_t kReadSampleUs = 15;     // low shorter than this in a read slot = 1
constexpr uint16_t kPresenceMinUs = 60;    // a presence pulse is 60-240 us
constexpr uint16_t kPresenceWaitMinUs = 15; // the device waits 15-60 us before its presence pulse

// Receive idle limits: the reset reception ends after a level longer than the 480 us pulse; a slot
// reception after a level longer than a slot.
constexpr uint32_t kResetIdleUs = 1000;
constexpr uint32_t kSlotIdleUs = 200;

// The reset symbol.
Symbol reset_symbol();

// The symbol of a written bit (a read slot is a written 1).
Symbol bit_symbol(bool one);

// The 8 symbols of a byte, least significant bit first.
void byte_symbols(uint8_t value, Symbol (&out)[8]);

// True when the reception of a reset holds a presence pulse: the reset low, then a high of at least
// kPresenceWaitMinUs, then a low of at least kPresenceMinUs.
bool decode_presence(const Symbol *rx, std::size_t count);

// Decodes `bits` read slots (bits <= 8) into `out` (least significant first).  false = fewer symbols than
// slots (the reception broke off).
bool decode_bits(const Symbol *rx, std::size_t count, uint8_t bits, uint8_t &out);

} // namespace onewire_model

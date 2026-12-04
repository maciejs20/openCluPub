#pragma once

// Host-side decisions of the IO_MODULE_DIN_8 model (src/tfbus/io8/io8_host.cpp): which pin levels are active inputs,
// which port word drives the outputs and when the outputs are written to the board.  Pure functions and a value
// class; the owner (the tfbus task) calls them.

#include <cstdint>

namespace tfbus::io8
{

// Active inputs from the pin levels: bit n of `levels` is the level of DIN n+1, bit n of `active_low` marks a pin
// that is active when low (kCapActiveLow).
uint8_t active_inputs(uint8_t levels, uint8_t active_low) noexcept;

// Port word of an output device for the output mask `outputs` (bit n = channel n+1 on): inverted on an active-low
// device.
uint8_t port_word(uint8_t outputs, bool active_low) noexcept;

// Pin sample grid of the inputs (the cluplug rule of the full image, op. 2026-10-19/20, Z-752, Z-770, without its
// gap counters, which belong to the CLU plugins): the first call samples; then one sample per `period_ms`; a late
// call samples at once and keeps the grid when less than a period late, else restarts it from that call.
class SampleClock
{
public:
  explicit SampleClock(uint32_t period_ms) noexcept : period_ms_(period_ms) {}

  // True when the call at now_ms samples (the grid moves on).
  bool due(uint32_t now_ms) noexcept;

  // Milliseconds from now_ms to the next sample (0 when due or before the first).
  uint32_t ms_to_next(uint32_t now_ms) const noexcept;

private:
  uint32_t period_ms_;
  bool started_ = false;
  uint32_t next_ms_ = 0;
};

// When the outputs go to the board: once at start, at every change of the commanded mask, and after a failed write
// again only `retry_ms` after the last try (bounded retries, the I2C bus is shared).
class OutputDrive
{
public:
  explicit OutputDrive(uint32_t retry_ms) noexcept : retry_ms_(retry_ms) {}

  // True when `wanted` must be written at now_ms.
  bool due(uint8_t wanted, uint32_t now_ms) const noexcept;

  // The result of the write of `wanted` at now_ms.
  void done(uint8_t wanted, bool ok, uint32_t now_ms) noexcept;

  // The last write failed (cleared by the next successful one).
  bool failed() const noexcept { return failed_; }

private:
  uint32_t retry_ms_;
  bool written_ = false;  // a write of `last_` succeeded
  bool failed_ = false;
  uint8_t last_ = 0;      // the last mask tried
  uint32_t try_ms_ = 0;
};

}  // namespace tfbus::io8

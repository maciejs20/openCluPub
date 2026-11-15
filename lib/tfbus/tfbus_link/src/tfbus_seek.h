#pragma once

// SEEK reply slot of the TF-Bus link (docs/tfbus-spec.md §3.2): the delay after which an unaddressed module answers a
// SEEK, per flavor, the serial-byte index i that cycles 1, 2, 3, 0 over successive SEEKs, and the one-shot timer
// with the expiry test of each module's timer.
//
// Delay (module code):
// - IO8 `proto_req_seek` 0x2170: slot = ((tick + SN0) mod 80) + (SN[i] mod 20), slot + 1 when slot mod 10 = 0,
//   delay = slot × 10 ms; timer `tmo_start`/`tmo_expired` (stores delay + 1, due when now - start > delay + 1).
// - SmartPanel `tfb_req08_seek` 0xd6ce: the same with SN1 always; timer `tmr_start` 0xa2e8 / `tmr_expired` 0xa2c8
//   (same expiry rule).
// - DFM `proto_h_seek` 0x37d6: delay = (SN0 mod 80) + (SN[i] mod 20) ms (no tick, no + 1); timer `swtimer_start`
//   0x24c0 / `swtimer_poll` 0x2e6e (due when now - start >= delay).
// The index i is advanced on every SEEK, addressed or not, before the delay is computed; it starts at 0, so the first
// SEEK after reset uses SN1.  A new SEEK restarts a running timer.
//
// Value class: one owner (the link).

#include <cstdint>

#include "tfbus_codes.h"

namespace tfbus::link
{

// ms_until_due() of a stopped timer.
constexpr uint32_t kSeekNever = UINT32_MAX;

// Returns the index after `index` in the cycle 0 -> 1 -> 2 -> 3 -> 0 (IO8 and DFM `g_seek_sn_idx`).
uint8_t next_seek_index(uint8_t index) noexcept;

// Returns the SEEK reply delay in ms of the flavor for the serial number (SN0 = low byte), the tick at the SEEK and
// the serial-byte index (ignored by the SmartPanel, which always uses SN1).
uint32_t seek_delay_ms(Flavor flavor, uint32_t serial, uint32_t tick_ms, uint8_t index) noexcept;

// One-shot SEEK reply timer with the serial-byte index.
class SeekTimer
{
public:
  // Stopped timer, index 0 (state after reset).
  SeekTimer() = default;

  // A SEEK at now_ms: advances the index (IO8, DFM) and, when the module is unaddressed, (re)starts the timer.
  // Returns true when the timer was started.
  bool on_seek(Flavor flavor, uint32_t serial, uint32_t now_ms, bool unaddressed) noexcept;

  // The same with the module's tick (ms since its start) apart from the time of the timer.
  bool on_seek(Flavor flavor, uint32_t serial, uint32_t now_ms, uint32_t tick_ms, bool unaddressed) noexcept;

  // Returns true once when the running timer expires at now_ms and stops it.
  bool expired(uint32_t now_ms) noexcept;

  // Milliseconds from now_ms until expired() first returns true (0: already due), kSeekNever while stopped.
  uint32_t ms_until_due(uint32_t now_ms) const noexcept;

  // Whether the timer runs.
  bool running() const noexcept { return running_; }

  // Delay of the last start in ms.
  uint32_t delay_ms() const noexcept { return delay_ms_; }

  // State after reset: stopped, index 0.
  void reset() noexcept;

private:
  Flavor flavor_ = Flavor::Io8;
  bool running_ = false;
  uint8_t index_ = 0;
  uint32_t start_ms_ = 0;
  uint32_t delay_ms_ = 0;
};

}  // namespace tfbus::link

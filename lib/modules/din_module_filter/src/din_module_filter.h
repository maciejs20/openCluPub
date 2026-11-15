#pragma once

// Inertion input filter of the TF-Bus modules, pure logic.  The CLU does not filter a DIN itself:
// _lDinClass_SetInertion stores the feature and sends the byte (uint8)((uint32)Inertion / 10) to the module,
// which filters its own input (docs/module-firmware/reference/io-module-din-8.md, digital-in-fm.md).  The panel
// has no module, so the ESP32 plugin runs this filter on its pins, sampled on the module's grid
// (docs/module-firmware/conclusions.md):
//   - IO_MODULE_DIN_8 2.0.2 (din.c `din_set_inertion` 0x2D5C, `din_sample_all` 0x2C64, `din_filter_eval` 0x2CA6):
//     a sample every 5 ms; window N = byte / 5 samples (byte 0 → 10 → N 2, also the power-up value); the output
//     is 1 only when all N samples are active, so a rise needs N active samples and a fall comes with the first
//     inactive one.  A new Inertion refills the window with the current output (no false edge).
//     Not reproduced: N 0 (Inertion 10-49 ms; the module output sticks at 1) works as N 1 (A-42, operator
//     2026-10-14); N >= 22 (Inertion 1100-2559 ms) reads the module's own RAM as samples and works as N 21 (I-12).
//   - DIGITAL_IN_FM 1.1.4 (din.c `proto_o_set_inertia` 0x330c, `din_window_grow` 0x32b0, `din_sample_isr` 0x3138),
//     the stand-in for DIGITAL_INPUT_MINI_FM (Z-505): a sample every 2 ms; t = (uint8)(byte * 10) ms, above 100
//     → 100, 0 → 50; window N = t / 2 samples; output 1 when all N samples are active.  A growing window repeats
//     the old samples.  Not reproduced: a window that is a multiple of 8 never switches on in the module (it skips
//     the last window byte); here it counts all N samples (A-42).
//
// Pin sample grid (operator 2026-10-19, Z-752; 10 ms operator 2026-10-20, Z-770): the panel samples every input pin
// every `sample_ms` (board limit pin_sample_ms, 10 ms), not on the module grid.  The filter keeps each window's time:
// a module window of N samples of P ms becomes ceil(N * P / sample_ms) samples of the grid (at least 1), so an edge
// comes within one grid period of the module's (A-108).  With sample_ms equal to the module period every step is the
// module's own.  The filter counts samples, not time: a sample the cluplug pass takes late (up to 3 periods within
// the tolerance, Z-770) moves an edge it decides by that much more.
//
// No hardware, no logging, no allocation, no shared state.  A ModuleFilter belongs to one caller (the cluplug
// task); it is not thread-safe.

#include <cstdint>

namespace din_module_filter
{

// Which module filter a DIN input follows (from the module type of the DIN).
enum class FilterKind : std::uint8_t
{
  Io8,         // IO_MODULE_DIN_8 2.0.2
  DigitalInFm, // DIGITAL_IN_FM 1.1.4, stand-in for DIGITAL_INPUT_MINI_FM
};

// Sample period of the module input (IO8 `din_poll` 0x2DE0: a sample when more than 4 ms passed; DFM CT16B1 2 ms).
inline constexpr std::uint8_t kIo8SampleMs = 5;
inline constexpr std::uint8_t kDfmSampleMs = 2;
// Largest window on a pin sample grid (the window bits are one 64-bit word).
inline constexpr std::uint8_t kMaxGridWindow = 63;

// IO8 window that stands in for the module's N 0 (A-42) and the largest window it keeps (I-12).
inline constexpr std::uint8_t kIo8SmallestWindow = 1;
inline constexpr std::uint8_t kIo8LargestWindow = 21;

// Sample period in ms of the module of `kind` (module fact, the grid of window_samples()).
std::uint8_t module_period_ms(FilterKind kind);

// Samples of a `sample_ms` grid that span the module window of `module_samples` samples of `kind`:
// ceil(module_samples * module_period_ms(kind) / sample_ms), at least 1, at most kMaxGridWindow; `sample_ms` 0 keeps
// the module window.
std::uint8_t grid_window(FilterKind kind, std::uint8_t module_samples, std::uint8_t sample_ms);

// Byte the CLU sends for the Inertion feature `inertion` (_lDinClass_SetInertion): the value as the CLU stores it
// (`(uint32)luaL_checknumber`, __aeabi_d2uiz = grenton::runtime::clu_d2uiz: negative and NaN → 0, too large →
// UINT32_MAX, otherwise truncated) divided by 10 and cut to one byte.
std::uint8_t inertia_byte(double inertion);

// Window length in module samples for the byte `byte` of `kind` (rules in the file comment).
std::uint8_t window_samples(FilterKind kind, std::uint8_t byte);

// Filter of one module input.
class ModuleFilter
{
public:
  // State of the module after power-up (module reset = CLU restart, A-1): IO8 output 1 with a cleared window and
  // N 2 (`din_init` 0x2E34, so the first sample reports 0); DFM output 0, N 25 and no change reported until the
  // first full window (`din_new` 0x4a08, change counter 0xFF).  The filter is sampled every `sample_ms` from now
  // on (each window converted by grid_window()).
  void reset_power_up(FilterKind kind, std::uint8_t sample_ms);
  // The CLU sent Inertion byte `byte` (also an equal one): IO8 refills the window with the output and restarts at
  // position 0; DFM grows the window with the old samples and restarts at position 0.
  void set_inertia(std::uint8_t byte);
  // One sample of the input (`active` = input on).  Returns true when the output changed (the module reports it).
  bool sample(bool active);
  // Current filtered level.
  bool output() const { return output_; }
  // Window length in samples of the grid.
  std::uint8_t window() const { return n_; }
  // Filter kind given to reset_power_up().
  FilterKind kind() const { return kind_; }
  // Sample period given to reset_power_up().
  std::uint8_t sample_ms() const { return sample_ms_; }

private:
  // IO8 sample step: position wraps before the write, output = all N samples active.
  bool sample_io8(bool active);
  // DFM sample step: write, position after the write, output = all N samples active; the first full window
  // after power-up sets the level without a change.
  bool sample_dfm(bool active);
  // True when the N samples from position 0 are all active.
  bool all_active() const;

  // Window samples, bit i = sample at position i (on the module grid IO8 21 positions, DFM up to 50).
  std::uint64_t bits_ = 0;
  FilterKind kind_ = FilterKind::Io8;
  std::uint8_t sample_ms_ = kIo8SampleMs;
  std::uint8_t n_ = 2;
  std::uint8_t pos_ = 0;
  bool output_ = false;
  // DFM after power-up: no change is reported until the first full window.
  bool settling_ = false;
};

} // namespace din_module_filter

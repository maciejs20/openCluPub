// Inertion input filter of IO_MODULE_DIN_8 2.0.2 and DIGITAL_IN_FM 1.1.4 (see din_module_filter.h for the module
// functions each step follows, the two windows that are not reproduced, A-42 and I-12, and the pin sample grid,
// A-108).

#include "din_module_filter.h"

#include "clu_number.h"

#include <cstdint>

namespace din_module_filter
{
namespace
{

// Number of window positions an IO8 Inertion change refills (+0x15..+0x28 of the channel, 20 bytes); position 20
// is the padding byte +0x29 that only a 21-sample window uses (din_set_inertion 0x2D5C).
constexpr std::uint8_t kIo8RefillCount = 20;
// IO8: byte 0 means 10 (din_set_inertion `v == 0 → 10`); the window is byte / 5 samples.
constexpr std::uint8_t kIo8ZeroByte = 10;
constexpr std::uint8_t kIo8SamplesPerByte = 5;
// DFM: t = byte * 10 ms cut to a byte, limited to 100, 0 means 50; the window is t / 2 samples.
constexpr std::uint8_t kDfmMsPerByte = 10;
constexpr std::uint8_t kDfmMaxMs = 100;
constexpr std::uint8_t kDfmZeroMs = 50;
// DFM power-up window (din_new 0x4a08: N = 25).
constexpr std::uint8_t kDfmPowerUpWindow = 25;
// IO8 power-up window (din_init 0x2E34: the byte-0 window, N = 2).
constexpr std::uint8_t kIo8PowerUpWindow = 2;

// Mask of the `n` lowest bits (n <= 63).
std::uint64_t low_bits(std::uint8_t n)
{
  return (std::uint64_t{1} << n) - 1u;
}

} // namespace

// IO8 5 ms, DFM 2 ms.
std::uint8_t module_period_ms(FilterKind kind)
{
  return kind == FilterKind::Io8 ? kIo8SampleMs : kDfmSampleMs;
}

// The window time divided by the grid period, rounded up, so the grid window is never shorter than the module's.
std::uint8_t grid_window(FilterKind kind, std::uint8_t module_samples, std::uint8_t sample_ms)
{
  if (sample_ms == 0)
  {
    return module_samples;
  }
  const std::uint32_t window_ms = static_cast<std::uint32_t>(module_samples) * module_period_ms(kind);
  const std::uint32_t n = (window_ms + sample_ms - 1u) / sample_ms;
  if (n < 1u)
  {
    return 1;
  }
  return n > kMaxGridWindow ? kMaxGridWindow : static_cast<std::uint8_t>(n);
}

// clu_d2uiz (__aeabi_d2uiz semantics; the one copy in lib/clu/clu_number since 0.5.43, Z-874 A5-04), then / 10
// and the byte cut of the frame field.
std::uint8_t inertia_byte(double inertion)
{
  return static_cast<std::uint8_t>(grenton::runtime::clu_d2uiz(inertion) / 10u);
}

// Window rules of both modules; IO8 N 0 → 1 (A-42) and N > 21 → 21 (I-12).
std::uint8_t window_samples(FilterKind kind, std::uint8_t byte)
{
  if (kind == FilterKind::Io8)
  {
    const std::uint8_t v = byte == 0 ? kIo8ZeroByte : byte;
    const std::uint8_t n = static_cast<std::uint8_t>(v / kIo8SamplesPerByte);
    if (n < kIo8SmallestWindow)
    {
      return kIo8SmallestWindow;
    }
    return n > kIo8LargestWindow ? kIo8LargestWindow : n;
  }
  // The module multiplies in 8 bits: 26 * 10 = 260 becomes 4 (reproduced, inside the module's own state).
  std::uint8_t t = static_cast<std::uint8_t>(byte * kDfmMsPerByte);
  if (t > kDfmMaxMs)
  {
    t = kDfmMaxMs;
  }
  if (t == 0)
  {
    t = kDfmZeroMs;
  }
  return static_cast<std::uint8_t>(t / 2u);
}

// Power-up state of the module input (see the header), its windows on the `sample_ms` grid.
void ModuleFilter::reset_power_up(FilterKind kind, std::uint8_t sample_ms)
{
  kind_ = kind;
  sample_ms_ = sample_ms;
  bits_ = 0;
  pos_ = 0;
  if (kind == FilterKind::Io8)
  {
    n_ = grid_window(kind, kIo8PowerUpWindow, sample_ms);
    output_ = true;
    settling_ = false;
    return;
  }
  n_ = grid_window(kind, kDfmPowerUpWindow, sample_ms);
  output_ = false;
  settling_ = true;
}

// New Inertion byte: IO8 refill with the output, DFM window grow with the old samples; position 0 in both.  The
// window and the refilled positions are the module's converted to the grid (on the module grid: 20 positions).
void ModuleFilter::set_inertia(std::uint8_t byte)
{
  const std::uint8_t old_n = n_;
  n_ = grid_window(kind_, window_samples(kind_, byte), sample_ms_);
  if (kind_ == FilterKind::Io8)
  {
    const std::uint64_t refill = low_bits(grid_window(kind_, kIo8RefillCount, sample_ms_));
    bits_ = output_ ? (bits_ | refill) : (bits_ & ~refill);
  }
  else if (n_ > old_n)
  {
    // din_window_grow: new position k takes the sample at position (k - old_n) % old_n of the old ring.
    for (std::uint8_t k = old_n; k < n_; ++k)
    {
      const std::uint8_t from = static_cast<std::uint8_t>((k - old_n) % old_n);
      const std::uint64_t bit = (bits_ >> from) & 1u;
      bits_ = (bits_ & ~(std::uint64_t{1} << k)) | (bit << k);
    }
  }
  pos_ = 0;
}

// Dispatches to the module rule.
bool ModuleFilter::sample(bool active)
{
  return kind_ == FilterKind::Io8 ? sample_io8(active) : sample_dfm(active);
}

// din_sample_all: `if (pos >= N) pos = 0; win[pos++] = sample`, then din_filter_eval mode 0.
bool ModuleFilter::sample_io8(bool active)
{
  if (pos_ >= n_)
  {
    pos_ = 0;
  }
  const std::uint64_t bit = std::uint64_t{1} << pos_;
  bits_ = active ? (bits_ | bit) : (bits_ & ~bit);
  ++pos_;
  const bool next = all_active();
  const bool changed = next != output_;
  output_ = next;
  return changed;
}

// din_sample_isr: `win[pos] = sample; pos++`, count, output; `if (pos >= N) pos = 0`.
bool ModuleFilter::sample_dfm(bool active)
{
  const std::uint64_t bit = std::uint64_t{1} << pos_;
  bits_ = active ? (bits_ | bit) : (bits_ & ~bit);
  ++pos_;
  const bool next = all_active();
  bool wrapped = false;
  if (pos_ >= n_)
  {
    pos_ = 0;
    wrapped = true;
  }
  if (settling_)
  {
    // Change counter 0xFF after power-up: the first full window sets the level without a reported change.
    if (wrapped)
    {
      settling_ = false;
      output_ = next;
    }
    return false;
  }
  const bool changed = next != output_;
  output_ = next;
  return changed;
}

// Sum of the N window samples >= N.
bool ModuleFilter::all_active() const
{
  const std::uint64_t mask = low_bits(n_);
  return (bits_ & mask) == mask;
}

} // namespace din_module_filter

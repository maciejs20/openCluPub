// SEEK reply slot of the TF-Bus link (tfbus_seek.h): delay per flavor, index cycle and timer expiry.
#include "tfbus_seek.h"

namespace tfbus::link
{

namespace
{

// Divisors and slot unit of the module code (IO8 0x2170, DFM 0x37d6, SP 0xd6ce).
constexpr uint32_t kSlotSpread = 80;
constexpr uint32_t kSerialSpread = 20;
constexpr uint32_t kSlotStep = 10;
// Number of serial bytes the index cycles over.
constexpr uint8_t kSerialBytes = 4;
// The SmartPanel always takes serial byte 1.
constexpr uint8_t kSmartPanelIndex = 1;

// Serial byte i (0 = low byte).
uint32_t serial_byte(uint32_t serial, uint8_t i) noexcept
{
  return (serial >> (8U * i)) & 0xFFU;
}

}  // namespace

// 0 -> 1 -> 2 -> 3 -> 0.
uint8_t next_seek_index(uint8_t index) noexcept
{
  const uint8_t next = static_cast<uint8_t>(index + 1);
  return next >= kSerialBytes ? 0 : next;
}

// Delay formula of each flavor.
uint32_t seek_delay_ms(Flavor flavor, uint32_t serial, uint32_t tick_ms, uint8_t index) noexcept
{
  const uint32_t sn0 = serial_byte(serial, 0);
  if (flavor == Flavor::Dfm)
  {
    return (sn0 % kSlotSpread) + (serial_byte(serial, index) % kSerialSpread);
  }
  const uint8_t i = flavor == Flavor::SmartPanel ? kSmartPanelIndex : index;
  uint32_t slot = ((tick_ms + sn0) % kSlotSpread) + (serial_byte(serial, i) % kSerialSpread);
  if (slot % kSlotStep == 0)
  {
    ++slot;
  }
  return slot * kSlotStep;
}

// Advance the index (not on the SmartPanel), then start when unaddressed.
bool SeekTimer::on_seek(Flavor flavor, uint32_t serial, uint32_t now_ms, bool unaddressed) noexcept
{
  return on_seek(flavor, serial, now_ms, now_ms, unaddressed);
}

// A SEEK at now_ms with the module tick `tick_ms`: the index advances, the delay uses the tick.
bool SeekTimer::on_seek(Flavor flavor, uint32_t serial, uint32_t now_ms, uint32_t tick_ms, bool unaddressed) noexcept
{
  if (flavor != Flavor::SmartPanel)
  {
    index_ = next_seek_index(index_);
  }
  if (!unaddressed)
  {
    return false;
  }
  flavor_ = flavor;
  delay_ms_ = seek_delay_ms(flavor, serial, tick_ms, index_);
  start_ms_ = now_ms;
  running_ = true;
  return true;
}

// DFM: due at >= delay; IO8 and SmartPanel: due at > delay + 1.
bool SeekTimer::expired(uint32_t now_ms) noexcept
{
  if (!running_)
  {
    return false;
  }
  const uint32_t elapsed = now_ms - start_ms_;
  const bool due = flavor_ == Flavor::Dfm ? elapsed >= delay_ms_ : elapsed > delay_ms_ + 1;
  if (due)
  {
    running_ = false;
  }
  return due;
}

// The first elapsed time expired() accepts: DFM delay, IO8 and SmartPanel delay + 2.
uint32_t SeekTimer::ms_until_due(uint32_t now_ms) const noexcept
{
  if (!running_)
  {
    return kSeekNever;
  }
  const uint32_t due_at = flavor_ == Flavor::Dfm ? delay_ms_ : delay_ms_ + 2;
  const uint32_t elapsed = now_ms - start_ms_;
  return elapsed >= due_at ? 0 : due_at - elapsed;
}

// Stopped, index 0.
void SeekTimer::reset() noexcept
{
  running_ = false;
  index_ = 0;
}

}  // namespace tfbus::link

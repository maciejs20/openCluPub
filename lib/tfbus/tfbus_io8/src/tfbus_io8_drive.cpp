// Host-side decisions of the IO_MODULE_DIN_8 model (tfbus_io8_drive.h).
#include "tfbus_io8_drive.h"

namespace tfbus::io8
{

// A low level on an active-low pin and a high level on another pin are active.
uint8_t active_inputs(uint8_t levels, uint8_t active_low) noexcept
{
  return static_cast<uint8_t>(levels ^ active_low);
}

// An active-low device takes the inverted mask.
uint8_t port_word(uint8_t outputs, bool active_low) noexcept
{
  return active_low ? static_cast<uint8_t>(~outputs) : outputs;
}

// First call, or the next time reached; a call a period or more late restarts the grid.
bool SampleClock::due(uint32_t now_ms) noexcept
{
  if (started_ && static_cast<int32_t>(now_ms - next_ms_) < 0)
  {
    return false;
  }
  const bool behind = started_ && now_ms - next_ms_ >= period_ms_;
  next_ms_ = (!started_ || behind ? now_ms : next_ms_) + period_ms_;
  started_ = true;
  return true;
}

// The wait to the next grid time.
uint32_t SampleClock::ms_to_next(uint32_t now_ms) const noexcept
{
  if (!started_)
  {
    return 0;
  }
  const auto left = static_cast<int32_t>(next_ms_ - now_ms);
  return left > 0 ? static_cast<uint32_t>(left) : 0;
}

// First write, a changed mask, or a retry of a failed write after the retry time.
bool OutputDrive::due(uint8_t wanted, uint32_t now_ms) const noexcept
{
  if (!written_ && !failed_)
  {
    return true;
  }
  if (failed_)
  {
    return wanted != last_ || now_ms - try_ms_ >= retry_ms_;
  }
  return wanted != last_;
}

// Keeps the mask and the time of this try.
void OutputDrive::done(uint8_t wanted, bool ok, uint32_t now_ms) noexcept
{
  last_ = wanted;
  try_ms_ = now_ms;
  failed_ = !ok;
  written_ = written_ || ok;
}

}  // namespace tfbus::io8

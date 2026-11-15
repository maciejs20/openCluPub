// Byte-at-a-time TF-Bus framer (tfbus_framer.h): appends a byte and runs the parser step of the flavor.
#include "tfbus_framer.h"

#include "tfbus_framer_steps.h"

namespace tfbus::link
{

// Empty framer of one flavor.
Framer::Framer(Flavor flavor) noexcept : flavor_(flavor) {}

// Appends the byte and runs the flavor's step; the SmartPanel takes the time of every valid frame and notes the
// receive activity of the byte.
bool Framer::push(uint8_t byte, uint32_t now_ms, Frame &out) noexcept
{
  rx_activity_ = false;
  rx_.append(byte);
  switch (flavor_)
  {
  case Flavor::Io8:
    return detail::io8_step(rx_, out);
  case Flavor::Dfm:
    return detail::dfm_step(rx_, out);
  case Flavor::SmartPanel:
    break;
  }
  if (!detail::sp_step(rx_, own_address_, out, rx_activity_))
  {
    return false;
  }
  last_valid_ms_ = now_ms;
  return true;
}

// SmartPanel `tfb_poll` 0x6622: more than 1000 ms since the last valid frame resets the buffer and restarts the time.
void Framer::poll(uint32_t now_ms) noexcept
{
  if (flavor_ != Flavor::SmartPanel)
  {
    return;
  }
  if (now_ms - last_valid_ms_ > kSmartPanelRxResetMs)
  {
    last_valid_ms_ = now_ms;
    rx_.count = 0;
  }
}

// SmartPanel: poll() resets once now - last > 1000, i.e. at an elapsed time of 1001 ms.
uint32_t Framer::ms_until_reset(uint32_t now_ms) const noexcept
{
  if (flavor_ != Flavor::SmartPanel)
  {
    return UINT32_MAX;
  }
  const uint32_t elapsed = now_ms - last_valid_ms_;
  return elapsed > kSmartPanelRxResetMs ? 0 : kSmartPanelRxResetMs + 1 - elapsed;
}

}  // namespace tfbus::link

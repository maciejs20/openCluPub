// Snapshot pacing and the screen fallback decision of the SmartPanel tfbus image (tfbus_sp_screen.h).
#include "tfbus_sp_screen.h"

namespace tfbus::handoff
{

// The first wake fills at once; later ones when min_ms passed since the last fill, else one fill waits.
bool SnapPacer::on_wake(uint32_t now_ms) noexcept
{
  if (!filled_ || now_ms - last_ms_ >= min_ms_)
  {
    filled_ = true;
    pending_ = false;
    last_ms_ = now_ms;
    return true;
  }
  pending_ = true;
  return false;
}

// The rest of the interval while a fill waits.
uint32_t SnapPacer::ms_to_fill(uint32_t now_ms) const noexcept
{
  if (!pending_)
  {
    return kNone;
  }
  const uint32_t passed = now_ms - last_ms_;
  return passed >= min_ms_ ? 0 : min_ms_ - passed;
}

// In the order of the header.
ScreenFault screen_fault(const ScreenState &s, uint32_t timeout_ms) noexcept
{
  if (!s.smartpanel_type)
  {
    return ScreenFault::OtherType;
  }
  if (!s.model)
  {
    return ScreenFault::NoModel;
  }
  if (s.uart_failed)
  {
    return ScreenFault::UartFailed;
  }
  if (!s.published && s.since_start_ms >= timeout_ms)
  {
    return ScreenFault::NoSnapshot;
  }
  return ScreenFault::None;
}

// One text per fault.
const char *screen_fault_text(ScreenFault f) noexcept
{
  switch (f)
  {
  case ScreenFault::None:
    return nullptr;
  case ScreenFault::OtherType:
    return "typ modułu TF-Bus inny niż SmartPanel";
  case ScreenFault::NoModel:
    return "model modułu nie wystartował";
  case ScreenFault::UartFailed:
    return "UART TF-Bus nie wystartował";
  case ScreenFault::NoSnapshot:
    return "model nie podał obrazu ekranu";
  }
  return nullptr;
}

} // namespace tfbus::handoff

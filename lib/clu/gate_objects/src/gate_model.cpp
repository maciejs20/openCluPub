// Purpose: pure decisions of the GATE CLU object (gate_model.h): accepted setter values and the ResetReason number.

#include "gate_model.h"

namespace gate_objects
{

// 1000-10000 ms; NaN is refused by the comparisons.
bool report_interval_accepts(double ms)
{
  return ms >= static_cast<double>(kReportIntervalMinMs) && ms <= static_cast<double>(kReportIntervalMaxMs);
}

// 0-22.
bool time_zone_accepts(std::int64_t zone)
{
  return zone >= 0 && zone <= kTimeZoneMax;
}

// 0-4.
bool log_level_accepts(std::int64_t level)
{
  return level >= 0 && level <= kLogLevelMax;
}

// 0-50.
bool frame_space_accepts(std::int64_t chars)
{
  return chars >= 0 && chars <= kFrameSpaceMax;
}

// 0 / 2 / 3 as listed by the XML (there is no 1).
std::uint8_t reset_reason_value(StartCause cause)
{
  switch (cause)
  {
  case StartCause::ConfigReload:
    return 2;
  case StartCause::Exception:
    return 3;
  case StartCause::PowerOn:
  default:
    return 0;
  }
}

} // namespace gate_objects

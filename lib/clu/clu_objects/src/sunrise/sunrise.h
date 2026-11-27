#pragma once

// Purpose: SunriseSunsetCalendar (class 39) plugin of CLU 5.15.24 (wrappers N:124178-124700 + img 0xa8f46-0xa9548,
// Lua tables img 0x226a4 / 0x226b0): methods Start / Stop, the 16 features of the XML (times as text in UTC and
// local time, timestamps, IsDayNow, offsets, minutes to the next event), events OnStart, OnStop, OnSunrise, OnSunset,
// OnSunriseSunsetChange, OnDay, OnNight from the 1000 ms object timer; the pool of 64 (the 65th OBJECT:new(39) is
// nil, A-entry of 2026-10-14, H-1).  Time is the CLU RTC: UTC hours and minutes with the local date (H-4); local
// conversions use openClu's time zone like the CLU tz_time.  No persistence.
// Grenton task only.  Invariants: memory per calendar taken at OBJECT:new and freed at the next script load.

#include <cstddef>
#include <cstdint>
#include <ctime>

namespace clu_objects::sunrise
{

// SunriseSunsetCalandarFactory pool of the CLU (N:124155).
inline constexpr std::size_t kPoolSize = 64;

// Registers class 39 with its tick and reset.
bool register_plugin();

// The CLU mktime (__mktime32 without a zone): seconds of the broken-down UTC time `tm` (days past the month end
// carry into the next month).
std::int64_t clu_mktime(const std::tm &tm);

// tz_time of the CLU: the fields of `tm`, read as UTC, converted to the local time of openClu's zone.  false when
// the conversion fails (then `tm` is unchanged).
bool clu_tz_time(std::tm &tm);

} // namespace clu_objects::sunrise

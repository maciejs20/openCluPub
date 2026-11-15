#pragma once

// Purpose: the solar calendar of the SunriseSunsetCalendar (class 39) of CLU 5.15.24 without Lua (SolarCalendar_*
// N:149520-150402, unchanged since 5.12.01; 5.13.02 source dump:370161-372053): the sunrise / sunset calculation of
// calculateSolarTime with its float / double mix, the hour:minute conversion, the offsets, the 1 s event check, the
// next-event minutes and the validity rule.  The caller gives the time of the CLU time provider: the UTC hours and
// minutes with the local date (H-4).
// Pure functions; the plugin (sunrise.cpp) calls them from the grenton task.

#include <cstdint>

namespace clu_objects::sunrise
{

// Hour and minute (SolarTimeAsHourMinute).
struct HourMinute
{
  std::uint8_t hour = 0;
  std::uint8_t minute = 0;
};

// Raw sunrise and sunset of a day.
struct SolarDay
{
  HourMinute sunrise;
  HourMinute sunset;
};

// Event of the 1 s check (SunriseSunsetCalandarEvent): none, sunrise (events 2, 4, 5), sunset (3, 4, 6), day (5),
// night (6).
enum class Event : std::uint8_t
{
  None,
  Sunrise,
  Sunset,
  Day,
  Night,
};

// Time of the provider: day of the year (tm_yday, local) and the UTC hour and minute.
struct ProviderTime
{
  int yday = 0;
  int hour = 0;
  int minute = 0;
};

// The state of one calendar with the SolarCalendar_Construct defaults (daytime -1 = unknown).
struct Solar
{
  float longitude = 0.0f;
  float latitude = 0.0f;
  std::int32_t current_minute_of_year = 0;
  std::int32_t current_day = 0;
  SolarDay raw;
  bool started = false;
  bool was_sunrise = false;
  bool was_sunset = false;
  std::int8_t daytime = -1;
  std::int16_t sunrise_offset = 0;
  std::int16_t sunset_offset = 0;
  std::int16_t on_sunrise_minute = 0;
  std::int16_t on_sunset_minute = 0;
  SolarDay offset_hm;
};

// calculateSolarTime + convertToHourMinuteFormat for day `n` (1..366) at `lat`, `lng` (offset 0, no DST); a day
// without sunrise or sunset (NaN of the polar night or day) gives 00:00 for both, so the result is not valid.
SolarDay solar_day(int n, float lat, float lng);

// SolarCalendar_CalculateOffsettedSunriseSunset: the event minutes and their hour:minute from the raw times.
void apply_offsets(Solar &s);

// __SolarCalendar_Update at provider time `t`: a new day or a time jump (back, or more than 3 minutes) clears
// was_sunrise / was_sunset; the raw times and the offsets are recalculated.
void update(Solar &s, const ProviderTime &t);

// SolarCalendar_CheckIfCalculationAreValid: raw sunrise differs from raw sunset.
bool valid(const Solar &s);

// SolarCalendar_CheckForEvent at `t` (only started; recalculates first).
Event check_event(Solar &s, const ProviderTime &t);

// SolarCalendar_SetSunriseOffset / SetSunsetOffset: stored only for -1439..1439; a changed value clears was_sunrise
// (was_sunset); no recalculation.
void set_offset(Solar &s, bool sunrise, int value);

// GetNextSunrise / GetNextSunset at `t`: minutes to the event minute, +1440 when it passed today.
int next_minutes(const Solar &s, bool sunrise, const ProviderTime &t);

} // namespace clu_objects::sunrise

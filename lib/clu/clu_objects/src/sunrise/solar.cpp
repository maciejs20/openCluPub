// Purpose: the solar calendar of CLU 5.15.24 (see solar.h), written from the behaviour of SolarCalendar_* and
// calculateSolarTime (dump:370161-372053).  The variables of the CLU maths are float and the expressions double, so
// every assignment below goes through float and the constants stay double.

#include "sunrise/solar.h"

#include <cmath>

namespace clu_objects::sunrise
{
namespace
{

constexpr double kPi = 3.14159265358979323846;
constexpr int kMinutesInDay = 1440;
// Zenith of calculateSolarTime (-.96 in a float variable).
constexpr float kZenith = -0.96f;
// Event window and jump limit of the CLU (max_minutes_error).
constexpr int kMaxMinutesError = 3;
constexpr std::int8_t kDay = 1;
constexpr std::int8_t kNight = 0;

// Sunrise and sunset in hours of the day (SolarTimeInformation, floats).
struct SolarHours
{
  float sunrise = 0.0f;
  float sunset = 0.0f;
};

// calculateSolarTime(dayOfYear, lat, lng, 0, 0).
SolarHours solar_hours(int day, float lat, float lng)
{
  const float n = static_cast<float>(day);
  const float lng_hour = static_cast<float>(lng / 15.0);
  const float t = n + ((6 - lng_hour) / 24);
  const float m = static_cast<float>((0.9856 * t) - 3.289);
  const float l = static_cast<float>(std::fmod(m + (1.916 * std::sin((kPi / 180) * m)) +
                                                   (0.020 * std::sin(2 * (kPi / 180) * m)) + 282.634,
                                               360.0));
  float ra = static_cast<float>(std::fmod(180 / kPi * std::atan(0.91764 * std::tan((kPi / 180) * l)), 360.0));
  const float l_quadrant = std::floor(l / 90) * 90;
  const float ra_quadrant = std::floor(ra / 90) * 90;
  ra = ra + (l_quadrant - ra_quadrant);
  ra = ra / 15;
  const float sin_dec = static_cast<float>(0.39782 * std::sin((kPi / 180) * l));
  const float cos_dec = static_cast<float>(std::cos(std::asin(static_cast<double>(sin_dec))));
  const float cos_h = static_cast<float>((std::sin((kPi / 180) * kZenith) - (sin_dec * std::sin((kPi / 180) * lat))) /
                                         (cos_dec * std::cos((kPi / 180) * lat)));
  const float h_sunrise = static_cast<float>((360 - (180 / kPi) * std::acos(static_cast<double>(cos_h))) / 15);
  const float h_sunset = static_cast<float>(((180 / kPi) * std::acos(static_cast<double>(cos_h))) / 15);
  const float t_sunrise = static_cast<float>(h_sunrise + ra - (0.06571 * t) - 6.622);
  const float t_sunset = static_cast<float>(h_sunset + ra - (0.06571 * t) - 6.622);
  const float ut_sunrise = t_sunrise - lng_hour;
  const float ut_sunset = t_sunset - lng_hour;
  SolarHours out;
  out.sunrise = static_cast<float>(std::fmod(static_cast<double>(ut_sunrise), 24.0));
  out.sunset = static_cast<float>(std::fmod(static_cast<double>(ut_sunset), 24.0));
  if (out.sunrise < 0)
  {
    out.sunrise += 24;
  }
  if (out.sunset < 0)
  {
    out.sunset += 24;
  }
  return out;
}

// convertToHourMinuteFormat of one time: hour = integer part, minute = lround(fraction * 60), 60 -> 0 and hour + 1
// (the hour may become 24 like the CLU).  NaN gives 00:00 (the CLU conversion of NaN gives equal values for sunrise
// and sunset, so the day is invalid either way).
HourMinute to_hour_minute(float hours)
{
  HourMinute hm;
  if (std::isnan(hours))
  {
    return hm;
  }
  double ip = 0.0;
  const float fp = static_cast<float>(std::modf(static_cast<double>(hours), &ip));
  hm.hour = static_cast<std::uint8_t>(ip);
  const long minute = std::lround(fp * 60.0);
  hm.minute = static_cast<std::uint8_t>(minute);
  if (hm.minute == 60)
  {
    hm.minute = 0;
    hm.hour = static_cast<std::uint8_t>(hm.hour + 1);
  }
  return hm;
}

// Minute of the day of `hm`.
std::int16_t minute_of(const HourMinute &hm)
{
  return static_cast<std::int16_t>(hm.hour * 60 + hm.minute);
}

// The sunrise event minute when sunrise comes before sunset: wrapped and kept between the raw times.
std::int16_t clamp_first(std::int16_t value, std::int16_t limit)
{
  if (value < 0)
  {
    value = static_cast<std::int16_t>(value + kMinutesInDay);
    return value < limit ? limit : value;
  }
  return value > limit ? limit : value;
}

// The event minute that may pass midnight forward: wrapped and kept on the far side of the other raw time.
std::int16_t clamp_after(std::int16_t value, std::int16_t limit)
{
  if (value >= kMinutesInDay)
  {
    value = static_cast<std::int16_t>(value - kMinutesInDay);
    return value > limit ? limit : value;
  }
  return value < limit ? limit : value;
}

// Hour:minute of an event minute.
HourMinute hm_of(std::int16_t minute)
{
  HourMinute hm;
  hm.hour = static_cast<std::uint8_t>(minute / 60);
  hm.minute = static_cast<std::uint8_t>(minute % 60);
  return hm;
}

// True when `t` is in the day interval of the event minutes.
bool in_day(int t, int sr, int ss)
{
  return sr < ss ? (t >= sr && t < ss) : (t >= sr || t < ss);
}

// True when `t` is in the night interval of the event minutes.
bool in_night(int t, int sr, int ss)
{
  return sr < ss ? (t >= ss || t < sr) : (t >= ss && t < sr);
}

} // namespace

// The raw times of day `n`.
SolarDay solar_day(int n, float lat, float lng)
{
  const SolarHours h = solar_hours(n, lat, lng);
  SolarDay day;
  day.sunrise = to_hour_minute(h.sunrise);
  day.sunset = to_hour_minute(h.sunset);
  return day;
}

// Offsets of the event minutes: both 0 keep the raw minutes; otherwise each offset minute is wrapped over midnight
// and limited by the other raw time (the eight branches of the CLU).
void apply_offsets(Solar &s)
{
  const std::int16_t sr = minute_of(s.raw.sunrise);
  const std::int16_t ss = minute_of(s.raw.sunset);
  std::int16_t on_sr = sr;
  std::int16_t on_ss = ss;
  if (s.sunrise_offset != 0 || s.sunset_offset != 0)
  {
    on_sr = static_cast<std::int16_t>(sr + s.sunrise_offset);
    on_ss = static_cast<std::int16_t>(ss + s.sunset_offset);
    if (sr < ss)
    {
      on_sr = clamp_first(on_sr, ss);
      on_ss = clamp_after(on_ss, sr);
    }
    else
    {
      on_sr = clamp_after(on_sr, ss);
      on_ss = clamp_first(on_ss, sr);
    }
  }
  s.on_sunrise_minute = on_sr;
  s.on_sunset_minute = on_ss;
  s.offset_hm.sunrise = hm_of(on_sr);
  s.offset_hm.sunset = hm_of(on_ss);
}

// __SolarCalendar_Update.
void update(Solar &s, const ProviderTime &t)
{
  const int minute_of_year = t.yday * 24 * 60 + t.hour * 60 + t.minute;
  const int day = t.yday + 1;
  const int diff = minute_of_year - s.current_minute_of_year;
  const bool jump = diff < 0 || diff > kMaxMinutesError;
  const SolarDay raw = solar_day(day, s.latitude, s.longitude);
  if (jump || day != s.current_day)
  {
    s.current_day = day;
    s.was_sunrise = false;
    s.was_sunset = false;
  }
  s.current_minute_of_year = minute_of_year;
  s.raw = raw;
  apply_offsets(s);
}

// Raw sunrise and sunset differ.
bool valid(const Solar &s)
{
  return s.raw.sunrise.hour != s.raw.sunset.hour || s.raw.sunrise.minute != s.raw.sunset.minute;
}

// SolarCalendar_CheckForEvent: sunrise and sunset in their 3-minute windows, else day / night on a change.
Event check_event(Solar &s, const ProviderTime &t)
{
  if (!s.started)
  {
    return Event::None;
  }
  update(s, t);
  if (!valid(s))
  {
    return Event::None;
  }
  const int sr = s.on_sunrise_minute;
  const int ss = s.on_sunset_minute;
  const int now = t.hour * 60 + t.minute;
  if (!s.was_sunrise && now >= sr && now < sr + kMaxMinutesError)
  {
    s.was_sunrise = true;
    s.daytime = kDay;
    return Event::Sunrise;
  }
  if (!s.was_sunset && now >= ss && now < ss + kMaxMinutesError)
  {
    s.was_sunset = true;
    s.daytime = kNight;
    return Event::Sunset;
  }
  if (s.daytime != kDay && in_day(now, sr, ss))
  {
    s.daytime = kDay;
    return Event::Day;
  }
  if (s.daytime != kNight && in_night(now, sr, ss))
  {
    s.daytime = kNight;
    return Event::Night;
  }
  return Event::None;
}

// Offset setters.
void set_offset(Solar &s, bool sunrise, int value)
{
  if (value <= -kMinutesInDay || value >= kMinutesInDay)
  {
    return;
  }
  std::int16_t &offset = sunrise ? s.sunrise_offset : s.sunset_offset;
  if (offset != value)
  {
    (sunrise ? s.was_sunrise : s.was_sunset) = false;
  }
  offset = static_cast<std::int16_t>(value);
}

// Minutes to the next event.
int next_minutes(const Solar &s, bool sunrise, const ProviderTime &t)
{
  const auto now = static_cast<std::int16_t>(t.hour * 60 + t.minute);
  int next = (sunrise ? s.on_sunrise_minute : s.on_sunset_minute) - now;
  if (next < 0)
  {
    next += kMinutesInDay;
  }
  return next;
}

} // namespace clu_objects::sunrise

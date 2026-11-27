// Purpose: SunriseSunsetCalendar (class 39) plugin (see sunrise.h): the time provider, the Lua getters, setters and
// methods over the solar calendar of solar.cpp, the event dispatch and the 1000 ms object timer.

// <climits> before lua.hpp: ESP limits.h lacks LLONG_MAX needed by Lua 5.3.
#include <climits>

#include "sunrise/sunrise.h"

#include "sunrise/solar.h"

#include "class_catalog.h"
#include "clu/clu.h"
#include "clu_number.h"
#include "object_table.h"
#include "object_timer.h"
#include "xml_tables.h"

#include "lua.hpp"

#include <cstdio>

namespace clu_objects::sunrise
{
namespace
{

using grenton::runtime::clu_d2iz;

using grenton::gen::object_sunrise_sunset_calendar_v3::kClassId;
using grenton::gen::object_sunrise_sunset_calendar_v3::kFeatures;
using grenton::gen::object_sunrise_sunset_calendar_v3::kFeaturesCount;
using grenton::gen::object_sunrise_sunset_calendar_v3::kName;

// Events (XML).
constexpr int kEvStart = 0;
constexpr int kEvStop = 1;
constexpr int kEvSunrise = 2;
constexpr int kEvSunset = 3;
constexpr int kEvSwitch = 4;
constexpr int kEvDay = 5;
constexpr int kEvNight = 6;
// Features (img 0x226b0, indexes as the XML).
constexpr int kFeatLongitude = 0;
constexpr int kFeatLatitude = 1;
constexpr int kFeatState = 2;
constexpr int kFeatSunriseUtc = 3;
constexpr int kFeatSunsetUtc = 4;
constexpr int kFeatSunriseLocal = 5;
constexpr int kFeatSunsetLocal = 6;
constexpr int kFeatSunriseUtcTs = 7;
constexpr int kFeatSunsetUtcTs = 8;
constexpr int kFeatSunriseLocalTs = 9;
constexpr int kFeatSunsetLocalTs = 10;
constexpr int kFeatIsDayNow = 11;
constexpr int kFeatSunriseOffset = 12;
constexpr int kFeatSunsetOffset = 13;
constexpr int kFeatNextSunrise = 14;
constexpr int kFeatNextSunset = 15;
constexpr int kMethodStart = 0;
constexpr int kMethodStop = 1;
// Object timer of the construct: every 1000 ms (img 0x226a0).
constexpr std::uint32_t kTimerPeriodMs = 1000;
constexpr std::int64_t kSecondsInDay = 86400;
// Argument of a set.
constexpr int kArg = 3;

// One calendar object of the running script.
struct Calendar
{
  Solar solar;
  grenton::runtime::ObjectTimer timer;
  std::int16_t slot = -1;
};

// Calendars keyed by Vm slot, in creation order; freed on reload.
object_table::ObjectTable<Calendar> s_items{"sunrise", kPoolSize};

// Calendar of the object in argument 1, or nullptr.
Calendar *self_calendar(lua_State *state)
{
  const int slot = grenton::runtime::self_slot(state);
  return slot < 0 ? nullptr : s_items.find(slot);
}

// __LuaTimeProvider_GetSystemTime (N:124179): the RTC as UTC fields with the local date (mday, mon, year, yday).
std::tm provider_tm(lua_State *state)
{
  std::uint32_t now = 0;
  clu::rtc_seconds(state, now);
  const auto when = static_cast<std::time_t>(now);
  std::tm utc{};
  gmtime_r(&when, &utc);
  std::tm local{};
  if (localtime_r(&when, &local) != nullptr)
  {
    utc.tm_mday = local.tm_mday;
    utc.tm_mon = local.tm_mon;
    utc.tm_year = local.tm_year;
    utc.tm_yday = local.tm_yday;
  }
  return utc;
}

// The provider time as the solar calendar reads it.
ProviderTime provider_time(lua_State *state)
{
  const std::tm tm = provider_tm(state);
  return ProviderTime{tm.tm_yday, tm.tm_hour, tm.tm_min};
}

// lSunriseSunsetCalandar_ConvertToLocaltime: the provider time with the hour:minute `hm` through tz_time.
HourMinute to_local(lua_State *state, const HourMinute &hm)
{
  std::tm tm = provider_tm(state);
  tm.tm_hour = hm.hour;
  tm.tm_min = hm.minute;
  clu_tz_time(tm);
  HourMinute out;
  out.hour = static_cast<std::uint8_t>(tm.tm_hour);
  out.minute = static_cast<std::uint8_t>(tm.tm_min);
  return out;
}

// SolarCalendar_GetTimestamp (img 0xc7e84): the provider date with the event hour:minute as UTC and as local time,
// both moved by a day while the local one is outside the provider day (twice).
lua_Integer timestamp(lua_State *state, const HourMinute &hm, bool to_local)
{
  const std::tm base = provider_tm(state);
  std::tm tm = base;
  tm.tm_hour = hm.hour;
  tm.tm_min = hm.minute;
  tm.tm_sec = 0;
  std::int64_t ts_utc = clu_mktime(tm);
  std::tm local = tm;
  clu_tz_time(local);
  std::int64_t ts_local = clu_mktime(local);
  std::tm day = base;
  day.tm_hour = 0;
  day.tm_min = 0;
  day.tm_sec = 0;
  const std::int64_t ts0 = clu_mktime(day);
  day.tm_mday += 1;
  const std::int64_t ts24 = clu_mktime(day);
  for (int i = 0; i < 2; ++i)
  {
    const std::int64_t shift = ts_local < ts0 ? kSecondsInDay : (ts_local >= ts24 ? -kSecondsInDay : 0);
    ts_local += shift;
    ts_utc += shift;
  }
  return static_cast<lua_Integer>(to_local ? ts_local : ts_utc);
}

// Pushes an hour:minute text ("%02d:%02d" with the suffix) or "N/A" for an invalid day.
void push_time_text(lua_State *state, bool ok, const HourMinute &hm, const char *suffix)
{
  if (!ok)
  {
    lua_pushstring(state, "N/A");
    return;
  }
  char text[16];
  std::snprintf(text, sizeof text, "%02d:%02d%s", hm.hour, hm.minute, suffix);
  lua_pushstring(state, text);
}

// Getters 3..10 (times and timestamps), -1 for other indexes.
int push_times(lua_State *state, const Solar &s, int index)
{
  const bool ok = valid(s);
  const HourMinute &rise = s.offset_hm.sunrise;
  const HourMinute &set = s.offset_hm.sunset;
  switch (index)
  {
  case kFeatSunriseUtc:
  case kFeatSunsetUtc:
    push_time_text(state, ok, index == kFeatSunriseUtc ? rise : set, " UTC");
    return 1;
  case kFeatSunriseLocal:
  case kFeatSunsetLocal:
    push_time_text(state, ok, to_local(state, index == kFeatSunriseLocal ? rise : set), "");
    return 1;
  case kFeatSunriseUtcTs:
  case kFeatSunsetUtcTs:
  case kFeatSunriseLocalTs:
  case kFeatSunsetLocalTs:
  {
    const bool sunrise = index == kFeatSunriseUtcTs || index == kFeatSunriseLocalTs;
    const bool local = index == kFeatSunriseLocalTs || index == kFeatSunsetLocalTs;
    lua_pushinteger(state, ok ? timestamp(state, sunrise ? rise : set, local) : -1);
    return 1;
  }
  default:
    return -1;
  }
}

// Getter of class 39 (img 0x226b0); -1 past the table.
int push_results(lua_State *state, int index)
{
  const Calendar *c = self_calendar(state);
  if (c == nullptr)
  {
    return -1;
  }
  const Solar &s = c->solar;
  switch (index)
  {
  case kFeatLongitude:
    lua_pushnumber(state, static_cast<lua_Number>(s.longitude));
    return 1;
  case kFeatLatitude:
    lua_pushnumber(state, static_cast<lua_Number>(s.latitude));
    return 1;
  case kFeatState:
    lua_pushinteger(state, s.started ? 1 : 0);
    return 1;
  case kFeatIsDayNow:
    lua_pushinteger(state, valid(s) ? s.daytime : -1);
    return 1;
  case kFeatSunriseOffset:
  case kFeatSunsetOffset:
    lua_pushinteger(state, index == kFeatSunriseOffset ? s.sunrise_offset : s.sunset_offset);
    return 1;
  case kFeatNextSunrise:
  case kFeatNextSunset:
    lua_pushinteger(state, valid(s) ? next_minutes(s, index == kFeatNextSunrise, provider_time(state)) : -1);
    return 1;
  default:
    return push_times(state, s, index);
  }
}

// SolarCalendar_Start with the OnStart of the wrapper (every call).
void start(lua_State *state, Calendar &c)
{
  c.solar.started = true;
  update(c.solar, provider_time(state));
  grenton::runtime::raise_event(state, c.slot, kEvStart);
}

// Setter of class 39: Longitude / Latitude (float, recalculated), State (non-zero starts), the offsets
// ((int)luaL_checknumber, no recalculation); the read-only features answer nil; -1 past the table.
int write_results(lua_State *state, int index)
{
  Calendar *c = self_calendar(state);
  if (c == nullptr || index < kFeatLongitude || index > kFeatNextSunset)
  {
    return -1;
  }
  Solar &s = c->solar;
  if (index == kFeatLongitude || index == kFeatLatitude)
  {
    (index == kFeatLongitude ? s.longitude : s.latitude) = static_cast<float>(luaL_checknumber(state, kArg));
    update(s, provider_time(state));
  }
  else if (index == kFeatState)
  {
    if (luaL_checkinteger(state, kArg) != 0)
    {
      start(state, *c);
    }
  }
  else if (index == kFeatSunriseOffset || index == kFeatSunsetOffset)
  {
    set_offset(s, index == kFeatSunriseOffset, clu_d2iz(luaL_checknumber(state, kArg)));
  }
  lua_pushnil(state);
  return 1;
}

// execute: Start and Stop raise their event on every call; every method answers nil.
int execute_method(lua_State *state)
{
  const lua_Integer method = luaL_checkinteger(state, 2);
  Calendar *c = self_calendar(state);
  if (c != nullptr && method == kMethodStart)
  {
    start(state, *c);
  }
  else if (c != nullptr && method == kMethodStop)
  {
    c->solar.started = false;
    grenton::runtime::raise_event(state, c->slot, kEvStop);
  }
  lua_pushnil(state);
  return 1;
}

// lSunriseSunsetCalandar_OnTimer: the event of the check with its companions (sunrise: 2, 4, 5; sunset: 3, 4, 6).
void on_timer(lua_State *state, Calendar &c)
{
  switch (check_event(c.solar, provider_time(state)))
  {
  case Event::Sunrise:
    grenton::runtime::raise_event(state, c.slot, kEvSunrise);
    grenton::runtime::raise_event(state, c.slot, kEvSwitch);
    grenton::runtime::raise_event(state, c.slot, kEvDay);
    break;
  case Event::Sunset:
    grenton::runtime::raise_event(state, c.slot, kEvSunset);
    grenton::runtime::raise_event(state, c.slot, kEvSwitch);
    grenton::runtime::raise_event(state, c.slot, kEvNight);
    break;
  case Event::Day:
    grenton::runtime::raise_event(state, c.slot, kEvDay);
    break;
  case Event::Night:
    grenton::runtime::raise_event(state, c.slot, kEvNight);
    break;
  case Event::None:
    break;
  }
}

// Pool check of OBJECT:new(39, ...): nil when 64 calendars exist.
bool reserve(lua_State *)
{
  return s_items.count() < kPoolSize;
}

// construct: a stopped calendar with the Construct defaults and its 1000 ms timer.
void construct(lua_State *, int slot)
{
  Calendar *c = s_items.find_or_create(slot);
  if (c != nullptr)
  {
    c->slot = static_cast<std::int16_t>(slot);
    c->timer.start(kTimerPeriodMs);
  }
}

// Plugin tick (100 ms): the 1 s timers in creation order.
void tick(lua_State *state)
{
  for (std::size_t i = 0; i < s_items.count(); ++i)
  {
    Calendar &c = *s_items.at(i);
    if (c.timer.step())
    {
      on_timer(state, c);
    }
  }
}

// Reset callback: the calendars of the old script are freed.
void reset()
{
  s_items.clear();
}

// Days from 1970-01-01 to the civil date `y`-`m`-1 (m 1..12), proleptic Gregorian.
std::int64_t days_from_civil(std::int64_t y, unsigned m)
{
  y -= m <= 2 ? 1 : 0;
  const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
  const auto yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

} // namespace

// __mktime32 of the CLU (no zone); the month is taken modulo 12 with the year carried.
std::int64_t clu_mktime(const std::tm &tm)
{
  std::int64_t year = static_cast<std::int64_t>(tm.tm_year) + 1900;
  int mon = tm.tm_mon;
  year += mon / 12;
  mon %= 12;
  if (mon < 0)
  {
    mon += 12;
    year -= 1;
  }
  const std::int64_t days = days_from_civil(year, static_cast<unsigned>(mon + 1)) + tm.tm_mday - 1;
  return days * kSecondsInDay + static_cast<std::int64_t>(tm.tm_hour) * 3600 + tm.tm_min * 60 + tm.tm_sec;
}

// tz_time: UTC fields to the local time of openClu's zone.
bool clu_tz_time(std::tm &tm)
{
  const auto when = static_cast<std::time_t>(clu_mktime(tm));
  std::tm local{};
  if (localtime_r(&when, &local) == nullptr)
  {
    return false;
  }
  tm = local;
  return true;
}

// Registers class 39, its tick and its reset.
bool register_plugin()
{
  const grenton::runtime::ClassPlugin plugin{
      .class_id = kClassId,
      .name = kName,
      .features = kFeatures,
      .feature_count = kFeaturesCount,
      .write_results = &write_results,
      .execute = &execute_method,
      .construct = &construct,
      .push_results = &push_results,
      .reserve = &reserve,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_tick(&tick) &&
         grenton::runtime::register_reset(&reset);
}

} // namespace clu_objects::sunrise

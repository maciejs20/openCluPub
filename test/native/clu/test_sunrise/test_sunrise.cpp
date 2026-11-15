// Purpose: native tests of the SunriseSunsetCalendar (class 39): the solar maths for Gdansk and a polar latitude, the
// eight offset branches, the event sequence over a simulated day (Start at noon gives OnDay, the 3-minute sunset
// window, the day change), the jump detection, the timestamps with the day correction and the Lua plugin (texts,
// timestamps, IsDayNow, offsets, events every Start / Stop, the pool of 64).
// Run: bash .claude/skills/openclu-coding/test.sh test_sunrise

#include "sunrise/solar.h"
#include "sunrise/sunrise.h"
#include "../../support/vm_fixture.h"

#include <unity.h>

#include <string>

namespace
{

namespace ss = clu_objects::sunrise;
using test_support::fixture_eval;
using test_support::fixture_load;

// Gdansk (production SUN6998).
constexpr float kLat = 54.372f;
constexpr float kLng = 18.638f;

// A started calendar of Gdansk with raw times `sr` / `ss` (minutes) and the offsets.
ss::Solar with_raw(int sr, int sset, int off_sr, int off_ss)
{
  ss::Solar s;
  s.raw.sunrise.hour = static_cast<std::uint8_t>(sr / 60);
  s.raw.sunrise.minute = static_cast<std::uint8_t>(sr % 60);
  s.raw.sunset.hour = static_cast<std::uint8_t>(sset / 60);
  s.raw.sunset.minute = static_cast<std::uint8_t>(sset % 60);
  s.sunrise_offset = static_cast<std::int16_t>(off_sr);
  s.sunset_offset = static_cast<std::int16_t>(off_ss);
  ss::apply_offsets(s);
  return s;
}

} // namespace

// Unity hook: the RTC starts at 0.
void setUp()
{
  test_support::fixture_uptime() = 0;
}

// Unity hook after each test.
void tearDown()
{
}

// Summer solstice in Gdansk (day 172): sunrise 02:09 UTC, sunset 19:25 UTC with the CLU maths (zenith -0.96, the
// rising t for both; the published times are 02:15 / 19:18).
void test_solar_gdansk_june()
{
  const ss::SolarDay d = ss::solar_day(172, kLat, kLng);
  TEST_ASSERT_EQUAL_UINT8(2, d.sunrise.hour);
  TEST_ASSERT_EQUAL_UINT8(9, d.sunrise.minute);
  TEST_ASSERT_EQUAL_UINT8(19, d.sunset.hour);
  TEST_ASSERT_EQUAL_UINT8(25, d.sunset.minute);
}

// Winter in Gdansk (day 1): sunrise 07:06 UTC, sunset 14:32 UTC with the CLU maths.
void test_solar_gdansk_january()
{
  const ss::SolarDay d = ss::solar_day(1, kLat, kLng);
  TEST_ASSERT_EQUAL_UINT8(7, d.sunrise.hour);
  TEST_ASSERT_EQUAL_UINT8(6, d.sunrise.minute);
  TEST_ASSERT_EQUAL_UINT8(14, d.sunset.hour);
  TEST_ASSERT_EQUAL_UINT8(32, d.sunset.minute);
}

// Polar day at 80 N: no sunrise and sunset, the day is not valid.
void test_solar_polar_invalid()
{
  ss::Solar s;
  s.latitude = 80.0f;
  ss::update(s, ss::ProviderTime{171, 12, 0});
  TEST_ASSERT_FALSE(ss::valid(s));
}

// The eight offset branches of CalculateOffsettedSunriseSunset.
void test_offset_branches()
{
  // Sunrise first (06:00 / 18:00): sunrise wrapped back and kept, kept, limited by the sunset; sunset wrapped and
  // kept, wrapped and limited by the sunrise, limited by the sunrise.
  TEST_ASSERT_EQUAL_INT16(1380, with_raw(360, 1080, -420, 0).on_sunrise_minute);
  TEST_ASSERT_EQUAL_INT16(300, with_raw(360, 1080, -60, 0).on_sunrise_minute);
  TEST_ASSERT_EQUAL_INT16(1080, with_raw(360, 1080, 800, 0).on_sunrise_minute);
  TEST_ASSERT_EQUAL_INT16(40, with_raw(360, 1080, 0, 400).on_sunset_minute);
  TEST_ASSERT_EQUAL_INT16(360, with_raw(360, 1080, 0, 800).on_sunset_minute);
  TEST_ASSERT_EQUAL_INT16(360, with_raw(360, 1080, 0, -800).on_sunset_minute);
  // Sunset first (raw sunrise 20:00, sunset 04:00 in UTC minutes).
  TEST_ASSERT_EQUAL_INT16(60, with_raw(1200, 240, 300, 0).on_sunrise_minute);
  TEST_ASSERT_EQUAL_INT16(240, with_raw(1200, 240, 600, 0).on_sunrise_minute);
  TEST_ASSERT_EQUAL_INT16(240, with_raw(1200, 240, -1000, 0).on_sunrise_minute);
  TEST_ASSERT_EQUAL_INT16(1380, with_raw(1200, 240, 0, -300).on_sunset_minute);
  TEST_ASSERT_EQUAL_INT16(1200, with_raw(1200, 240, 0, -1100).on_sunset_minute);
  TEST_ASSERT_EQUAL_INT16(1200, with_raw(1200, 240, 0, 1000).on_sunset_minute);
  // Inside the limits nothing is clamped; hour:minute follow.
  const ss::Solar s = with_raw(360, 1080, -30, 45);
  TEST_ASSERT_EQUAL_INT16(330, s.on_sunrise_minute);
  TEST_ASSERT_EQUAL_UINT8(5, s.offset_hm.sunrise.hour);
  TEST_ASSERT_EQUAL_UINT8(30, s.offset_hm.sunrise.minute);
  TEST_ASSERT_EQUAL_INT16(1125, s.on_sunset_minute);
}

// Offsets: only -1439..1439 stored; a change clears was_sunrise.
void test_offset_setter_limits()
{
  ss::Solar s;
  s.was_sunrise = true;
  ss::set_offset(s, true, 1440);
  TEST_ASSERT_EQUAL_INT16(0, s.sunrise_offset);
  TEST_ASSERT_TRUE(s.was_sunrise);
  ss::set_offset(s, true, -1439);
  TEST_ASSERT_EQUAL_INT16(-1439, s.sunrise_offset);
  TEST_ASSERT_FALSE(s.was_sunrise);
}

// A day in Gdansk (raw 02:09 / 19:25): Start at noon gives Day; a jump to the sunset minute clears the flags and the
// sunset fires once in its window; the next sunrise is 403 minutes after 19:26.
void test_event_sequence()
{
  ss::Solar s;
  s.latitude = kLat;
  s.longitude = kLng;
  s.started = true;
  TEST_ASSERT_TRUE(ss::check_event(s, ss::ProviderTime{171, 12, 0}) == ss::Event::Day);
  TEST_ASSERT_TRUE(ss::check_event(s, ss::ProviderTime{171, 12, 1}) == ss::Event::None);
  TEST_ASSERT_TRUE(ss::check_event(s, ss::ProviderTime{171, 19, 25}) == ss::Event::Sunset);
  TEST_ASSERT_TRUE(ss::check_event(s, ss::ProviderTime{171, 19, 26}) == ss::Event::None);
  TEST_ASSERT_EQUAL_INT8(0, s.daytime);
  TEST_ASSERT_EQUAL_INT(403, ss::next_minutes(s, true, ss::ProviderTime{171, 19, 26}));
  // The next day (yday 172) at 02:10 is inside the sunrise window (raw sunrise of day 173 is 02:09).
  TEST_ASSERT_TRUE(ss::check_event(s, ss::ProviderTime{172, 2, 10}) == ss::Event::Sunrise);
  TEST_ASSERT_EQUAL_INT8(1, s.daytime);
}

// clu_mktime is the zone-free mktime with carries; clu_tz_time converts with the panel zone (UTC in the tests).
void test_clu_mktime()
{
  std::tm tm{};
  tm.tm_year = 124;
  tm.tm_mon = 0;
  tm.tm_mday = 32;
  TEST_ASSERT_EQUAL_INT64(1706745600, clu_objects::sunrise::clu_mktime(tm));
  tm.tm_hour = 1;
  TEST_ASSERT_TRUE(clu_objects::sunrise::clu_tz_time(tm));
  TEST_ASSERT_EQUAL_INT(1, tm.tm_mon);
  TEST_ASSERT_EQUAL_INT(1, tm.tm_mday);
}

// Plugin: stopped calendar answers the texts of 00:00 raw times as N/A; Start raises OnStart every call and OnDay on
// the first timer step; timestamps of 1970-01-01 in UTC.
void test_plugin_texts_and_events()
{
  fixture_load("SUN = OBJECT:new(39, \"SUN1\")\n"
               "st, sp, day = 0, 0, 0\n"
               "SUN:add_event(0, function() st = st + 1 end)\n"
               "SUN:add_event(1, function() sp = sp + 1 end)\n"
               "SUN:add_event(5, function() day = day + 1 end)\n");
  TEST_ASSERT_EQUAL_STRING("N/A", fixture_eval("SUN:get(3)").c_str());
  TEST_ASSERT_EQUAL_STRING("-1", fixture_eval("SUN:get(11)").c_str());
  fixture_eval("SUN:set(1, 54.372)");
  fixture_eval("SUN:set(0, 18.638)");
  test_support::fixture_uptime() = 12 * 3600;
  fixture_eval("SUN:execute(0)");
  fixture_eval("SUN:set(2, 1)");
  TEST_ASSERT_EQUAL_STRING("2", fixture_eval("st").c_str());
  TEST_ASSERT_EQUAL_STRING("07:06 UTC", fixture_eval("SUN:get(3)").c_str());
  TEST_ASSERT_EQUAL_STRING("07:06", fixture_eval("SUN:get(5)").c_str());
  TEST_ASSERT_EQUAL_STRING(std::to_string(7 * 3600 + 6 * 60).c_str(), fixture_eval("SUN:get(7)").c_str());
  TEST_ASSERT_EQUAL_STRING("-1", fixture_eval("SUN:get(11)").c_str());
  test_support::fixture_ticks(12u * 3600u * 1000u, 10);
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("day").c_str());
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("SUN:get(11)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("SUN:set(12, 2000)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("SUN:get(12)").c_str());
  fixture_eval("SUN:execute(1)");
  fixture_eval("SUN:execute(1)");
  TEST_ASSERT_EQUAL_STRING("2", fixture_eval("sp").c_str());
  TEST_ASSERT_EQUAL_STRING("float", fixture_eval("math.type(SUN:get(1))").c_str());
}

// Pool of 64: the 65th OBJECT:new(39) is nil (A-entry, H-1).
void test_plugin_pool_of_64()
{
  std::string om;
  for (int i = 1; i <= 65; ++i)
  {
    om += "S" + std::to_string(i) + " = OBJECT:new(39, \"SUN" + std::to_string(i) + "\")\n";
  }
  fixture_load(om);
  TEST_ASSERT_EQUAL_STRING("true", fixture_eval("S65 == nil and S64 ~= nil").c_str());
}

// Unity test runner.
int main()
{
  if (!test_support::fixture_open())
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_solar_gdansk_june);
  RUN_TEST(test_solar_gdansk_january);
  RUN_TEST(test_solar_polar_invalid);
  RUN_TEST(test_offset_branches);
  RUN_TEST(test_offset_setter_limits);
  RUN_TEST(test_event_sequence);
  RUN_TEST(test_clu_mktime);
  RUN_TEST(test_plugin_texts_and_events);
  RUN_TEST(test_plugin_pool_of_64);
  return UNITY_END();
}

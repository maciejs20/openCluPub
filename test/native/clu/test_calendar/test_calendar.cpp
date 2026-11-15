// Unit tests for Calendar (class 15): CRON parsing, scheduling, events, the CAL record of a:\\SETTINGS.USR and the
// migration of the old /object-settings.txt line.
// Run: bash .claude/skills/openclu-coding/test.sh test_calendar

#include "class_catalog.h"
#include "clu_registry.h"
#include "../../support/registry.h"
#include "req_eval.h"
#include "../../support/main_lua.h"

#include "calendar/calendar.h"
#include "calendar/cron.h"
#include "object_settings/object_settings.h"
#include "object_settings/settings_usr.h"
#include "../../support/md5_ref.h"
#include "../../support/settings_file.h"

#include <unity.h>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

namespace
{

grenton::runtime::Vm g_vm;
std::int64_t g_test_epoch = 1710000000; // Mon Mar 10 2024 00:00:00 GMT (approx)
std::uint32_t g_test_uptime = 100;

// Host uptime provider for test Vm.
std::uint32_t test_uptime_s()
{
  return g_test_uptime;
}

// Host epoch provider for test Vm.
std::int64_t test_epoch()
{
  return g_test_epoch;
}

// Millisecond clock for test Vm.
std::uint32_t test_clock_ms()
{
  return static_cast<std::uint32_t>(g_test_epoch * 1000);
}

// Sets the system clock and the uptime to `t` seconds, so the emulated CLU RTC (1970 + uptime before its NTP point)
// reads `t` whether it took the system time or not.
void set_clock(std::int64_t t)
{
  g_test_epoch = t;
  g_test_uptime = static_cast<std::uint32_t>(t);
}

// Moves the system clock and the uptime on by `seconds`.
void move_clock(std::int64_t seconds)
{
  set_clock(g_test_epoch + seconds);
}

// Helper to evaluate Lua expression and get string result.
void eval_lua(const char *expr, char *out, std::size_t cap)
{
  grenton::runtime::ReqReply reply = g_vm.eval(expr, out, cap, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
}

// Creates an std::tm for a specific date and time.
std::tm make_tm(int year, int mon, int mday, int hour, int min, int sec, int wday)
{
  std::tm t{};
  t.tm_year = year - 1900;
  t.tm_mon = mon - 1;
  t.tm_mday = mday;
  t.tm_hour = hour;
  t.tm_min = min;
  t.tm_sec = sec;
  t.tm_wday = wday;
  return t;
}

} // namespace

// Sets up test fixture and initializes Lua VM.
void setUp()
{
  g_test_epoch = 1710000000;
  if (!g_vm.opened())
  {
    g_vm.open(nullptr, nullptr);
  }
  g_vm.set_runtime("05.15.24-2635", test_uptime_s, test_epoch);
  g_vm.set_host(test_clock_ms, nullptr, 2000);
  clu_objects::calendar::reset();
  test_support::erase_settings();
}

void tearDown() {}

// Verifies CRON rule parsing for various valid formats (wildcard, ranges, steps, lists).
void test_cron_parse_valid_formats()
{
  using namespace clu_objects::calendar;
  CronRule rule{};

  // Production rule from om.lua
  TEST_ASSERT_TRUE(parse_cron("00 3 * * 0-6", rule));
  TEST_ASSERT_EQUAL_UINT64(1ULL << 0, rule.minutes);
  TEST_ASSERT_EQUAL_UINT32(1U << 3, rule.hours);
  TEST_ASSERT_EQUAL_UINT8(0x7F, rule.dow);
  TEST_ASSERT_TRUE((rule.flags & kCronFlagDowAll) != 0);

  // Wildcards in all fields
  TEST_ASSERT_TRUE(parse_cron("* * * * *", rule));
  TEST_ASSERT_TRUE((rule.flags & kCronFlagDomAll) != 0);
  TEST_ASSERT_TRUE((rule.flags & kCronFlagDowAll) != 0);

  // Ranges and steps
  TEST_ASSERT_TRUE(parse_cron("*/15 8-18 1-15 1-6 1-5", rule));
  TEST_ASSERT_TRUE((rule.minutes & (1ULL << 0)) != 0);
  TEST_ASSERT_TRUE((rule.minutes & (1ULL << 15)) != 0);
  TEST_ASSERT_TRUE((rule.minutes & (1ULL << 30)) != 0);
  TEST_ASSERT_TRUE((rule.minutes & (1ULL << 45)) != 0);
  TEST_ASSERT_FALSE((rule.minutes & (1ULL << 10)) != 0);

  // Lists
  TEST_ASSERT_TRUE(parse_cron("5,10,20 0,12 1,15,30 3,9 0,6", rule));
  TEST_ASSERT_TRUE((rule.minutes & (1ULL << 5)) != 0);
  TEST_ASSERT_TRUE((rule.minutes & (1ULL << 10)) != 0);
  TEST_ASSERT_TRUE((rule.minutes & (1ULL << 20)) != 0);
  TEST_ASSERT_FALSE((rule.minutes & (1ULL << 0)) != 0);
}

// Verifies boundary values for all 5 CRON fields.
void test_cron_parse_boundaries()
{
  using namespace clu_objects::calendar;
  CronRule rule{};

  // Minutes: 0 and 59 valid; 60 invalid
  TEST_ASSERT_TRUE(parse_cron("0 * * * *", rule));
  TEST_ASSERT_TRUE(parse_cron("59 * * * *", rule));
  TEST_ASSERT_FALSE(parse_cron("60 * * * *", rule));

  // Hours: 0 and 23 valid; 24 invalid
  TEST_ASSERT_TRUE(parse_cron("* 0 * * *", rule));
  TEST_ASSERT_TRUE(parse_cron("* 23 * * *", rule));
  TEST_ASSERT_FALSE(parse_cron("* 24 * * *", rule));

  // DOM: 1 and 31 valid; 0 and 32 invalid
  TEST_ASSERT_TRUE(parse_cron("* * 1 * *", rule));
  TEST_ASSERT_TRUE(parse_cron("* * 31 * *", rule));
  TEST_ASSERT_FALSE(parse_cron("* * 0 * *", rule));
  TEST_ASSERT_FALSE(parse_cron("* * 32 * *", rule));

  // Month: 1 and 12 valid; 0 and 13 invalid
  TEST_ASSERT_TRUE(parse_cron("* * * 1 *", rule));
  TEST_ASSERT_TRUE(parse_cron("* * * 12 *", rule));
  TEST_ASSERT_FALSE(parse_cron("* * * 0 *", rule));
  TEST_ASSERT_FALSE(parse_cron("* * * 13 *", rule));

  // DOW: 0 and 6 valid; 7 invalid
  TEST_ASSERT_TRUE(parse_cron("* * * * 0", rule));
  TEST_ASSERT_TRUE(parse_cron("* * * * 6", rule));
  TEST_ASSERT_FALSE(parse_cron("* * * * 7", rule));

  // Inverted range
  TEST_ASSERT_FALSE(parse_cron("30-10 * * * *", rule));
  // Step 0 becomes 1 (CLU parse_field)
  TEST_ASSERT_TRUE(parse_cron("*/0 * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(0x0FFFFFFFFFFFFFFFULL, rule.minutes);
  // Empty or invalid strings
  TEST_ASSERT_FALSE(parse_cron("", rule));
  TEST_ASSERT_FALSE(parse_cron("not a cron", rule));
  TEST_ASSERT_FALSE(parse_cron("1 2 3 4", rule)); // missing 5th field
}

// Element forms with steps like the CLU parse_field: "a/n" without an end sets only a, a missing or 0 step is 1,
// a missing end sets only the start.
void test_cron_parse_step_forms()
{
  using namespace clu_objects::calendar;
  constexpr std::uint64_t kAll = 0x0FFFFFFFFFFFFFFFULL;
  CronRule rule{};
  TEST_ASSERT_TRUE(parse_cron("10-20/5 * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64((1ULL << 10) | (1ULL << 15) | (1ULL << 20), rule.minutes);
  TEST_ASSERT_TRUE(parse_cron("0/20 * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(1ULL << 0, rule.minutes);
  TEST_ASSERT_TRUE(parse_cron("*/60 * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(1ULL << 0, rule.minutes);
  TEST_ASSERT_TRUE(parse_cron("*/61 * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(1ULL << 0, rule.minutes);
  TEST_ASSERT_TRUE(parse_cron("0-5/90 * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(1ULL << 0, rule.minutes);
  TEST_ASSERT_TRUE(parse_cron("*/ * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(kAll, rule.minutes);
  TEST_ASSERT_TRUE(parse_cron("1-5/0 * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(0x3EULL, rule.minutes);
  TEST_ASSERT_TRUE(parse_cron("1-5/ * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(0x3EULL, rule.minutes);
  TEST_ASSERT_TRUE(parse_cron("1- * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(1ULL << 1, rule.minutes);
  TEST_ASSERT_FALSE(parse_cron("1-60 * * * *", rule));
  TEST_ASSERT_TRUE(parse_cron("5/0 * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(1ULL << 5, rule.minutes);
  TEST_ASSERT_TRUE(parse_cron("5/ * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(1ULL << 5, rule.minutes);
}

// Numbers wrap in uint32 and are checked as int32 like the CLU; a step with low byte 0 is refused (the CLU hangs,
// deviation A-76); odd characters, empty elements and the end of the rule as in the CLU parse_field.
void test_cron_parse_overflow_and_refusals()
{
  using namespace clu_objects::calendar;
  constexpr std::uint64_t kAll = 0x0FFFFFFFFFFFFFFFULL;
  CronRule rule{};
  TEST_ASSERT_TRUE(parse_cron("4294967301 * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(1ULL << 5, rule.minutes);
  TEST_ASSERT_TRUE(parse_cron("5/2147483647 * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(1ULL << 5, rule.minutes);
  TEST_ASSERT_FALSE(parse_cron("2147483648 * * * *", rule));
  TEST_ASSERT_FALSE(parse_cron("*/256 * * * *", rule));
  TEST_ASSERT_TRUE(parse_cron("0-59/257 * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(kAll, rule.minutes);
  TEST_ASSERT_TRUE(parse_cron("5* * * * *", rule));
  TEST_ASSERT_EQUAL_UINT64(kAll, rule.minutes);
  TEST_ASSERT_FALSE(parse_cron("*5 * * * *", rule));
  TEST_ASSERT_FALSE(parse_cron(",5 * * * *", rule));
  TEST_ASSERT_FALSE(parse_cron("5, * * * *", rule));
  TEST_ASSERT_TRUE(parse_cron("0 0 * * * extra", rule));
  TEST_ASSERT_EQUAL_UINT64(1ULL << 0, rule.minutes);
  TEST_ASSERT_EQUAL_UINT32(1U << 0, rule.hours);
  TEST_ASSERT_FALSE(parse_cron("0\n0 * * * *", rule));
}

// Verifies cron_matches() with day-of-month and day-of-week combinations.
void test_cron_matching()
{
  using namespace clu_objects::calendar;
  CronRule rule{};
  TEST_ASSERT_TRUE(parse_cron("30 14 * * 1-5", rule)); // Mon-Fri at 14:30

  // Monday 14:30 -> match
  std::tm monday = make_tm(2024, 3, 11, 14, 30, 0, 1);
  TEST_ASSERT_TRUE(cron_matches(rule, monday));

  // Monday 14:31 -> no match
  std::tm monday_off = make_tm(2024, 3, 11, 14, 31, 0, 1);
  TEST_ASSERT_FALSE(cron_matches(rule, monday_off));

  // Sunday 14:30 -> no match
  std::tm sunday = make_tm(2024, 3, 10, 14, 30, 0, 0);
  TEST_ASSERT_FALSE(cron_matches(rule, sunday));
}

// Verifies next_cron_run_minutes() and skip calculation.
void test_cron_next_run_calculation()
{
  using namespace clu_objects::calendar;
  CronRule rule{};
  TEST_ASSERT_TRUE(parse_cron("00 15 * * *", rule)); // Every day at 15:00

  // Current time: 14:30 on same day -> next run is in 30 minutes
  std::tm now = make_tm(2024, 3, 10, 14, 30, 0, 0);
  std::time_t now_t = std::mktime(&now);
  now = *localtime(&now_t);

  int next_min = next_cron_run_minutes(rule, now, 0);
  TEST_ASSERT_EQUAL_INT(30, next_min);

  // Skipping 1 occurrence -> next run is 30 + 1440 = 1470 minutes
  int next_min_skip1 = next_cron_run_minutes(rule, now, 1);
  TEST_ASSERT_EQUAL_INT(30 + 1440, next_min_skip1);
}

// Next run like the CLU lua_crone_next_run, with the step counts of that search and the kCronMaxSteps bound.
void test_cron_next_run_like_clu()
{
  using namespace clu_objects::calendar;
  CronRule rule{};
  TEST_ASSERT_TRUE(parse_cron("0 9,11 * * 2", rule));
  CronNext n = next_cron_run(rule, make_tm(2024, 3, 11, 10, 10, 0, 1), 0);
  TEST_ASSERT_EQUAL_INT(1490, n.minutes);
  TEST_ASSERT_EQUAL_UINT32(51, n.steps);

  TEST_ASSERT_TRUE(parse_cron("0 0 29 2 *", rule));
  n = next_cron_run(rule, make_tm(2024, 3, 1, 0, 0, 0, 5), 0);
  TEST_ASSERT_EQUAL_INT(2102400, n.minutes);
  TEST_ASSERT_EQUAL_UINT32(2899, n.steps);
  n = next_cron_run(rule, make_tm(2096, 3, 1, 0, 0, 0, 4), 0);
  TEST_ASSERT_EQUAL_INT(4204800, n.minutes);
  TEST_ASSERT_EQUAL_UINT32(4359, n.steps);
  n = next_cron_run(rule, make_tm(2024, 3, 1, 0, 0, 0, 5), 1);
  TEST_ASSERT_EQUAL_INT(4206240, n.minutes);
  TEST_ASSERT_EQUAL_UINT32(5799, n.steps);

  TEST_ASSERT_TRUE(parse_cron("0 0 30 2 *", rule));
  n = next_cron_run(rule, make_tm(2024, 3, 1, 0, 0, 0, 5), 0);
  TEST_ASSERT_EQUAL_INT(-1, n.minutes);
  TEST_ASSERT_EQUAL_UINT32(0, n.steps);
}

namespace
{

// ---- Reference of the 0.5.0 search (Z-582 differential test) ----
// The 0.5.0 next-run search, kept as the reference: one step = tm_min += n, tm_isdst = -1 and a library
// normalization `norm` (mktime: the old code; timegm: newlib's mktime with tm_isdst = -1, which only normalizes the
// wall-clock fields and never moves a time in the spring-forward gap).
using Normalize = std::time_t (*)(std::tm *);

// Reference append_min with the budget of kCronMaxSteps.
bool ref_append(std::tm &t, int n, std::uint32_t &steps, Normalize norm)
{
  if (steps >= clu_objects::calendar::kCronMaxSteps)
  {
    return false;
  }
  ++steps;
  t.tm_min += n;
  t.tm_isdst = -1;
  norm(&t);
  t.tm_isdst = -1;
  return true;
}

// Reference match of the minute, hour, month and day fields (cron_matches of a complete rule).
bool ref_min(const clu_objects::calendar::CronRule &r, const std::tm &t)
{
  return (r.minutes & (1ULL << t.tm_min)) != 0;
}

// Reference hour match.
bool ref_hour(const clu_objects::calendar::CronRule &r, const std::tm &t)
{
  return (r.hours & (1U << t.tm_hour)) != 0;
}

// Reference month and day rule.
bool ref_day(const clu_objects::calendar::CronRule &r, const std::tm &t)
{
  using namespace clu_objects::calendar;
  if ((r.months & (1U << (t.tm_mon + 1))) == 0)
  {
    return false;
  }
  const bool dm = (r.dom & (1U << t.tm_mday)) != 0;
  const bool wm = (r.dow & (1U << t.tm_wday)) != 0;
  return ((r.flags & (kCronFlagDomAll | kCronFlagDowAll)) != 0) ? (dm && wm) : (dm || wm);
}

// Reference next_cron_execution (the CLU quirk kept: no retry of earlier hours after a day jump).
bool ref_once(const clu_objects::calendar::CronRule &r, std::tm &t, std::uint32_t &steps, Normalize norm)
{
  if (!ref_append(t, 1, steps, norm))
  {
    return false;
  }
  do
  {
    for (;;)
    {
      while (!ref_min(r, t))
      {
        if (!ref_append(t, 1, steps, norm))
        {
          return false;
        }
      }
      if (ref_hour(r, t))
      {
        break;
      }
      if (!ref_append(t, 1, steps, norm))
      {
        return false;
      }
    }
    while (!ref_day(r, t))
    {
      if (!ref_append(t, 1440, steps, norm))
      {
        return false;
      }
    }
  } while (!(ref_day(r, t) && ref_hour(r, t) && ref_min(r, t)));
  return true;
}

// Reference lua_crone_next_run: minutes (-1 at the bound) and steps.
clu_objects::calendar::CronNext ref_next(const clu_objects::calendar::CronRule &r, const std::tm &now, int skips,
                                         Normalize norm)
{
  clu_objects::calendar::CronNext res;
  std::tm base = now;
  const std::time_t base_t = std::mktime(&base);
  std::tm t = base;
  for (int i = 0; i < skips + 1; ++i)
  {
    if (!ref_once(r, t, res.steps, norm))
    {
      return res;
    }
  }
  t.tm_isdst = -1;
  res.minutes = static_cast<int>(std::difftime(std::mktime(&t), base_t) / 60.0);
  return res;
}

// Local broken-down time of the Unix time `ut` in the current TZ.
std::tm local_at(std::time_t ut)
{
  std::tm t{};
  localtime_r(&ut, &t);
  return t;
}

// Sets the process time zone.
void set_tz(const char *tz)
{
  setenv("TZ", tz, 1);
  tzset();
}

// Rules of the differential test: Feb 29, the spring gap (02:30 on Sundays in March), every 7 minutes, month ends.
constexpr const char *kDiffRules[] = {"0 0 29 2 *", "30 2 * 3 0", "*/7 * * * *", "59 23 31 * *", "0 3 * 10 0",
                                      "15 2 * * *", "0 0 1 * 1"};
// Base instants (UTC): around the 2024 and 2025 spring and autumn changes of CET, month ends, leap years.
constexpr std::time_t kDiffBases[] = {
    1711846800, // 2024-03-31 01:00 UTC (CET change to CEST)
    1711843200, // 2024-03-31 00:00 UTC
    1729990800, // 2024-10-27 01:00 UTC (CEST change to CET)
    1729987200, // 2024-10-27 00:00 UTC
    1743296400, // 2025-03-30 01:00 UTC
    1709164800, // 2024-02-29 00:00 UTC (leap day)
    1706745540, // 2024-01-31 23:59 UTC (month end)
    1735689540, // 2024-12-31 23:59 UTC (year end)
    4107456000, // 2100-02-28 00:00 UTC (no leap day in 2100)
};

// Runs every rule, base and skip count (0, 1, 1000) of the differential test against `norm` in the current TZ.
void diff_all(Normalize norm)
{
  using namespace clu_objects::calendar;
  constexpr int kSkips[] = {0, 1, 1000};
  for (const char *rs : kDiffRules)
  {
    CronRule rule{};
    TEST_ASSERT_TRUE(parse_cron(rs, rule));
    for (std::time_t b : kDiffBases)
    {
      for (int skips : kSkips)
      {
        const std::tm now = local_at(b);
        const CronNext want = ref_next(rule, now, skips, norm);
        const CronNext got = next_cron_run(rule, now, skips);
        char msg[96];
        std::snprintf(msg, sizeof msg, "%s base %lld skips %d", rs, static_cast<long long>(b), skips);
        TEST_ASSERT_EQUAL_INT_MESSAGE(want.minutes, got.minutes, msg);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(want.steps, got.steps, msg);
      }
    }
  }
}

} // namespace

// Z-582: in UTC the calendar-arithmetic steps give the minutes and step counts of the 0.5.0 search (mktime per step).
void test_cron_next_run_matches_mktime_search_utc()
{
  set_tz("UTC0");
  diff_all(&std::mktime);
}

// Z-582: in CET/CEST the steps give the minutes and step counts of the 0.5.0 search with newlib's mktime
// normalization (wall-clock fields only, emulated with timegm), across both DST changes.
void test_cron_next_run_matches_newlib_search_cet()
{
  set_tz("CET-1CEST,M3.5.0,M10.5.0/3");
  diff_all(&timegm);
  set_tz("UTC0");
}

// Z-582: a rule at 02:30 on Sundays in March hits the non-existent 02:30 of 2024-03-31: the wall-clock field
// matches (newlib keeps it) and the run instant is mktime's 01:30 UTC = 870 min after 2024-03-30 12:00 CET.
void test_cron_next_run_in_spring_gap()
{
  using namespace clu_objects::calendar;
  set_tz("CET-1CEST,M3.5.0,M10.5.0/3");
  CronRule rule{};
  TEST_ASSERT_TRUE(parse_cron("30 2 * 3 0", rule));
  const CronNext n = next_cron_run(rule, local_at(1711796400), 0); // 2024-03-30 11:00 UTC = 12:00 CET
  TEST_ASSERT_EQUAL_INT(870, n.minutes);
  set_tz("UTC0");
}

// Z-582: day rules that never hold end at once with -1 and 0 steps; a weekday alone (OR rule) is still possible.
void test_cron_impossible_rules_no_steps()
{
  using namespace clu_objects::calendar;
  const std::tm now = make_tm(2024, 3, 1, 0, 0, 0, 5);
  constexpr const char *kNever[] = {"0 0 30 2 *", "0 0 31 4 *", "0 0 31 2,4,6,9,11 *", "0 0 30,31 2 *"};
  for (const char *rs : kNever)
  {
    CronRule rule{};
    TEST_ASSERT_TRUE(parse_cron(rs, rule));
    const CronNext n = next_cron_run(rule, now, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, n.minutes, rs);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, n.steps, rs);
  }
  CronRule rule{};
  TEST_ASSERT_TRUE(parse_cron("0 0 30 2 1", rule)); // day 30 never, but every Monday of February
  TEST_ASSERT_TRUE(next_cron_run(rule, now, 0).minutes > 0);
  TEST_ASSERT_TRUE(parse_cron("0 0 29 2 *", rule)); // leap years only
  TEST_ASSERT_TRUE(next_cron_run(rule, now, 0).minutes > 0);
}

// Z-582: a search that uses the whole kCronMaxSteps budget (Feb 29 with 1000 skips) returns -1 quickly; the native
// time is printed (board target <= 50 ms for 50000 steps).
void test_cron_bound_search_time()
{
  using namespace clu_objects::calendar;
  CronRule rule{};
  TEST_ASSERT_TRUE(parse_cron("0 0 29 2 *", rule));
  const auto t0 = std::chrono::steady_clock::now();
  const CronNext n = next_cron_run(rule, make_tm(2024, 3, 1, 0, 0, 0, 5), 1000);
  const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
  TEST_ASSERT_EQUAL_INT(-1, n.minutes);
  TEST_ASSERT_EQUAL_UINT32(kCronMaxSteps, n.steps);
  char msg[64];
  std::snprintf(msg, sizeof msg, "50000 steps: %lld us", static_cast<long long>(us));
  TEST_MESSAGE(msg);
  TEST_ASSERT_TRUE(us < 50000);
}

// Verifies Calendar feature defaults when created via OBJECT:new.
void test_calendar_feature_defaults()
{
  const char *script = "CAL = OBJECT:new(15, 0, 0, \"CAL1234\")";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));

  char out[64] = {};
  eval_lua("CAL:get(0)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("", out);

  eval_lua("CAL:get(3)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("1", out); // 1 = Running by default

  eval_lua("CAL:get(1)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("-1", out); // -1 when never run

  eval_lua("CAL:get(2)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("-1", out); // -1 with empty rule
}

// Verifies setting rule via :set(0, rule) and handling of valid and invalid rules.
void test_calendar_set_rule()
{
  const char *script = "CAL = OBJECT:new(15, 0, 0, \"CAL1234\")\n"
                       "CAL:set(0, \"00 3 * * 0-6\")";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));

  char out[64] = {};
  eval_lua("CAL:get(0)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("00 3 * * 0-6", out);
  eval_lua("CAL:get(3)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("1", out);

  // Set invalid rule -> becomes ERROR, State becomes 0
  eval_lua("(function() CAL:set(0, \"invalid cron\") return CAL:get(0) end)()", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("ERROR", out);

  eval_lua("CAL:get(3)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0", out);
}

// Verifies Start, Stop, and CancelNext methods and event invocations; the handlers run from the event queue after
// the call, so the counters are read by the next request.
void test_calendar_methods_and_events()
{
  const char *script = "CAL = OBJECT:new(15, 0, 0, \"CAL1234\")\n"
                       "CAL:set(0, \"00 3 * * 0-6\")\n"
                       "started = 0\n"
                       "stopped = 0\n"
                       "cancelled = 0\n"
                       "CAL:add_event(1, function() started = started + 1 end)\n"
                       "CAL:add_event(2, function() stopped = stopped + 1 end)\n"
                       "CAL:add_event(3, function() cancelled = cancelled + 1 end)";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));

  char out[64] = {};
  // Stop() via execute(1)
  eval_lua("(function() CAL:execute(1) return 0 end)()", out, sizeof out);
  eval_lua("stopped", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("1", out);
  eval_lua("CAL:get(3)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0", out);

  // Start() via execute(0)
  eval_lua("(function() CAL:execute(0) return 0 end)()", out, sizeof out);
  eval_lua("started", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("1", out);
  eval_lua("CAL:get(3)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("1", out);

  // CancelNext(3) via execute(3, 3)
  eval_lua("(function() CAL:execute(3, 3) return 0 end)()", out, sizeof out);
  eval_lua("cancelled", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// Verifies OnCalendar event triggering on matching minute, and no double fire.
void test_calendar_tick_execution_and_no_double_fire()
{
  // Current test time set to Mon Mar 10 2024 14:29:50
  // Thursday 1970-01-01 14:29:50 on the CLU RTC (the calendar reads the CLU clock, R-3).
  set_clock(14 * 3600 + 29 * 60 + 50);

  const char *script = "CAL = OBJECT:new(15, 0, 0, \"CAL1234\")\n"
                       "CAL:set(0, \"30 14 * * 1-5\")\n"
                       "triggered = 0\n"
                       "CAL:add_event(0, function() triggered = triggered + 1 end)";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));

  // Arm ticks at start time
  g_vm.advance(static_cast<std::uint32_t>(g_test_epoch * 1000));

  // Advance time to 14:29:55 and tick -> no trigger
  move_clock(5);
  g_vm.advance(static_cast<std::uint32_t>(g_test_epoch * 1000));
  char out[64] = {};
  eval_lua("triggered", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0", out);

  // Advance time to 14:30:05 (matches 14:30) and tick -> triggers OnCalendar
  move_clock(10);
  g_vm.advance(static_cast<std::uint32_t>(g_test_epoch * 1000));
  eval_lua("triggered", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("1", out);

  // Another tick in same minute at 14:30:20 -> MUST NOT double fire
  move_clock(15);
  g_vm.advance(static_cast<std::uint32_t>(g_test_epoch * 1000));
  eval_lua("triggered", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("1", out);

  // SinceLastRun should now report 0 (minutes elapsed)
  eval_lua("CAL:get(1)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0", out);

  // Advance 2 minutes to 14:32 -> SinceLastRun is 2
  move_clock(120);
  eval_lua("CAL:get(1)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("2", out);
}

// Verifies CancelNext skips scheduled occurrences.
void test_calendar_cancel_next_skips()
{
  // Thursday 1970-01-01 14:29:50 on the CLU RTC (the calendar reads the CLU clock, R-3).
  set_clock(14 * 3600 + 29 * 60 + 50);

  const char *script = "CAL = OBJECT:new(15, 0, 0, \"CAL1234\")\n"
                       "CAL:set(0, \"30,31 14 * * 1-5\")\n" // Fires at 14:30 and 14:31
                       "CAL:execute(3, 1)\n"                // Cancel 1 run
                       "runs = 0\n"
                       "CAL:add_event(0, function() runs = runs + 1 end)";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));

  // Arm ticks
  g_vm.advance(static_cast<std::uint32_t>(g_test_epoch * 1000));

  // Advance to 14:30:00 -> first occurrence skipped
  move_clock(10);
  g_vm.advance(static_cast<std::uint32_t>(g_test_epoch * 1000));
  char out[64] = {};
  eval_lua("runs", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0", out);

  // Advance to 14:31:00 -> second occurrence fires!
  move_clock(60);
  g_vm.advance(static_cast<std::uint32_t>(g_test_epoch * 1000));
  eval_lua("runs", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// CAL record of a:\\SETTINGS.USR across a restart with the same om.lua: the first update stores the om.lua rule with
// its MD5; runtime changes (Stop, new rule) reach the record; after a restart the first update finds the same hash and
// gives the runtime values back (save_or_restore_calendar_data, US:7043-7083).
void test_calendar_settings_persistence_save_load()
{
  const char *script = "CAL = OBJECT:new(15, 0, 0, \"CAL1234\")\n"
                       "CAL:set(0, \"00 3 * * 0-6\")";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));

  char out[64] = {};
  eval_lua("(function() CAL:execute(1) CAL:set(0, \"15 4 * * 1-5\") return CAL:get(0) end)()", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("15 4 * * 1-5", out);
  TEST_ASSERT_TRUE(clu_objects::object_settings::pending());
  TEST_ASSERT_TRUE(test_support::flush_settings());
  // One CAL record: 24-byte header and 320 data bytes.
  TEST_ASSERT_EQUAL_size_t(24 + 320, test_support::settings_bytes().size());
  TEST_ASSERT_EQUAL_UINT8(0x0f, test_support::settings_bytes()[8]);

  TEST_ASSERT_TRUE(clu_objects::object_settings::RestoreResult::Ok == test_support::restore_settings());
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));
  eval_lua("CAL:get(3)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  eval_lua("CAL:get(0)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("15 4 * * 1-5", out);
}

// Z-586 (CLU-conformant): a Calendar without a rule in om.lua; session 1 sets "0 0 30 2 *" first (stored with its MD5),
// then "0 0 29 2 *" (stored data).  After a reload the first set of "0 0 30 2 *" matches the stored hash, so the
// stored rule "0 0 29 2 *" replaces it (l_module_store_or_restore_data, object-settings.c:94-107); the next set of
// the same session reads back as sent.
void test_calendar_first_update_restores_record_of_same_hash()
{
  const char *script = "CAL = OBJECT:new(15, 0, 0, \"CAL9001\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));
  char out[64] = {};
  eval_lua("(function() CAL:set(0, \"0 0 30 2 *\") CAL:set(0, \"0 0 29 2 *\") return CAL:get(0) end)()", out,
           sizeof out);
  TEST_ASSERT_EQUAL_STRING("0 0 29 2 *", out);
  TEST_ASSERT_TRUE(test_support::flush_settings());

  TEST_ASSERT_TRUE(clu_objects::object_settings::RestoreResult::Ok == test_support::restore_settings());
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));
  eval_lua("(function() CAL:set(0, \"0 0 30 2 *\") return CAL:get(0) end)()", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0 0 29 2 *", out);
  eval_lua("(function() CAL:set(0, \"0 0 30 2 *\") return CAL:get(0) end)()", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0 0 30 2 *", out);
}

// Merge rule: when the om.lua rule changes (new MD5), the new om.lua wins and its default State 1 applies.
void test_calendar_settings_merge_om_lua_wins_on_project_upload()
{
  const char *old_script = "CAL = OBJECT:new(15, 0, 0, \"CAL1234\")\n"
                           "CAL:set(0, \"00 3 * * 0-6\")";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, old_script, std::strlen(old_script), test_clock_ms,
                                              2000, nullptr));
  char out[64] = {};
  eval_lua("(function() CAL:execute(1) return CAL:get(3) end)()", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  TEST_ASSERT_TRUE(test_support::flush_settings());

  test_support::restore_settings();
  const char *new_script = "CAL = OBJECT:new(15, 0, 0, \"CAL1234\")\n"
                           "CAL:set(0, \"30 8 * * 1-5\")";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, new_script, std::strlen(new_script), test_clock_ms,
                                              2000, nullptr));
  eval_lua("CAL:get(0)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("30 8 * * 1-5", out);
  eval_lua("CAL:get(3)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// Which old settings file the migration reads: the main file, else the temporary one, else none.
void test_object_settings_load_path_recovery_decision()
{
  const char *p1 = clu_objects::object_settings::select_object_settings_load_path(true, true);
  TEST_ASSERT_EQUAL_STRING(clu_objects::object_settings::kObjectSettingsPath, p1);
  const char *p2 = clu_objects::object_settings::select_object_settings_load_path(true, false);
  TEST_ASSERT_EQUAL_STRING(clu_objects::object_settings::kObjectSettingsPath, p2);
  const char *p3 = clu_objects::object_settings::select_object_settings_load_path(false, true);
  TEST_ASSERT_EQUAL_STRING(clu_objects::object_settings::kObjectSettingsTmpPath, p3);
  const char *p4 = clu_objects::object_settings::select_object_settings_load_path(false, false);
  TEST_ASSERT_NULL(p4);
}

// Migration (NEW-13): an old /object-settings.txt line of the calendar (key = symbol, FNV-1a hash of the om.lua
// rule and State 1) gives its runtime rule and state at the first update, and they go into the CAL record.
void test_calendar_settings_migration_from_old_file()
{
  namespace os = clu_objects::object_settings;
  char line[128] = {};
  std::snprintf(line, sizeof line, "15 CAL1234 %08lx 0 15 4 * * 1-5\n",
                static_cast<unsigned long>(os::compute_baseline_hash("00 3 * * 0-6", 1)));
  TEST_ASSERT_TRUE(os::legacy_stage(line, std::strlen(line)));
  const char *script = "CAL = OBJECT:new(15, 0, 0, \"CAL1234\")\n"
                       "CAL:set(0, \"00 3 * * 0-6\")";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));
  os::legacy_clear();
  TEST_ASSERT_TRUE(test_support::flush_settings());
  test_support::restore_settings();
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));
  char out[64] = {};
  eval_lua("CAL:get(0)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("15 4 * * 1-5", out);
  eval_lua("CAL:get(3)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0", out);
}

// parse_entry reads an old entry line with CR/LF and tab separators (Z-113 split).
void test_object_settings_parse_entry_fields()
{
  namespace os = clu_objects::object_settings;
  int cid = 0;
  char name[16];
  std::uint32_t hash = 0;
  int state = 0;
  char payload[16];
  const char line[] = "22 CAL1 0badf00d -3 a b\n";
  TEST_ASSERT_TRUE(os::parse_entry(line, sizeof line - 1, cid, name, sizeof name, hash, state, payload,
                                   sizeof payload));
  TEST_ASSERT_EQUAL_INT(22, cid);
  TEST_ASSERT_EQUAL_STRING("CAL1", name);
  TEST_ASSERT_EQUAL_HEX32(0x0badf00du, hash);
  TEST_ASSERT_EQUAL_INT(-3, state);
  TEST_ASSERT_EQUAL_STRING("a b", payload);
  const char tabs[] = "\t7\tX\tff\t1\r\n";
  TEST_ASSERT_TRUE(os::parse_entry(tabs, sizeof tabs - 1, cid, name, sizeof name, hash, state, payload,
                                   sizeof payload));
  TEST_ASSERT_EQUAL_INT(7, cid);
  TEST_ASSERT_EQUAL_STRING("X", name);
  TEST_ASSERT_EQUAL_HEX32(0xffu, hash);
  TEST_ASSERT_EQUAL_INT(1, state);
  TEST_ASSERT_EQUAL_STRING("", payload);
}

// parse_entry refuses a negative class id, a non-hex hash, a missing state, a name or payload that does
// not fit, and an empty line.
void test_object_settings_parse_entry_refusals()
{
  namespace os = clu_objects::object_settings;
  int cid = 0;
  char name[4];
  std::uint32_t hash = 0;
  int state = 0;
  char payload[4];
  const char *bad[] = {"-1 A 0 0", "1 A zz 0", "1 A 0", "1 NAME 0 0", "1 A 0 0 long", "1x A 0 0", "\r\n", "  "};
  for (const char *line : bad)
  {
    TEST_ASSERT_FALSE_MESSAGE(os::parse_entry(line, std::strlen(line), cid, name, sizeof name, hash, state,
                                              payload, sizeof payload),
                              line);
  }
  TEST_ASSERT_TRUE(os::parse_entry("1 ABC 0 0 xyz", 13, cid, name, sizeof name, hash, state, payload,
                                   sizeof payload));
}
// Method 2 SetRule: true for a rule that parses (State kept), false without ERROR or stop for a bad one; a rule of
// 298 characters is parsed, 299 refused (set_new_rule strlen < 299).
void test_calendar_set_rule_method()
{
  const char *script = "CAL = OBJECT:new(15, 0, 0, \"CAL1234\")\nCAL:set(0, \"0 3 * * *\")\n"
                       "stops, cr = 0, 0\nCAL:add_event(2, function() stops = stops + 1 end)\n"
                       "CAL:add_event(4, function() cr = cr + 1 end)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));
  char out[64] = {};
  eval_lua("CAL:execute(2, '15 4 * * *')", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("true", out);
  eval_lua("CAL:execute(2, 'nonsense')", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("false", out);
  eval_lua("CAL:get(0)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("15 4 * * *", out);
  eval_lua("CAL:get(3)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("1", out);
  eval_lua("stops", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  // The om.lua rule and the method rule raised the change vector; the refused one did not.
  eval_lua("cr", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("2", out);
  eval_lua("CAL:execute(2, '0 5 * * *' .. string.rep(' ', 289))", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("true", out);
  eval_lua("CAL:execute(2, '0 5 * * *' .. string.rep(' ', 290))", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("false", out);
}

// The Rule property refusing a rule: ERROR, State 0, OnStop and the change vector 4.
void test_calendar_rule_error_events()
{
  const char *script = "CAL = OBJECT:new(15, 0, 0, \"CAL1234\")\n"
                       "stops, cr = 0, 0\nCAL:add_event(2, function() stops = stops + 1 end)\n"
                       "CAL:add_event(4, function() cr = cr + 1 end)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));
  char out[64] = {};
  eval_lua("CAL:set(0, 'x')", out, sizeof out);
  eval_lua("CAL:get(0) .. CAL:get(3) .. stops .. cr", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("ERROR011", out);
}

// SinceLastRun after the clock moved back: the unsigned difference in minutes (a large positive number, not -1).
void test_calendar_since_last_run_clock_back()
{
  set_clock(14 * 3600 + 29 * 50);
  const char *script = "CAL = OBJECT:new(15, 0, 0, \"CAL1234\")\nCAL:set(0, \"* * * * *\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));
  g_vm.advance(static_cast<std::uint32_t>(g_test_epoch * 1000));
  move_clock(70);
  g_vm.advance(static_cast<std::uint32_t>(g_test_epoch * 1000));
  char out[64] = {};
  eval_lua("CAL:get(1)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  move_clock(-600);
  eval_lua("CAL:get(1)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("71582778", out);
}

// The 65th OBJECT:new(15) is nil (lCalendarClass_Create pool of 64).
void test_calendar_pool_of_64()
{
  std::string om;
  for (int i = 1; i <= 65; ++i)
  {
    om += "C" + std::to_string(i) + " = OBJECT:new(15, 0, 0, \"CAL" + std::to_string(i) + "\")\n";
  }
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, om.c_str(), om.size(), test_clock_ms, 2000, nullptr));
  char out[64] = {};
  eval_lua("C65 == nil and C64 ~= nil", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("true", out);
}

// Unity test runner entry point.
// A rule that fails in the dow field keeps the earlier fields and the dow elements committed at ',' (Z-841,
// lua_crone_parse ann:66511, parse_field ann:~66380); dom-all is set, dow-all is not.
void test_cron_parse_partial_on_error()
{
  using namespace clu_objects::calendar;
  CronRule r{};
  TEST_ASSERT_FALSE(parse_cron("0 8 * * 6,7", r));
  TEST_ASSERT_EQUAL_UINT64(1u, r.minutes);
  TEST_ASSERT_EQUAL_UINT32(1u << 8, r.hours);
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFEu, r.dom);
  TEST_ASSERT_EQUAL_UINT16(0x1FFE, r.months);
  TEST_ASSERT_EQUAL_UINT8(0x40, r.dow);
  TEST_ASSERT_EQUAL_UINT8(kCronFlagDomAll, r.flags);
  // An error in the minutes field leaves an empty rule.
  TEST_ASSERT_FALSE(parse_cron("x 8 * * 1", r));
  TEST_ASSERT_EQUAL_UINT64(0u, r.minutes);
  TEST_ASSERT_EQUAL_UINT32(0u, r.hours);
  TEST_ASSERT_EQUAL_UINT8(0u, r.flags);
  // A failing element after ',' in the hours field: hours 1 committed, the later fields stay empty.
  TEST_ASSERT_FALSE(parse_cron("5 1,30 * * *", r));
  TEST_ASSERT_EQUAL_UINT64(1u << 5, r.minutes);
  TEST_ASSERT_EQUAL_UINT32(1u << 1, r.hours);
  TEST_ASSERT_EQUAL_UINT32(0u, r.dom);
  // A valid rule is unchanged (regression).
  TEST_ASSERT_TRUE(parse_cron("0 8 * * 1", r));
  TEST_ASSERT_EQUAL_UINT8(0x02, r.dow);
  TEST_ASSERT_EQUAL_UINT8(kCronFlagDomAll, r.flags);
}

// Ticks the Vm at `t` seconds on the CLU clock and returns the `triggered` counter.
int tick_at(std::int64_t t)
{
  set_clock(t);
  g_vm.advance(static_cast<std::uint32_t>(g_test_epoch * 1000));
  char out[16] = {};
  eval_lua("triggered", out, sizeof out);
  return std::atoi(out);
}

// SetRule with "0 8 * * 6,7" fails but the calendar runs on the partial rule (Saturday 08:00 fires, Monday 08:00 not);
// Rule still reads the old text (Z-841, set_new_rule ann:128746).
void test_calendar_partial_rule_after_error()
{
  constexpr std::int64_t kDay = 86400;
  set_clock(2 * kDay + 7 * 3600 + 59 * 60); // Saturday 1970-01-03 07:59
  const char *script = "CAL = OBJECT:new(15, 0, 0, \"CAL1234\")\nCAL:set(0, \"0 8 * * 1\")\n"
                       "triggered = 0\nCAL:add_event(0, function() triggered = triggered + 1 end)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));
  char out[64] = {};
  eval_lua("CAL:execute(2, '0 8 * * 6,7')", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("false", out);
  eval_lua("CAL:get(0) .. CAL:get(3)", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0 8 * * 11", out);
  TEST_ASSERT_EQUAL_INT(0, tick_at(2 * kDay + 7 * 3600 + 59 * 60 + 30));
  TEST_ASSERT_EQUAL_INT(1, tick_at(2 * kDay + 8 * 3600 + 5));
  TEST_ASSERT_EQUAL_INT(1, tick_at(4 * kDay + 7 * 3600 + 59 * 60 + 30)); // Monday 1970-01-05
  TEST_ASSERT_EQUAL_INT(1, tick_at(4 * kDay + 8 * 3600 + 5));
}

// An error in the minutes field leaves an empty rule that never fires.
void test_calendar_empty_rule_after_minutes_error()
{
  set_clock(2 * 86400 + 7 * 3600 + 59 * 60);
  const char *script = "CAL = OBJECT:new(15, 0, 0, \"CAL1234\")\nCAL:set(0, \"0 8 * * *\")\n"
                       "triggered = 0\nCAL:add_event(0, function() triggered = triggered + 1 end)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, script, std::strlen(script), test_clock_ms, 2000,
                                              nullptr));
  char out[64] = {};
  eval_lua("CAL:execute(2, 'x 8 * * 1')", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("false", out);
  TEST_ASSERT_EQUAL_INT(0, tick_at(2 * 86400 + 7 * 3600 + 59 * 60 + 30));
  TEST_ASSERT_EQUAL_INT(0, tick_at(2 * 86400 + 8 * 3600 + 5));
}

// Runs the calendar suite.
int main()
{
  // The expected times are UTC; without this the cases fail in a local time zone (e.g. Europe/Warsaw).
  setenv("TZ", "UTC0", 1);
  tzset();
  if (!test_support::register_all_classes())
  {
    return 1;
  }
  clu_objects::object_settings::set_md5(&test_support::md5_parts);
  UNITY_BEGIN();
  RUN_TEST(test_cron_parse_valid_formats);
  RUN_TEST(test_cron_parse_boundaries);
  RUN_TEST(test_cron_parse_step_forms);
  RUN_TEST(test_cron_parse_overflow_and_refusals);
  RUN_TEST(test_cron_matching);
  RUN_TEST(test_cron_next_run_calculation);
  RUN_TEST(test_cron_next_run_like_clu);
  RUN_TEST(test_cron_next_run_matches_mktime_search_utc);
  RUN_TEST(test_cron_next_run_matches_newlib_search_cet);
  RUN_TEST(test_cron_next_run_in_spring_gap);
  RUN_TEST(test_cron_impossible_rules_no_steps);
  RUN_TEST(test_cron_bound_search_time);
  RUN_TEST(test_calendar_feature_defaults);
  RUN_TEST(test_calendar_set_rule);
  RUN_TEST(test_calendar_methods_and_events);
  RUN_TEST(test_calendar_tick_execution_and_no_double_fire);
  RUN_TEST(test_calendar_cancel_next_skips);
  RUN_TEST(test_calendar_settings_persistence_save_load);
  RUN_TEST(test_calendar_first_update_restores_record_of_same_hash);
  RUN_TEST(test_calendar_settings_merge_om_lua_wins_on_project_upload);
  RUN_TEST(test_object_settings_load_path_recovery_decision);
  RUN_TEST(test_calendar_settings_migration_from_old_file);
  RUN_TEST(test_object_settings_parse_entry_fields);
  RUN_TEST(test_object_settings_parse_entry_refusals);
  RUN_TEST(test_calendar_set_rule_method);
  RUN_TEST(test_calendar_rule_error_events);
  RUN_TEST(test_calendar_since_last_run_clock_back);
  RUN_TEST(test_calendar_pool_of_64);
  RUN_TEST(test_cron_parse_partial_on_error);
  RUN_TEST(test_calendar_partial_rule_after_error);
  RUN_TEST(test_calendar_empty_rule_after_minutes_error);
  return UNITY_END();
}

// CRON parser and matcher for Grenton Calendar (class 15) and the event scheduler.
// Parses 5-field CRON expressions into bitmasks like the CLU parse_field / lua_crone_parse and computes the next
// execution like the CLU lua_crone_next_run. Pure logic; runs in the grenton task and native tests.

#include "cron.h"


namespace clu_objects::calendar
{
namespace
{

// "Not given" value of an element part (start, end or step) – the CLU's 0xFFFFFFFF.
constexpr std::uint32_t kUnset = 0xFFFFFFFFu;

// Which element part the next digit extends; None after '*' (a digit there is an error).
enum class Target : std::uint8_t
{
  Start,
  End,
  Step,
  None,
};

// Range of one CRON field (minutes 0-59, hours 0-23, dom 1-31, months 1-12, dow 0-6).
struct FieldRange
{
  std::int32_t min;
  std::int32_t max;
};

// One element of a field ("a", "a-b", "a-b/n", "*", "*/n") being read, as in the CLU parse_field.
struct Element
{
  std::uint32_t start = kUnset;
  std::uint32_t end = kUnset;
  std::uint32_t step = kUnset;
  Target target = Target::Start;
};

// Returns the element part `target` points at (never called with Target::None).
std::uint32_t &target_part(Element &e)
{
  if (e.target == Target::End)
  {
    return e.end;
  }
  return e.target == Target::Step ? e.step : e.start;
}

// Applies one digit: the first digit replaces the unset part, later ones append in uint32 (wraps mod 2^32 like the
// CLU, well defined in C++). False after '*' with no '-' or '/' (no part to extend).
bool feed_digit(Element &e, char c)
{
  if (e.target == Target::None)
  {
    return false;
  }
  std::uint32_t &part = target_part(e);
  const auto d = static_cast<std::uint32_t>(c - '0');
  part = part == kUnset ? d : part * 10u + d;
  return true;
}

// Commits an element into `mask`: the CLU checks compare the parts as int32; a step below 1 becomes 1 and only its
// low byte steps the bits. Low byte 0 is refused (the CLU set_bit loops forever there – deviation A-76). False on an
// out-of-range or reversed element.
bool commit_element(const Element &e, FieldRange r, std::uint64_t &mask)
{
  const auto start = static_cast<std::int32_t>(e.start);
  const auto end = static_cast<std::int32_t>(e.end);
  if (start < r.min || start > r.max || end > r.max)
  {
    return false;
  }
  const std::uint32_t step = static_cast<std::int32_t>(e.step) < 1 ? 1u : e.step;
  const std::uint32_t byte = step & 0xFFu;
  if (byte == 0)
  {
    return false;
  }
  if (e.end == kUnset)
  {
    mask |= 1ULL << e.start;
    return true;
  }
  if (end < start)
  {
    return false;
  }
  for (std::uint32_t v = e.start; v <= e.end; v += byte)
  {
    mask |= 1ULL << v;
  }
  return true;
}

// Feeds one character of a field token to the element; ',' commits it and starts the next one. False on an error.
bool feed_char(Element &e, char c, FieldRange r, std::uint64_t &mask)
{
  switch (c)
  {
  case '*':
    e.start = static_cast<std::uint32_t>(r.min);
    e.end = static_cast<std::uint32_t>(r.max);
    e.target = Target::None;
    return true;
  case '-':
    e.target = Target::End;
    return true;
  case '/':
    e.target = Target::Step;
    return true;
  case ',':
  {
    const bool ok = commit_element(e, r, mask);
    e = Element{};
    return ok;
  }
  default:
    break;
  }
  if (c >= '0' && c <= '9')
  {
    return feed_digit(e, c);
  }
  return false;
}

// True for the CLU token separators (space and tab only).
bool is_separator(char c)
{
  return c == ' ' || c == '\t';
}

// Parses one field token like the CLU parse_field: skips leading spaces/tabs, reads to the next space, tab or end of
// string and commits the last element. `p` ends after the token. False on any error (an empty token too).
bool parse_field(const char *&p, FieldRange r, std::uint64_t &mask)
{
  mask = 0;
  while (is_separator(*p))
  {
    ++p;
  }
  Element e;
  for (; *p != '\0' && !is_separator(*p); ++p)
  {
    if (!feed_char(e, *p, r, mask))
    {
      return false;
    }
  }
  return commit_element(e, r, mask);
}

// Stores the mask of field `i` (0 minutes .. 4 dow) into the live rule, as lua_crone_parse lets parse_field write
// straight into the cron struct (ann:66511): a field that fails keeps the elements committed before the error.
void store_field(CronRule &out, int i, std::uint64_t mask)
{
  switch (i)
  {
  case 0:
    out.minutes = mask;
    break;
  case 1:
    out.hours = static_cast<std::uint32_t>(mask);
    break;
  case 2:
    out.dom = static_cast<std::uint32_t>(mask);
    break;
  case 3:
    out.months = static_cast<std::uint16_t>(mask);
    break;
  default:
    out.dow = static_cast<std::uint8_t>(mask);
    break;
  }
}

} // namespace

// Parses a 5-field CRON string (minutes, hours, dom, months, dow) like the CLU lua_crone_parse (ann:66511); text after
// the fifth field is ignored (the CLU does not check the end).  The rule is cleared first and every field written
// into `out` as it is parsed: on an error `out` keeps the fields before it and the elements of the failing field
// that a ',' committed (parse_field ann:~66380 sets the bits at each ','); the dom-all flag is set right after a
// successful dom field, the dow-all flag only after a successful dow field.  False on any error.
bool parse_cron(const char *rule_str, CronRule &out)
{
  out = CronRule{};
  if (rule_str == nullptr)
  {
    return false;
  }
  const char *p = rule_str;
  constexpr FieldRange kRanges[5] = {{0, 59}, {0, 23}, {1, 31}, {1, 12}, {0, 6}};
  for (int i = 0; i < 5; ++i)
  {
    std::uint64_t mask = 0;
    const bool ok = parse_field(p, kRanges[i], mask);
    store_field(out, i, mask);
    if (!ok)
    {
      return false;
    }
    if (i == 2 && out.dom == 0xFFFFFFFEu)
    {
      out.flags |= kCronFlagDomAll;
    }
  }
  if (out.dow == 0x7Fu)
  {
    out.flags |= kCronFlagDowAll;
  }
  return true;
}

namespace
{

// True when the rule has at least one bit in every field (a rule with an empty field never fires).
bool rule_complete(const CronRule &rule)
{
  return !(rule.minutes == 0 || rule.hours == 0 || rule.months == 0 || (rule.dom == 0 && rule.dow == 0));
}

// True when tm's minute is in range and set in the rule.
bool minute_matches(const CronRule &rule, const std::tm &tm)
{
  return tm.tm_min >= 0 && tm.tm_min <= 59 && (rule.minutes & (1ULL << tm.tm_min)) != 0;
}

// True when tm's hour is in range and set in the rule.
bool hour_matches(const CronRule &rule, const std::tm &tm)
{
  return tm.tm_hour >= 0 && tm.tm_hour <= 23 && (rule.hours & (1U << tm.tm_hour)) != 0;
}

// True when tm's month (1..12) is in range and set in the rule.
bool month_matches(const CronRule &rule, const std::tm &tm)
{
  const int month = tm.tm_mon + 1; // 1..12
  return month >= 1 && month <= 12 && (rule.months & (1U << month)) != 0;
}

// Day rule: with "*" in day-of-month or day-of-week both must match, otherwise either one.
bool day_matches(const CronRule &rule, const std::tm &tm)
{
  const int mday = tm.tm_mday; // 1..31
  const int wday = tm.tm_wday; // 0..6
  if (mday < 1 || mday > 31 || wday < 0 || wday > 6)
  {
    return false;
  }

  const bool dom_match = (rule.dom & (1U << mday)) != 0;
  const bool dow_match = (rule.dow & (1U << wday)) != 0;

  if ((rule.flags & kCronFlagDomAll) != 0 || (rule.flags & kCronFlagDowAll) != 0)
  {
    return dom_match && dow_match;
  }
  return dom_match || dow_match;
}

} // namespace

// Checks whether tm matches rule; fields are checked in the order minute, hour, month, day.
bool cron_matches(const CronRule &rule, const std::tm &tm)
{
  return rule_complete(rule) && minute_matches(rule, tm) && hour_matches(rule, tm) && month_matches(rule, tm) &&
         day_matches(rule, tm);
}

namespace
{

constexpr int kMinutesPerDay = 1440;

// Floor division (rounds towards minus infinity) for the carry of negative values.
long long floor_div(long long a, long long b)
{
  const long long q = a / b;
  return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}

// Days from 1970-01-01 to the proleptic Gregorian date y-m-d (m 1..12), H. Hinnant's days_from_civil.
long long days_from_civil(long long y, int m, int d)
{
  y -= m <= 2 ? 1 : 0;
  const long long era = floor_div(y, 400);
  const long long yoe = y - era * 400;
  const long long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

// Inverse of days_from_civil: the date of day `z` since 1970-01-01 into `t` (year, month, day, weekday, day of year).
void civil_from_days(long long z, std::tm &t)
{
  const long long days = z;
  z += 719468;
  const long long era = floor_div(z, 146097);
  const long long doe = z - era * 146097;
  const long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const long long mp = (5 * doy + 2) / 153;
  const int d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  const int m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
  const long long y = yoe + era * 400 + (m <= 2 ? 1 : 0);
  t.tm_year = static_cast<int>(y - 1900);
  t.tm_mon = m - 1;
  t.tm_mday = d;
  // 1970-01-01 was a Thursday (4).
  t.tm_wday = static_cast<int>(days + 4 - floor_div(days + 4, 7) * 7);
  t.tm_yday = static_cast<int>(days - days_from_civil(y, 1, 1));
}

// The CLU append_min: adds `n` minutes to the local wall-clock fields of `t` and normalizes them, as the panel's
// mktime (newlib) does with tm_isdst = -1: newlib's mktime only normalizes the broken-down fields (validate_structure)
// and decides DST from them; it never moves the fields of a non-existent local time (spring-forward gap) – the
// second validate_structure call in libc_a-mktime.o runs only for an explicit tm_isdst >= 0.  So one step is plain
// calendar arithmetic (no mktime, no TZ lock, Z-582); seconds stay as they are.  Counts one step; false when the step
// budget kCronMaxSteps is used up.
bool append_min(std::tm &t, int n, std::uint32_t &steps)
{
  if (steps >= kCronMaxSteps)
  {
    return false;
  }
  ++steps;
  const long long minute_of_day = static_cast<long long>(t.tm_hour) * 60 + t.tm_min + n;
  const long long day_carry = floor_div(minute_of_day, kMinutesPerDay);
  const long long rest = minute_of_day - day_carry * kMinutesPerDay;
  t.tm_hour = static_cast<int>(rest / 60);
  t.tm_min = static_cast<int>(rest % 60);
  if (day_carry != 0)
  {
    civil_from_days(days_from_civil(t.tm_year + 1900LL, t.tm_mon + 1, t.tm_mday) + day_carry, t);
  }
  t.tm_isdst = -1;
  return true;
}

// Number of days of month `m` (1..12) in a leap year: Feb 29 counts, it occurs in leap years.
int max_days_of_month(int m)
{
  static constexpr int kDays[13] = {0, 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return kDays[m];
}

// True when some month of the rule has a valid day (1..max) set in the day-of-month field.
bool some_month_day_valid(const CronRule &rule)
{
  for (int m = 1; m <= 12; ++m)
  {
    if ((rule.months & (1U << m)) == 0)
    {
      continue;
    }
    for (int d = 1; d <= max_days_of_month(m); ++d)
    {
      if ((rule.dom & (1U << d)) != 0)
      {
        return true;
      }
    }
  }
  return false;
}

// True when the day rule of day_matches() can never hold on any date (e.g. "0 0 30 2 *", "0 0 31 4 *"): every
// date falls on every weekday over the 400-year cycle, so only the (month, day) pairs and an empty weekday field
// decide.  With "*" in one field both must match; otherwise either one (a weekday alone is enough).
bool day_rule_impossible(const CronRule &rule)
{
  const bool both = (rule.flags & kCronFlagDomAll) != 0 || (rule.flags & kCronFlagDowAll) != 0;
  if (both)
  {
    return rule.dow == 0 || !some_month_day_valid(rule);
  }
  return rule.dow == 0 && !some_month_day_valid(rule);
}

// The CLU day test of next_cron_execution: month and day rule.
bool day_ok(const CronRule &rule, const std::tm &t)
{
  return month_matches(rule, t) && day_matches(rule, t);
}

// Inner search of the CLU: from `t` to the next minute matching the minute and hour fields (minute by minute).
bool advance_to_hour_and_minute(const CronRule &rule, std::tm &t, std::uint32_t &steps)
{
  for (;;)
  {
    while (!minute_matches(rule, t))
    {
      if (!append_min(t, 1, steps))
      {
        return false;
      }
    }
    if (hour_matches(rule, t))
    {
      return true;
    }
    if (!append_min(t, 1, steps))
    {
      return false;
    }
  }
}

// One CLU next_cron_execution from `t`: one minute on, then minute/hour search and whole days until the day rule
// matches, repeated until minute, hour and day match together (keeps the CLU quirk: after a day jump the earlier
// hours of that day are not tried). False when the step budget runs out.
bool next_run_once(const CronRule &rule, std::tm &t, std::uint32_t &steps)
{
  if (!append_min(t, 1, steps))
  {
    return false;
  }
  do
  {
    if (!advance_to_hour_and_minute(rule, t, steps))
    {
      return false;
    }
    while (!day_ok(rule, t))
    {
      if (!append_min(t, 1440, steps))
      {
        return false;
      }
    }
  } while (!(day_ok(rule, t) && hour_matches(rule, t) && minute_matches(rule, t)));
  return true;
}

} // namespace

// Next run like the CLU lua_crone_next_run: next_cron_execution skips + 1 times from `now` (seconds kept), result
// in whole minutes; -1 for an incomplete rule, a day rule that never holds, an invalid time or when kCronMaxSteps is
// used up.  mktime only for the base and the result.
CronNext next_cron_run(const CronRule &rule, const std::tm &now, int skips)
{
  CronNext result;
  // An impossible day rule ends at once with the result the bounded search gives (-1, A-77), 0 steps (Z-582).
  if (!rule_complete(rule) || day_rule_impossible(rule))
  {
    return result;
  }
  std::tm base = now;
  const std::time_t base_t = std::mktime(&base);
  if (base_t == static_cast<std::time_t>(-1))
  {
    return result;
  }
  std::tm t = base;
  const int runs = (skips < 0 ? 0 : skips) + 1;
  for (int i = 0; i < runs; ++i)
  {
    if (!next_run_once(rule, t, result.steps))
    {
      return result;
    }
  }
  // The steps leave tm_isdst = -1, as the CLU append_min's mktime would: DST is decided from the wall-clock fields.
  t.tm_isdst = -1;
  const std::time_t next_t = std::mktime(&t);
  // At most kCronMaxSteps steps of at most 1440 minutes: below 2^31 minutes, so the int cast cannot overflow.
  result.minutes = static_cast<int>(std::difftime(next_t, base_t) / 60.0);
  return result;
}

// Minutes to the next run (next_cron_run without the step count).
int next_cron_run_minutes(const CronRule &rule, const std::tm &now, int skips)
{
  return next_cron_run(rule, now, skips).minutes;
}

} // namespace clu_objects::calendar

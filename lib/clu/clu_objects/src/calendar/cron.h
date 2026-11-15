#pragma once

// Purpose: CRON rule parsing and matching for Grenton Calendar (class 15).
// Evaluates schedule conditions (minutes, hours, day of month, month, day of week)
// and computes time to next execution in minutes.
// Called from the grenton task and native tests; pure functions (mktime of the base and the result uses the process
// TZ; the search steps are calendar arithmetic, Z-582).

#include <cstdint>
#include <ctime>

namespace clu_objects::calendar
{

// Bit flags for CRON wildcard matching (POSIX / Grenton rule matching).
constexpr std::uint8_t kCronFlagDomAll = 0x01;
constexpr std::uint8_t kCronFlagDowAll = 0x02;

// Parsed bitmask representation of a 5-field CRON rule.
struct CronRule
{
  std::uint64_t minutes = 0;  // Bits 0..59
  std::uint32_t hours = 0;    // Bits 0..23
  std::uint32_t dom = 0;      // Bits 1..31
  std::uint16_t months = 0;   // Bits 1..12
  std::uint8_t dow = 0;       // Bits 0..6 (0 = Sunday .. 6 = Saturday)
  std::uint8_t flags = 0;     // kCronFlagDomAll, kCronFlagDowAll
};

// Parses a 5-field CRON string (e.g. "00 3 * * 0-6") into a CronRule bitmask.
// Returns true on success, false on invalid format or out-of-range values; on false `out` holds the fields parsed
// before the error (the CLU parses into the live rule).
bool parse_cron(const char *rule_str, CronRule &out);

// Checks whether the given local time (std::tm) matches the CRON rule.
bool cron_matches(const CronRule &rule, const std::tm &tm);

// Bound of the next-run search per ToNextRun read (deviation A-77; the CLU searches without a bound): one step is
// one append_min (calendar arithmetic); a Feb-29 rule needs at most 4359 steps per run.  A day rule that never holds
// returns -1 before the search (0 steps).
inline constexpr std::uint32_t kCronMaxSteps = 50000;

// Result of the next-run search: minutes to the run (-1 = none or bound reached) and the steps used.
struct CronNext
{
  int minutes = -1;
  std::uint32_t steps = 0;
};

// Searches the next run like the CLU lua_crone_next_run (next_cron_execution skips + 1 times from `now`).
CronNext next_cron_run(const CronRule &rule, const std::tm &now, int skips);

// Minutes from `now` to the next run of `rule` after skipping `skips` runs (next_cron_run().minutes); -1 when a
// field is empty, the time is invalid or the search exceeds kCronMaxSteps.
int next_cron_run_minutes(const CronRule &rule, const std::tm &now, int skips);

} // namespace clu_objects::calendar

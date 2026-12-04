// Pass helpers of the cluplug task: pin sample clock, pass time, binding check decision (see pin_clock.h).

#include "pin_clock.h"
#include "ms_clock.h"

namespace plugins
{

// Next sample one period on; a sample late by a period or more restarts the grid from now, and one later than the
// tolerance is counted as a failed gap.
bool pin_read_due(PinReadClock &clock, uint32_t now_ms, uint8_t period_ms, uint8_t tolerance)
{
  if (clock.started && !ms_clock::reached(now_ms, clock.next_ms))
  {
    return false;
  }
  if (period_ms == 0 || !clock.started)
  {
    clock.next_ms = now_ms + period_ms;
    clock.started = true;
    return true;
  }
  const uint32_t late_ms = now_ms - clock.next_ms;
  // The tolerance in ms: `tolerance` periods past the due sample (uint8 × uint8 fits 32 bits).
  if (late_ms > static_cast<uint32_t>(tolerance) * period_ms)
  {
    ++clock.missed;
    clock.last_late_ms = late_ms;
  }
  // Within a period the grid holds; later passes restart it from now (no burst of catch-up samples).
  clock.next_ms = late_ms < period_ms ? clock.next_ms + period_ms : now_ms + period_ms;
  return true;
}

// A gap of the start goes to the summary, a later one counts.
bool pin_gap_counts(StartLate &start, bool clu_started, uint32_t late_ms)
{
  if (clu_started)
  {
    return true;
  }
  ++start.gaps;
  start.worst_ms = late_ms > start.worst_ms ? late_ms : start.worst_ms;
  return false;
}

// First gap, or the first after `quiet_ms` without one: logged; the others only recorded.  Wraps at 2^32 ms.
bool late_gap_logged(LateReport &report, uint32_t now_ms, uint32_t quiet_ms)
{
  const bool log = !report.reported || now_ms - report.last_gap_ms >= quiet_ms;
  report.reported = true;
  report.last_gap_ms = now_ms;
  return log;
}

// The larger of the two, a long-work pass leaves the maximum.
uint32_t pass_max_us(uint32_t max_us, uint32_t pass_us, bool long_work)
{
  return !long_work && pass_us > max_us ? pass_us : max_us;
}

// Counter growth since the previous pass start; unsigned subtraction carries the wrap of the 32-bit counter.  It is
// one pass only when both passes around its start ended blocked.
bool pass_cpu_us(PassCpuClock &clock, uint32_t counter, bool long_work, bool slept, uint32_t &cpu_us)
{
  const bool have = clock.started;
  cpu_us = have ? counter - clock.last : 0;
  clock.last = counter;
  clock.started = true;
  const bool one_pass = slept && clock.prev_slept;
  clock.prev_slept = slept;
  return have && !long_work && one_pass;
}

// The smaller of the two bounds.
uint32_t pass_own_us(uint32_t wall_us, uint32_t cpu_us)
{
  return wall_us < cpu_us ? wall_us : cpu_us;
}

// A sequence other than the checked one needs a check; it is remembered.
bool bindings_stale(uint32_t &checked, uint32_t seq)
{
  const bool stale = seq == kTargetsUnknown || seq != checked;
  checked = seq;
  return stale;
}

// Equal readings around the copy name its layout; otherwise unknown.
uint32_t copy_targets_seq(uint32_t before, uint32_t after)
{
  return before == after ? after : kTargetsUnknown;
}

} // namespace plugins

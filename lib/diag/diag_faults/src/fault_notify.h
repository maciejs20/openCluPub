#pragma once

// Conversion of the fault snapshot (fault_tracker.h entries) into the notifier's fault list (notify::Fault of
// lib/notify/notify_policy, platform/docs/contract.md §31): code text from the full catalogue, source, and the
// first-seen time as epoch ms from the uptime the tracker kept; the order of snapshot copy and clock readings
// (collect_notify); and the notifier warnings in the health verdict.
// Pure: any task.

#include <cstdint>
#include <vector>

#include "fault_eval.h"
#include "fault_tracker.h"
#include "notify_policy.h"

namespace faults
{

// Replaces `out` with the faults of `entries[0..n)` in their order: code = kFull[code].code, source = the entry's
// text, first_seen_ms = wall_now_ms - (uptime_now_ms - first_seen_ms) (the uptime difference is unsigned 32-bit, so a
// millis() wrap between first seen and now still gives the age); with wall_now_ms 0 (clock not set) first_seen_ms is
// 0. An entry whose code is outside the full catalogue is skipped.
void to_notify(const Entry *entries, uint8_t n, uint32_t uptime_now_ms, int64_t wall_now_ms,
               std::vector<notify::Fault> &out);

// Sources of collect_notify(): the snapshot copy and the clocks (the firmware passes faults::copy_ready, millis()
// and the wall clock) and the settle time.
struct NotifySources
{
  bool (*copy)(Entry *out, uint8_t cap, uint8_t &n) = nullptr; // false: no snapshot (lock busy, not ready yet)
  uint32_t (*uptime_ms)() = nullptr;                            // uptime clock of first_seen_ms
  int64_t (*wall_ms)() = nullptr;                               // epoch ms, 0 while the clock is not set
  uint32_t settle_ms = 0;                                       // uptime before the snapshot counts as settled
};

// Builds the notifier's fault list into `out` from `buf` (`cap` entries of scratch) (R-8, R-9): the snapshot is
// copied first and the clocks are read after it, so no entry is seen later than the clock reading; `settled` is true
// only when the copy succeeded and settle_ms of uptime passed.  A failed copy gives an empty list, not settled.
void collect_notify(const NotifySources &src, Entry *buf, uint8_t cap, std::vector<notify::Fault> &out, bool &settled);

// Adds the notifier warnings to a /health/ready verdict (sms-alerts.md: notifier failures are health warnings only):
// with `warnings` above 0 the verdict is at least degraded; when it was ready, the reason becomes
// "notify: ostrzezenia powiadomien (<n>)". A critical or degraded verdict keeps its reason; 0 changes nothing.
void add_notify_warnings(HealthVerdict &verdict, uint32_t warnings);

} // namespace faults

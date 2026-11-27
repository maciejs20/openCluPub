// Conversion of the fault snapshot into the notifier's fault list and the notifier warnings of the health verdict
// (fault_notify.h). Pure: any task.

#include "fault_notify.h"

#include <cstdio>

#include "fault_catalog.h"

namespace faults
{

// See fault_notify.h.
void to_notify(const Entry *entries, uint8_t n, uint32_t uptime_now_ms, int64_t wall_now_ms,
               std::vector<notify::Fault> &out)
{
  out.clear();
  for (uint8_t i = 0; i < n; ++i)
  {
    const Entry &entry = entries[i];
    if (entry.code >= kFullCount)
    {
      continue;
    }
    notify::Fault fault;
    fault.code = kFull[entry.code].code;
    fault.source = entry.source;
    const uint32_t age_ms = uptime_now_ms - entry.first_seen_ms;
    fault.first_seen_ms = wall_now_ms == 0 ? 0 : wall_now_ms - static_cast<int64_t>(age_ms);
    out.push_back(fault);
  }
}

// See fault_notify.h.
void collect_notify(const NotifySources &src, Entry *buf, uint8_t cap, std::vector<notify::Fault> &out, bool &settled)
{
  uint8_t n = 0;
  if (!src.copy(buf, cap, n))
  {
    out.clear();
    settled = false;
    return;
  }
  const uint32_t uptime_ms = src.uptime_ms();
  settled = uptime_ms >= src.settle_ms;
  to_notify(buf, n, uptime_ms, src.wall_ms(), out);
}

// See fault_notify.h.
void add_notify_warnings(HealthVerdict &verdict, uint32_t warnings)
{
  if (warnings == 0 || verdict.worst != health_eval::Severity::Ok)
  {
    return;
  }
  verdict.worst = health_eval::Severity::Degraded;
  std::snprintf(verdict.reason, sizeof verdict.reason, "notify: ostrzezenia powiadomien (%u)",
                static_cast<unsigned>(warnings));
}

} // namespace faults

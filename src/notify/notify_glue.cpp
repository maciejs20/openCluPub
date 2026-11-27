// openClu's hooks of the fault notifier (notify/notify_product.h: collect(), zone_rule(), clock_set()) and the thin
// start and health calls of notify/notify_glue.h. Built only with board::kFeatures.notify (scripts/build/features.py).
// Writers and readers: s_zone_dirty is set by the settings listener (the saving task) and cleared by zone_rule() (the
// owner task); s_zone is written and read by zone_rule() callers; both atomics in internal RAM.

#include "notify/notify_glue.h"

#include <Arduino.h>
#include <sys/time.h>

#include <atomic>

#include "app/app_config.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/psram.h"
#include "core_clock.h"
#include "diag/faults.h"
#include "fault_notify.h"
#include "notify/notify.h"
#include "notify/notify_product.h"
#include "time_zones.h"

namespace
{

constexpr const char *kTag = "notify";

// The time zone index to read again (set at start and by a time settings change).
std::atomic<bool> s_zone_dirty{ true };
// The stored time zone index (time_zones), as last read.
std::atomic<uint32_t> s_zone{ time_zones::kDefault };

// Settings listener: marks the zone for a new read after a time settings change. Saving task; only sets a flag.
void on_settings_changed(uint32_t changed)
{
  if ((changed & config_store::kChangedTime) != 0)
  {
    s_zone_dirty.store(true);
  }
}

// Wall clock now in epoch ms.
int64_t wall_ms()
{
  timeval now{};
  gettimeofday(&now, nullptr);
  return static_cast<int64_t>(now.tv_sec) * 1000 + now.tv_usec / 1000;
}

// Uptime in ms (millis()), the clock of the fault snapshot.
uint32_t uptime_now()
{
  return millis();
}

// Wall clock in epoch ms, 0 while it is not set.
int64_t wall_now()
{
  return notify::clock_set() ? wall_ms() : 0;
}

} // namespace

namespace notify
{

// See notify/notify_product.h. The snapshot copy lives in a heap block of fault_entries entries (PSRAM first); the
// order of copy and clock readings and the settled verdict are faults::collect_notify (R-8, R-9).
void collect(std::vector<Fault> &faults_out, bool &settled)
{
  constexpr uint8_t kCap = board::kLimits.fault_entries;
  const psram::Array<faults::Entry> entries = psram::make_array<faults::Entry>(kCap);
  if (!entries)
  {
    faults_out.clear();
    settled = false;
    return;
  }
  faults::NotifySources src;
  src.copy = &faults::copy_ready;
  src.uptime_ms = &uptime_now;
  src.wall_ms = &wall_now;
  src.settle_ms = cfg::kNotifySettleMs;
  faults::collect_notify(src, entries.get(), kCap, faults_out, settled);
}

// See notify/notify_product.h. The settings are copied into a heap block only after a time settings change.
const char *zone_rule()
{
  if (s_zone_dirty.exchange(false))
  {
    const psram::Array<settings::Settings> copy = config_store::copy();
    if (copy)
    {
      s_zone.store(copy[0].time_zone);
    }
    else
    {
      s_zone_dirty.store(true);
    }
  }
  const char *rule = time_zones::rule(s_zone.load());
  return rule != nullptr ? rule : time_zones::rule(time_zones::kDefault);
}

// See notify/notify_product.h.
bool clock_set()
{
  return wall_ms() / 1000 >= core_clock::kMinValidEpoch;
}

} // namespace notify

namespace notify_glue
{

// See notify/notify_glue.h.
void start()
{
  notify::init();
  if (!config_store::add_listener(on_settings_changed))
  {
    LOGW(kTag, "settings listener not registered");
    config_store::note_listener_missing("notify");
  }
}

// See notify/notify_glue.h.
uint32_t warning_count()
{
  return notify::warning_count();
}

// See notify/notify_glue.h.
void warnings_json(JsonArray out)
{
  notify::warnings_json(out);
}

} // namespace notify_glue

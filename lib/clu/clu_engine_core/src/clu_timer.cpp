// 100 ms timer of the CLU object (clu_timer.h): NTP point, OnTimeChange check, client/Storage poll and bus
// measurement in the order of the CLU on_timer.  Moved from the Lua CLU object (clu_objects clu.cpp).

#include "clu_timer.h"

#include <ctime>

namespace grenton::runtime::clu_object
{

using namespace clu_objects::clu;

// Starts the counters like lLocalCluClass_Init.
void timer_construct(TimerState &timer)
{
  timer = TimerState{};
  timer.ntp_ticks = kNtpFirstTicks;
}

// The first call only stores the baseline so startup does not trigger a spurious event (CLU F-77).
bool time_changed(std::int64_t local_ts, std::int64_t &prev_ts)
{
  const std::int64_t old = prev_ts;
  prev_ts = local_ts;
  if (old == 0)
  {
    return false;
  }
  const std::int64_t diff = local_ts - old;
  return diff > 60 || diff < -60;
}

// The four countdowns of on_timer in the CLU order (img:0x97720-0x978b2).
TickResult timer_tick(TimerState &timer, Model &model, const TickClock &clock)
{
  TickResult r;
  if (countdown_step(timer.ntp_ticks, kNtpPeriodTicks) && clock.has_clock)
  {
    // ntm_set_ntp_flag: the CLU clock takes the time here; the panel takes the system time when it is valid.
    clu_clock_sync_point(timer.clock_synced, clock.epoch);
  }
  if (countdown_step(timer.time_change_ticks, kTimeChangeTicks) && clock.has_clock)
  {
    // get_local_timestamp: the emulated CLU clock plus the zone offset (from 1970 before the first NTP point); the
    // baseline is the first local time read, so the first sync that moves the clock by more than 60 s fires.
    const std::int64_t ep = clu_clock_now(timer.clock_synced, clock.epoch, clock.uptime_s);
    const std::int64_t local_ts = ep + zone_offset(static_cast<std::time_t>(ep));
    r.time_change = time_changed(local_ts, timer.prev_local_ts);
  }
  r.poll = poll_step(model.poll);
  if (countdown_step(timer.bus_ticks, kBusMeasureReload))
  {
    r.bus = measure_bus(model.bus, kBusVoltage);
  }
  return r;
}

// Change first, then the direction, then the range (dump:275302-275410).
int bus_event_list(const BusEvents &events, int (&out)[3])
{
  int n = 0;
  if (events.change)
  {
    out[n++] = kOnBusVoltageChange;
  }
  if (events.rise)
  {
    out[n++] = kOnBusVoltageRise;
  }
  else if (events.lower)
  {
    out[n++] = kOnBusVoltageLower;
  }
  if (events.out_of_range)
  {
    out[n++] = kOnBusVoltageOutOfRange;
  }
  else if (events.in_range)
  {
    out[n++] = kOnBusVoltageInRange;
  }
  return n;
}

} // namespace grenton::runtime::clu_object

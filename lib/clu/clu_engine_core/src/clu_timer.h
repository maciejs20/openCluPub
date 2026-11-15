#pragma once

// Lua-free 100 ms timer of the CLU object (class 0, on_timer of the CLU, img:0x97720-0x978b2), shared by the Lua
// engine (clu_objects clu.cpp) and the static engine (src/grenton/lite/): in the CLU order the NTP point countdown
// (the emulated CLU clock takes the panel's system time there, A-33), the OnTimeChange check every 11 ticks (Z-99,
// F-77, is_time_changed N:112349), the client and Storage poll every ClientsPollInterval, then the bus voltage
// measurement once a second (24.0 V into the AnalogIn model, voltage_process dump:401160-401175, A-5).  The tick only
// decides; the engine raises the events and runs the poll.  Plain data; the grenton task owns one per CLU object.

#include "clu_object.h"

#include <cstdint>

namespace grenton::runtime::clu_object
{

// Events of the CLU object (lua_cmd_system_event numbers in l_local_clu_bus_voltage, dump:275302-275410; OnTimeChange
// CLU XML index 13).
constexpr int kOnBusVoltageChange = 8;
constexpr int kOnBusVoltageLower = 9;
constexpr int kOnBusVoltageRise = 10;
constexpr int kOnBusVoltageOutOfRange = 11;
constexpr int kOnBusVoltageInRange = 12;
constexpr int kOnTimeChangeEvent = 13;
// The bus voltage is measured every 1000 ms (voltage_process): every 10th tick of 100 ms.
constexpr std::uint32_t kBusMeasureReload = 9;

// Counters of the timer of one CLU object.
struct TimerState
{
  std::uint32_t ntp_ticks = 0;
  std::uint32_t time_change_ticks = clu_objects::clu::kTimeChangeTicks;
  std::uint32_t bus_ticks = kBusMeasureReload;
  // The emulated CLU clock took the system time at an NTP point.
  bool clock_synced = false;
  // Last local timestamp of the OnTimeChange check (CLU ctx +0xc4); 0 until the first check, which only stores it.
  std::int64_t prev_local_ts = 0;
};

// Clock of the panel for one tick: unix time (0 while not synchronised) and uptime; `has_clock` false = no clock.
struct TickClock
{
  bool has_clock = false;
  std::int64_t epoch = 0;
  std::uint32_t uptime_s = 0;
};

// What one tick asks the engine to do, in this order: OnTimeChange, the client poll (ONCLIENTS_TICK) and the
// Storage poll (ON_STORAGE_TICK), then the bus events of the measurement.
struct TickResult
{
  bool time_change = false;
  bool poll = false;
  clu_objects::clu::BusEvents bus{};
};

// lLocalCluClass_Init part of the timer (useful-source.c:4614-4648): NTP in 600 ticks, time check counter 10, bus
// measurement counter 9, no previous time.  The clock sync flag starts false (a new boot of the CLU).
void timer_construct(TimerState &timer);

// Pure time-change check (is_time_changed, dump:275966): true when |local_ts - prev_ts| > 60 and prev_ts != 0;
// prev_ts becomes local_ts in every case (the first call only stores it, CLU F-77).
bool time_changed(std::int64_t local_ts, std::int64_t &prev_ts);

// One tick of 100 ms of the CLU object with `model` (its poll timer and bus input) at `clock`.
TickResult timer_tick(TimerState &timer, Model &model, const TickClock &clock);

// Events of one bus measurement in the order l_local_clu_bus_voltage raises them: OnBusVoltageChange, then Rise or
// Lower, then OutOfRange or InRange.  Writes at most 3 event numbers into `out` and returns their count.
int bus_event_list(const clu_objects::clu::BusEvents &events, int (&out)[3]);

} // namespace grenton::runtime::clu_object

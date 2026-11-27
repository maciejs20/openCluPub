// Pure logic of the CLU object (class 0), see clu_model.h: bus voltage AnalogIn, State bits, the
// countdowns of the CLU 100 ms timer, the checks of the hidden setters and the zone offset of a time.  No Lua,
// no state.

#include "clu_model.h"

#include "clu_number.h"

#include <cmath>
#include <cstring>
#include <ctime>

namespace clu_objects::clu
{

// AnalogIn_Construct (dump:147499-147562) with the values of lLocalCluClass_Init; the flags stay.
void construct_bus(BusVoltage &bus)
{
  bus.cur_value = 0;
  bus.prev_value = 0;
  bus.scale = kBusScale;
  bus.sensitivity = kBusSensitivity;
  bus.min = kBusMin;
  bus.max = kBusMax;
}

// AnalogIn_SetSensitivity (dump:147563): no check.
void set_bus_sensitivity(BusVoltage &bus, double sensitivity)
{
  bus.sensitivity = sensitivity;
}

// AnalogIn_SetMaxValue (dump:147616): `max <= min` keeps the old maximum.
void set_bus_max(BusVoltage &bus, double max)
{
  if (max <= bus.min)
  {
    return;
  }
  bus.max = max;
}

// AnalogIn_SetMinValue (dump:147680): `min >= max` keeps the old minimum.
void set_bus_min(BusVoltage &bus, double min)
{
  if (min >= bus.max)
  {
    return;
  }
  bus.min = min;
}

namespace
{

// AnalogIn_UpdateValue (dump:147829-147902): the very first reading only sets first_read; an equal
// current value is no change; otherwise a change when |val - prev| exceeds the sensitivity.
bool update_value(BusVoltage &bus, double val)
{
  if (!bus.first_read)
  {
    bus.first_read = true;
    return false;
  }
  if (bus.cur_value == val)
  {
    return false;
  }
  const double diff = val - bus.prev_value;
  return diff > bus.sensitivity || 0 - diff > bus.sensitivity;
}

// AnalogIn_CheckRange (dump:147964-148040): outside [min, max] (divided by the scale) is OutOfRange
// on every call; back inside after being outside is InRange once.
void check_range(BusVoltage &bus, double val, BusEvents &events)
{
  const double max = bus.max / bus.scale;
  const double min = bus.min / bus.scale;
  if (val > max || val < min)
  {
    events.out_of_range = true;
    bus.out_of_range = true;
    return;
  }
  if (bus.out_of_range && val >= min && val <= max)
  {
    events.in_range = true;
    bus.out_of_range = false;
  }
}

} // namespace

// l_local_clu_bus_voltage (dump:275302-275410): without a change the values are stored and nothing
// else is checked; after a change the direction (diff vs the previous value) and the range follow.
BusEvents measure_bus(BusVoltage &bus, double volt)
{
  BusEvents events;
  events.change = update_value(bus, volt);
  if (events.change)
  {
    // AnalogIn_CheckDirection (dump:147903): diff 0 none, > 0 Rise, < 0 Lower.
    const double diff = volt - bus.prev_value;
    events.rise = diff > 0;
    events.lower = diff < 0;
    check_range(bus, volt, events);
  }
  bus.cur_value = volt;
  bus.prev_value = volt;
  return events;
}

// Highest set bit wins (highest_bitnum of the LED mode).
int state_value(const StateFlags &flags)
{
  if (flags.module_missing)
  {
    return 6;
  }
  if (flags.panic)
  {
    return 4;
  }
  if (flags.emergency)
  {
    return 3;
  }
  if (flags.telnet_debug)
  {
    return 2;
  }
  return 1;
}

// `if (counter == 0) { action; counter = reload; } else counter--;`
bool countdown_step(std::uint32_t &counter, std::uint32_t reload)
{
  if (counter == 0)
  {
    counter = reload;
    return true;
  }
  --counter;
  return false;
}

// The system time only after a sync point took it; before that the clock runs from 1970.
std::int64_t clu_clock_now(bool synced, std::int64_t system_epoch, std::uint32_t uptime_s)
{
  if (synced && system_epoch > 0)
  {
    return system_epoch;
  }
  return static_cast<std::int64_t>(uptime_s);
}

// A sync point with an invalid system time changes nothing.
void clu_clock_sync_point(bool &synced, std::int64_t system_epoch)
{
  if (system_epoch > 0)
  {
    synced = true;
  }
}

// Init values of the poll countdown.
void init_poll(PollTimer &poll)
{
  poll.interval_ms = kPollIntervalDefaultMs;
  poll.countdown_ms = 0;
}

// on_timer poll branch (img:0x97854-0x978b0).
bool poll_step(PollTimer &poll)
{
  if (poll.interval_ms == 0)
  {
    return false;
  }
  poll.countdown_ms = poll.countdown_ms < kPollStepMs ? 0 : poll.countdown_ms - kPollStepMs;
  if (poll.countdown_ms != 0)
  {
    return false;
  }
  poll.countdown_ms = poll.interval_ms;
  return true;
}

// Unsigned compare with 200; both the interval and the countdown take the value.
bool set_poll_interval(PollTimer &poll, double value)
{
  const std::uint32_t ms = grenton::runtime::clu_d2uiz(value);
  if (ms < kPollIntervalMinMs)
  {
    return false;
  }
  poll.interval_ms = ms;
  poll.countdown_ms = ms;
  return true;
}

// Unsigned compare with 11; the product wraps in 32 bits like the CLU `mul`.
bool set_alive_time(std::uint32_t &ttl_ms, double value)
{
  const std::uint32_t s = grenton::runtime::clu_d2uiz(value);
  if (s < kAliveTimeMinS)
  {
    return false;
  }
  ttl_ms = static_cast<std::uint32_t>(s * 1000u);
  return true;
}

// The CLU checks the high word for 0 and the low word for 0 or 1.
bool zwave_routing_accepts(std::int64_t value)
{
  return value == 0 || value == 1;
}

// Unsigned compare of the low word only (`uVar1 < 2` on the 32-bit result).
bool qos_accepts(std::int64_t value)
{
  return static_cast<std::uint32_t>(static_cast<std::uint64_t>(value)) < 2u;
}

// strncpy semantics plus a terminator in the extra byte.
void store_measurement_key(char *key, const char *text)
{
  std::memset(key, 0, kMeasurementKeyMax + 1);
  if (text == nullptr)
  {
    return;
  }
  std::size_t n = 0;
  while (n < kMeasurementKeyMax && text[n] != '\0')
  {
    key[n] = text[n];
    ++n;
  }
}

namespace
{

// Returns the number of days in the given year (tm_year = years since 1900).
int days_in_year(int tm_year)
{
  const int year = tm_year + 1900;
  const bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
  return leap ? 366 : 365;
}

} // namespace

// Local time minus UTC of `raw` from localtime_r and gmtime_r (newlib on the ESP has no tm_gmtoff); 0 when either
// conversion fails.
long zone_offset(std::time_t raw)
{
  std::tm loc{};
  std::tm gmt{};
  if (localtime_r(&raw, &loc) == nullptr || gmtime_r(&raw, &gmt) == nullptr)
  {
    return 0;
  }
  long loc_sec = ((static_cast<long>(loc.tm_yday) * 24 + loc.tm_hour) * 60 + loc.tm_min) * 60 + loc.tm_sec;
  long gmt_sec = ((static_cast<long>(gmt.tm_yday) * 24 + gmt.tm_hour) * 60 + gmt.tm_min) * 60 + gmt.tm_sec;
  if (loc.tm_year > gmt.tm_year)
  {
    loc_sec += static_cast<long>(days_in_year(gmt.tm_year)) * 86400;
  }
  else if (gmt.tm_year > loc.tm_year)
  {
    gmt_sec += static_cast<long>(days_in_year(loc.tm_year)) * 86400;
  }
  return loc_sec - gmt_sec;
}

// The wall-clock fields as UTC through gmtime_r, then read back in openClu's zone by mktime (DST left to the zone).
bool local_wall_to_utc(double wall, std::int64_t &utc)
{
  const auto stamp = static_cast<std::time_t>(grenton::runtime::clu_d2uiz(wall));
  std::tm parts{};
  if (gmtime_r(&stamp, &parts) == nullptr)
  {
    return false;
  }
  parts.tm_isdst = -1;
  const std::time_t t = std::mktime(&parts);
  if (t == static_cast<std::time_t>(-1))
  {
    return false;
  }
  utc = static_cast<std::int64_t>(t);
  return true;
}

} // namespace clu_objects::clu

#pragma once

// CLU plugin (class 0) public API: the panel's virtual CLU_ZWAVE_2 object.  Not a TF-Bus module.
// All functions run on the grenton task (and the main thread of a native test); the declared IP is an
// atomic because the dashboard reads it from other tasks through clu_registry.

#include <cstdint>
#include <ctime>

struct lua_State;

namespace clu_objects::clu
{

// Registers the CLU plugin (class 0) in the runtime catalogue.
bool register_plugin();

// Returns the IP address from the last OBJECT:new(0, ip, …): most-significant byte = first
// octet; 0 when not yet set.
std::uint32_t get_declared_ip_u32();

// Stores argument 3 of OBJECT:new(0, ip, …) (a number, 0xC0000264 = 192.0.2.100) as the declared IP and the
// address of `slot`; nothing when it is missing or 0.  Called from the construct callback of the class-0 plugin
// (CLU or GATE CLU object).
void note_declared_ip(lua_State *state, int slot);

// Resets the declared IP to 0.  Call on script reload so a stale address does not linger.
void reset_declared_ip();

// Pure time-change check (Z-99, F-77): returns true when |local_ts - prev_ts| > 60 and
// prev_ts != 0 (first call is always false).  Always updates prev_ts to local_ts.
// local_ts is the CLU local timestamp (epoch_utc + zone_offset_seconds).
bool check_time_change(std::int64_t local_ts, std::int64_t &prev_ts);

// Resets the tick state for OnTimeChange (counter and previous local timestamp).
// Use in tests to start from a clean state.
void reset_time_check();

// MeasurementKey (CLU feature 34) as stored by CLU:set(34, …); "" when not set.  The pointer stays
// valid until the next script load.  Grenton task only.
const char *measurement_key();
// QoS (CLU feature 24) as set by CLU:set(24, …): 0 or 1, 0 after every script load.  A remote call goes over the
// TCP link of its CLU when it is 1 at call time; a RemoteClu object created while it is 1 gets a link
// (remote/remote.h).  Grenton task only.
std::uint8_t qos();
// Local time of the emulated CLU RTC (1970 + uptime before the first CLU NTP point, the system time after it),
// as `_rtc_get_time` + `localtime` give it to the CLU objects: the clock is read whether it was set or not.
// false only without any host clock hook.  Grenton task only.
bool rtc_local_time(lua_State *state, std::tm &out);
// Seconds of the emulated CLU RTC (`_rtc_get_time().seconds`, UTC, uint32 like the CLU): the clock the virtual
// objects read (R-3: PresenceSensor, SunriseSunset, EventScheduler, Calendar, Push).  false only without any host
// clock hook.  Grenton task only.
bool rtc_seconds(lua_State *state, std::uint32_t &out);

} // namespace clu_objects::clu

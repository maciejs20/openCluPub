#pragma once

// Pure logic of the CLU object (class 0) without Lua: the bus voltage input (an AnalogIn of the CLU),
// feature 2 State from the status bits, the counters of the CLU 100 ms timer (NTP request, time
// change check, client/Storage poll) and the checks of the hidden setters (ClientsPollInterval,
// ClientsAliveTime, ZWaveRouting, MeasurementKey).  The CLU plugin (clu.cpp) keeps one instance of
// each and calls these functions from the grenton task; the functions themselves keep no state and
// may be called from any thread.  Sources: CLU 5.15.24 image and named export, CLU 5.13.02 dump
// (lLocalCluClass_Init useful-source.c:4614-4648, AnalogIn_* dump:147499-148040).

#include <cstddef>
#include <cstdint>
#include <ctime>

namespace clu_objects::clu
{

// Bus voltage the panel measures every second: A-5 (operator 2026-10-13), the panel has no TF-Bus.
constexpr double kBusVoltage = 24.0;
// AnalogInInit of lLocalCluClass_Init (useful-source.c:4641-4646): scale, sensitivity, min, max.
constexpr double kBusScale = 1.0;
constexpr double kBusSensitivity = 0.5;
constexpr double kBusMin = 23.0;
constexpr double kBusMax = 25.0;

// One AnalogIn of the CLU (AnalogIn_Construct dump:147499).  first_read and out_of_range are not
// touched by construct_bus(), like AnalogIn_Construct, which writes only the six numbers.
struct BusVoltage
{
  double cur_value = 0;
  double prev_value = 0;
  double scale = 0;
  double sensitivity = 0;
  double min = 0;
  double max = 0;
  bool first_read = false;
  bool out_of_range = false;
};

// Events of one measurement, in the order l_local_clu_bus_voltage raises them (dump:275302-275410).
struct BusEvents
{
  bool change = false;       // event 8 OnBusVoltageChange
  bool rise = false;         // event 10 OnBusVoltageRise
  bool lower = false;        // event 9 OnBusVoltageLower
  bool out_of_range = false; // event 11 OnBusVoltageOutOfRange
  bool in_range = false;     // event 12 OnBusVoltageInRange
};

// lLocalCluClass_Init: AnalogIn_Construct with the CLU defaults; a max not above min clears both.
void construct_bus(BusVoltage &bus);
// AnalogIn_SetSensitivity: any value is stored.
void set_bus_sensitivity(BusVoltage &bus, double sensitivity);
// AnalogIn_SetMaxValue: ignored when max <= min.
void set_bus_max(BusVoltage &bus, double max);
// AnalogIn_SetMinValue: ignored when min >= max.
void set_bus_min(BusVoltage &bus, double min);
// One measurement `volt` (l_local_clu_bus_voltage): UpdateValue, and only after a change
// CheckDirection and CheckRange; the current and previous value become `volt` in every case.
BusEvents measure_bus(BusVoltage &bus, double volt);

// Status bits of feature 2 State (status_leds_get_mode, dump:274243): State is the number of the
// highest set bit; with none set the system is OK (1).
struct StateFlags
{
  bool telnet_debug = false;   // user or developer telnet level != 0 (bit -> 2, dump:355940-355996)
  bool emergency = false;      // emergency script running (-> 3, dump:445532)
  bool panic = false;          // the emergency script itself failed (-> 4, dump:445698)
  bool module_missing = false; // a module of om.lua is missing (-> 6, dump:376557)
};

// Value of feature 2 State for `flags`: 6, 4, 3 or 2 for the highest flag set, else 1.
int state_value(const StateFlags &flags);

// One countdown of the CLU on_timer (img:0x97730-0x97782): true when it was 0 (the action runs and
// the counter is set to `reload`), otherwise the counter goes down by one.
bool countdown_step(std::uint32_t &counter, std::uint32_t reload);

// Emulated CLU clock (operator 2026-10-13): the panel keeps its own system SNTP (A-33), while Lua sees the
// clock the CLU would have: unsynchronised (1970 + seconds since start) until the CLU's NTP point (below) finds
// a valid system time, the system time from then on.
// Seconds of the emulated clock: `system_epoch` once `synced`, else `uptime_s` (an unset RTC from 1970).
std::int64_t clu_clock_now(bool synced, std::int64_t system_epoch, std::uint32_t uptime_s);
// One CLU NTP point: `synced` becomes true when the system time is valid (> 0); otherwise nothing changes.
void clu_clock_sync_point(bool &synced, std::int64_t system_epoch);

// NTP request: 600 ticks after Init, then every 864000 ticks of 100 ms = 24 h (img:0x97730-0x97740,
// literal 0xd2f00 at img:0x979d4).
constexpr std::uint32_t kNtpFirstTicks = 600;
constexpr std::uint32_t kNtpPeriodTicks = 864000;
// OnTimeChange check: counter set to 10 after each check and at Init, so a check every 11 ticks
// (img:0x9774e-0x97782).
constexpr std::uint32_t kTimeChangeTicks = 10;

// Client / Storage poll countdown of on_timer (img:0x97854-0x978b0), in milliseconds.
struct PollTimer
{
  std::uint32_t interval_ms = 0;
  std::uint32_t countdown_ms = 0;
};

// CLIENTS_POLL_INTERVAL and CLIENTS_TTL of lLocalCluClass_Init (useful-source.c:4620-4622).
constexpr std::uint32_t kPollIntervalDefaultMs = 1000;
constexpr std::uint32_t kClientsTtlDefaultMs = 60000;
// Smallest interval the setter takes (img:0x970fe `cmp r7, #0xc8`).
constexpr std::uint32_t kPollIntervalMinMs = 200;
// Smallest alive time in seconds the setter takes (img:0x97162 `cmp r7, #0xb`).
constexpr std::uint32_t kAliveTimeMinS = 11;
// LUATIMER_DELAY: one step of the countdown (dump:281874).
constexpr std::uint32_t kPollStepMs = 100;

// lLocalCluClass_Init: interval 1000 ms, countdown 0 (the first poll runs on the first tick).
void init_poll(PollTimer &poll);
// One 100 ms tick: a countdown below 100 becomes 0, otherwise it drops by 100; true (poll now, the
// countdown starts again from the interval) when it reached 0.  An interval of 0 never polls.
bool poll_step(PollTimer &poll);

// ClientsPollInterval set (img:0x970e0): true = taken (interval and countdown set, the setter returns
// nil); false = below 200 ms, nothing changes (the setter returns the number 1).
bool set_poll_interval(PollTimer &poll, double value);
// ClientsAliveTime set (img:0x97144): true = taken (ttl_ms = 1000 * value, 32-bit like the CLU `mul`,
// the setter returns nil); false = 10 s or less, nothing changes (the setter returns the number 1).
bool set_alive_time(std::uint32_t &ttl_ms, double value);

// ZWaveRouting set (FUN_00096a82, 5.15.24 N:111715): only the integers 0 and 1 are stored.
bool zwave_routing_accepts(std::int64_t value);

// QoS set (FUN_00097488, 5.15.24 N:112217): luaL_checkinteger, then only the low 32 bits compared unsigned with 2,
// so a value whose low word is 0 or 1 is stored (as that low word) and anything else changes nothing.
bool qos_accepts(std::int64_t value);

// MeasurementKey buffer (strncpy(…, 32) in FUN_000c0e10, N:142596): 32 characters and a terminator.
constexpr std::size_t kMeasurementKeyMax = 32;
// Stores at most kMeasurementKeyMax characters of `text` into `key` (kMeasurementKeyMax + 1 bytes)
// and terminates it; nullptr stores the empty key.
void store_measurement_key(char *key, const char *text);

// Local time minus UTC of `raw` in seconds with the panel zone rules (tm_gmtoff, which newlib lacks); 0 when the
// conversion fails.  Shared by the CLU and the GATE CLU object (LocalTime, SetDateTime).
long zone_offset(std::time_t raw);

// SetDateTime of the CLU (lLocalCluClass_SetDateTime, dump:274969): Object Manager gives the local wall-clock
// written like unix time; the CLU adds tz_offset_actual (POSIX sign), so the clock gets UTC = the wall-clock read in
// the panel zone (Z-12).  The value is taken as uint32 like __aeabi_d2uiz.  False when the conversion fails.
bool local_wall_to_utc(double wall, std::int64_t &utc);

} // namespace clu_objects::clu

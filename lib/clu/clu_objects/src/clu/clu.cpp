// CLU object plugin (class 0): Lua features (read), setters with their results, methods (execute),
// construction (lLocalCluClass_Init) and the 100 ms timer of the panel's virtual CLU_ZWAVE_2 object.
// The timer does what the CLU on_timer does (5.15.24 img:0x97720-0x978b2): the NTP point countdown, which
// switches the emulated CLU clock to the panel's system time (the panel's own SNTP runs apart, A-33),
// the OnTimeChange check every 11 ticks (Z-99, F-77, is_time_changed N:112349) and the client/Storage
// poll every ClientsPollInterval; besides it feeds the bus voltage 24.0 V once a second into the
// AnalogIn model (voltage_process dump:401160-401175, A-5).  The decisions are in clu_model.cpp and the model
// features, setter replies, method effects and OnInit constants in the shared core clu_object.cpp (clu_engine_core).
// Only from the grenton task.

#include "clu/clu.h"
#include "clu_model.h"
#include "clu_object.h"
#include "clu_status.h"
#include "clu_timer.h"

#include "class_catalog.h"
#include "clu_number.h"
#include "xml_tables.h"

#include <atomic>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <cstdio>

#include "lua.hpp"
#include "time_zones.h"

namespace clu_objects::clu
{

// Forward declaration: allows clu_tick (in the anonymous namespace) to call the public API.
bool check_time_change(std::int64_t local_ts, std::int64_t &prev_ts);

namespace
{

// Feature indices of lLocalCluClass_Properties (5.15.24 table img:0x21348, 36 entries): the model ones are in the
// shared core (clu_object.h); the ones the Lua engine serves itself follow.
using namespace grenton::runtime::clu_object;
namespace model_api = grenton::runtime::clu_object;
// The indices, events and counters of the CLU timer and the computed reads are in the shared core (clu_status.h,
// clu_timer.h).

// State of the one CLU object, set up by construct() (lLocalCluClass_Init) and cleared on every script
// load.  Grenton task only.  `bus.first_read` survives both, like the CLU, whose voltage task measured
// once before the first Init (Z entry: hypothesis on the first measurement).
struct CluState
{
  bool active = false; // a CLU object exists in the running script
  // Model features (bus AnalogIn, poll timer, alive time, MeasurementKey, QoS), shared core.
  Model model;
  // Counters of the 100 ms timer, the clock sync flag and the OnTimeChange baseline, shared core.
  TimerState timer;
  // log_file != NULL of the CLU: a:\LOGS.ON opened when this CLU object was created (init_logging, P-17).
  bool log_enabled = false;
};

CluState s_clu;

// lLocalCluClass_Log
// ClassPlugin::push override – pushes the Log feature (index 1) as a string; returns true when
// handled, false to let the host read the feature cell.
[[maybe_unused]] bool push(lua_State *state, int index)
{
  if (index == 1)
  {
    if (!grenton::runtime::clu_log_push(state))
    {
      lua_pushnil(state);
    }
    return true;
  }
  return false;
}

using grenton::runtime::FeatureCell;
using grenton::runtime::HostClock;
using grenton::runtime::LiveKind;
using grenton::runtime::LiveValue;

// ClassPlugin::seed override: State (index 2) starts at 1 (system OK per the XML); the bus voltage
// features are read from the AnalogIn model, not from cells.
[[maybe_unused]] void seed(FeatureCell &cell, int index)
{
  if (index == kStateIndex)
  {
    cell.number = model_api::seed(index);
  }
}

// ClassPlugin::read override: the computed features of the shared core (clu_status.h) with the Vm's clock, settings
// and status flags; Absent (default) for indices not handled there, letting the host use the feature cell.
[[maybe_unused]] void read(int index, const HostClock &clock, LiveValue &out)
{
  out = {};
  StatusInput in;
  in.firmware = clock.firmware;
  in.has_uptime = clock.uptime_s != nullptr;
  in.uptime_s = in.has_uptime ? clock.uptime_s() : 0;
  in.has_epoch = clock.epoch != nullptr;
  in.epoch = in.has_epoch ? clock.epoch() : 0;
  in.clock_synced = s_clu.timer.clock_synced;
  in.ntp_server = clock.ntp_server;
  in.time_zone = clock.time_zone;
  in.telnet_level = clock.telnet_level;
  in.telnet_dev_level = clock.telnet_dev_level;
  in.emergency = clock.emergency;
  in.panic = clock.panic;
  in.module_missing = clock.module_missing;
  StatusValue v;
  read_status(s_clu.model, index, in, v);
  switch (v.kind)
  {
  case StatusKind::Nil: out.kind = LiveKind::Nil; break;
  case StatusKind::Int: out.kind = LiveKind::Int; out.integer = v.integer; break;
  case StatusKind::Number: out.kind = LiveKind::Number; out.number = v.number; break;
  case StatusKind::Bool: out.kind = LiveKind::Bool; out.flag = v.flag; break;
  case StatusKind::Text:
    out.kind = LiveKind::Text;
    std::snprintf(out.text, sizeof out.text, "%s", v.text);
    break;
  case StatusKind::Absent: break;
  }
}

// Setters of the model features: DiscoveryMode (14, nil), ClientsPollInterval (15) and ClientsAliveTime
// (16): nil when taken, the number 1 when too small (img:0x970e0, img:0x97144); BusVoltage (27, nil, no
// change), its sensitivity/max/min (28-30, AnalogIn setters, nil); ZWaveRouting (33, only 0/1 stored,
// N:111715); QoS (24, low word 0 or 1 stored, nil, N:112217); MeasurementKey (34, strncpy 32, nil) and
// LastMeasurementSendTime (35, nil).  Returns the
// number of results pushed, -1 for other indices.
int write_model(lua_State *state, int index)
{
  Arg arg{};
  // The argument is checked like the CLU setter does (luaL_checknumber / checkinteger / checkstring).
  switch (model_arg(index))
  {
  case ArgKind::Unhandled:
    return -1;
  case ArgKind::Number:
    arg.number = static_cast<double>(luaL_checknumber(state, 3));
    break;
  case ArgKind::Integer:
    arg.integer = static_cast<std::int64_t>(luaL_checkinteger(state, 3));
    break;
  case ArgKind::Text:
    arg.text = luaL_checkstring(state, 3);
    break;
  case ArgKind::None:
    break;
  }
  const Write write = model_api::write_model(s_clu.model, index, arg);
  if (write.cell)
  {
    grenton::runtime::write_int_feature(state, grenton::runtime::self_slot(state), index, write.cell_value);
  }
  if (write.reply == Reply::NumberOne)
  {
    lua_pushnumber(state, 1.0);
  }
  else
  {
    lua_pushnil(state);
  }
  return 1;
}

// ClassPlugin::write_results override.  TelnetLogLevel/Dev (31/32): levels 0..4 taken, nil.  NTPServer
// (22, N:111648): a text of 100 characters or more changes nothing and returns no value at all; a
// shorter one goes to the panel settings (D-23), nil.  TimeZone (23, lLocalCluClass_SetTimeZone
// dump:275219): a number outside timezone_lut changes nothing, nil.  The model features: write_model.
// Returns the number of results, -1 for indices the host handles.
[[maybe_unused]] int write(lua_State *state, int index)
{
  // firmware CLU 5.13.02, lLocalCluClass_TelnetLogLevel
  if (index == 31)
  {
    const lua_Integer level = luaL_checkinteger(state, 3);
    if (level >= 0 && level <= 4)
    {
      grenton::runtime::set_telnet_level(state, static_cast<std::int8_t>(level));
    }
    lua_pushnil(state);
    return 1;
  }
  // lLocalCluClass_TelnetLogLevelDev (dump:273895): levels 0..4 go to the developer level, others change nothing.
  if (index == kTelnetLogLevelDevIndex)
  {
    const lua_Integer level = luaL_checkinteger(state, 3);
    if (level >= 0 && level <= 4)
    {
      grenton::runtime::set_telnet_dev_level(state, static_cast<std::int8_t>(level));
    }
    lua_pushnil(state);
    return 1;
  }
  if (index == kNtpServerIndex)
  {
    const char *url = luaL_checkstring(state, 3);
    if (std::strlen(url) > grenton::runtime::kNtpServerMax)
    {
      return 0;
    }
    grenton::runtime::store_time_config(state, url, -1);
    lua_pushnil(state);
    return 1;
  }
  if (index == kTimeZoneIndex)
  {
    const lua_Integer zone = luaL_checkinteger(state, 3);
    if (time_zones::valid(static_cast<std::int64_t>(zone)))
    {
      grenton::runtime::store_time_config(state, nullptr, static_cast<std::int64_t>(zone));
    }
    lua_pushnil(state);
    return 1;
  }
  return write_model(state, index);
}

// ClassPlugin::execute override; always returns nil.  AddToLog (0) and ClearLog (1) like lLocalCluClass_AddToLog /
// _ClearLog (5.13.02 dump:274840-274980 = 5.15.24 IMG 0x971b0-0x97286): without a:\LOGS.ON at the creation of the
// CLU object the text only goes to the console ("Log PRINT ONLY: [%s]"); with it the text and CRLF are appended to
// a:\LOG.TXT, a full store failing silently like a full CLU disk.  ClearLog reopens the file in append mode, so the
// content stays (both CLU versions; operator NEW-1 2026-10-14: like the CLU).
// SetDateTime (2, dump:274969): Object Manager gives the local wall-clock written like unix time; the
// CLU adds tz_offset_actual, which has the POSIX sign (CET-1 -> -3600), so set_time gets UTC = value -
// zone offset (Z-12).  The Z-Wave methods (3, 4, 5, 7, 8) do nothing (D-22).
[[maybe_unused]] int execute(lua_State *state)
{
  const Method effect = model_api::method(static_cast<int>(luaL_checkinteger(state, 2)));
  if (effect == Method::AddToLog)
  {
    std::size_t n = 0;
    const char *text = luaL_checklstring(state, 3, &n);
    if (s_clu.log_enabled)
    {
      grenton::runtime::clu_log_append(state, text, n);
    }
    else
    {
      grenton::runtime::console_print(state, lua_pushfstring(state, "Log PRINT ONLY: [%s]", text));
      lua_pop(state, 1);
    }
  }
  else if (effect == Method::SetDateTime)
  {
    // set_time writes the CLU RTC itself, so the emulated CLU clock shows the system time from now on.
    if (grenton::runtime::apply_local_wall_time(state, luaL_checknumber(state, 3)))
    {
      s_clu.timer.clock_synced = true;
    }
  }
  lua_pushnil(state);
  return 1;
}

// Raises `event` on the CLU object (the first object of class 0).
void raise_clu_event(lua_State *state, int event)
{
  int slots[1];
  if (grenton::runtime::collect_class_slots(state, 0, slots, 1) == 1)
  {
    grenton::runtime::raise_event(state, slots[0], event);
  }
}

// Tick of 100 ms (on_timer of the CLU, the shared core clu_timer.h): OnTimeChange, the client and Storage poll
// (ONCLIENTS_TICK, then ON_STORAGE_TICK, img:0x97888-0x97898; the thermostat tick is not here), then the bus events of
// the measurement in the CLU order.  Nothing without a CLU object.
void clu_tick(lua_State *state)
{
  if (!s_clu.active)
  {
    return;
  }
  TickClock clock;
  clock.has_clock = grenton::runtime::host_clock(state, clock.epoch, clock.uptime_s);
  const TickResult r = timer_tick(s_clu.timer, s_clu.model, clock);
  if (r.time_change)
  {
    raise_clu_event(state, kOnTimeChangeEvent);
  }
  if (r.poll)
  {
    grenton::runtime::note_client_poll(state);
    grenton::runtime::run_poll_ticks(state);
  }
  int events[3];
  const int n = bus_event_list(r.bus, events);
  for (int i = 0; i < n; ++i)
  {
    raise_clu_event(state, events[i]);
  }
}

// Local time of the emulated CLU RTC (used by the Scheduler position, compute_current_position N:119827).
bool rtc_local_time_impl(lua_State *state, std::tm &out)
{
  std::int64_t system_epoch = 0;
  std::uint32_t uptime_s = 0;
  if (!grenton::runtime::host_clock(state, system_epoch, uptime_s))
  {
    return false;
  }
  const std::time_t when = static_cast<std::time_t>(clu_clock_now(s_clu.timer.clock_synced, system_epoch, uptime_s));
  return localtime_r(&when, &out) != nullptr;
}

// Lua getMeasurementKey() of the `global` library (IMG 0xc0e4c): the MeasurementKey text, nil when empty.
int get_measurement_key(lua_State *state)
{
  if (s_clu.model.measurement_key[0] == '\0')
  {
    lua_pushnil(state);
  }
  else
  {
    lua_pushstring(state, s_clu.model.measurement_key);
  }
  return 1;
}

// Reset callback (every script load): the CLU object of the old script is gone; the next CLU is a new
// boot of the CLU, so the MeasurementKey (RAM only on the CLU) is empty again.
void clu_reset()
{
  Model model = s_clu.model;
  model_api::reset(model);
  s_clu = {};
  s_clu.model = model;
}

} // namespace

// IP address from OBJECT:new(0, ip, …): an atomic in SRAM (CAS on Xtensa must be in SRAM).
// Most significant byte = first octet; 0 = none.
static std::atomic<std::uint32_t> s_declared_ip{0};

// ClassPlugin::construct callback (lLocalCluClass_Init, useful-source.c:4614-4648): starts the CLU
// timer state (poll interval 1000 ms with the countdown at 0, TTL 60 s, NTP in 600 ticks, time check
// counter 10, AnalogIn with 0.5/23/25) and stores the IP address from OBJECT:new(0, ip, …) so that the
// grenton task can detect address conflicts (D-06).
void construct(lua_State *state, int slot)
{
  s_clu.active = true;
  model_api::construct(s_clu.model);
  timer_construct(s_clu.timer);
  // init_logging (dump:275901): a:\LOGS.ON is checked once, here; a file uploaded later changes nothing.
  s_clu.log_enabled = grenton::runtime::clu_log_enabled(state);
  note_declared_ip(state, slot);
}

// Argument 3 of OBJECT:new(0, ip, …) is the address as a number: 0xC0000264 = 192.0.2.100
// (DISCOVERY_TFBUS_WIFI.md:451); it becomes the declared IP and the slot address.  0 or no argument changes nothing.
void note_declared_ip(lua_State *state, int slot)
{
  if (lua_gettop(state) >= 3)
  {
    const lua_Number n = lua_tonumber(state, 3);
    if (n != 0)
    {
      const auto addr = grenton::runtime::clu_d2uiz(n);
      s_declared_ip.store(addr, std::memory_order_relaxed);
      grenton::runtime::set_slot_address(state, slot, addr);
    }
  }
}

// Returns the IP address declared in OBJECT:new(0, ip, …), or 0 when not yet set.
std::uint32_t get_declared_ip_u32()
{
  return s_declared_ip.load(std::memory_order_relaxed);
}

// Resets the declared IP to 0 (called on script reload so stale address does not linger).
void reset_declared_ip()
{
  s_declared_ip.store(0, std::memory_order_relaxed);
}

// Resets the OnTimeChange tick state (counter and previous timestamp).
// Called by tests to start from a known clean state.
void reset_time_check()
{
  s_clu.timer.time_change_ticks = kTimeChangeTicks;
  s_clu.timer.prev_local_ts = 0;
}

// The stored MeasurementKey ("" when none).
const char *measurement_key()
{
  return s_clu.model.measurement_key;
}

// The current QoS value (0 or 1).
std::uint8_t qos()
{
  return s_clu.model.qos;
}

// Local time of the emulated CLU RTC; false without any clock hook.
bool rtc_local_time(lua_State *state, std::tm &out)
{
  return rtc_local_time_impl(state, out);
}

// The emulated CLU clock (1970 + uptime before the first CLU NTP point, the system time after it) as uint32 seconds.
bool rtc_seconds(lua_State *state, std::uint32_t &out)
{
  std::int64_t system_epoch = 0;
  std::uint32_t uptime_s = 0;
  if (!grenton::runtime::host_clock(state, system_epoch, uptime_s))
  {
    return false;
  }
  out = static_cast<std::uint32_t>(clu_clock_now(s_clu.timer.clock_synced, system_epoch, uptime_s));
  return true;
}

// Public wrapper of the pure time-change check (Z-99, F-77).
// Returns true when |local_ts - prev_ts| > 60 s and prev_ts != 0 (first call is false).
// Always updates prev_ts to local_ts so subsequent checks compare against the new baseline.
bool check_time_change(std::int64_t local_ts, std::int64_t &prev_ts)
{
  return model_api::time_changed(local_ts, prev_ts);
}

// Registers the CLU plugin (class 0) in the runtime catalogue with its tick and reset callbacks.  The
// bus input counts as read once already: the CLU voltage task measures from boot, before the scripts
// start (hypothesis, Z entry), so the first measurement after each Init is a change from 0 to 24 V.
// Called once at startup.
bool register_plugin()
{
  using grenton::gen::clu_ZWAVE_2_ft00000003_fv203_ht00000013_hv00000001::kFeatures;
  using grenton::gen::clu_ZWAVE_2_ft00000003_fv203_ht00000013_hv00000001::kFeaturesCount;
  const grenton::runtime::ClassPlugin plugin{
      .class_id = 0,
      .name = "CLU",
      .features = kFeatures,
      .feature_count = kFeaturesCount,
      .seed = &seed,
      .read = &read,
      .write_results = &write,
      .push = &push,
      .execute = &execute,
      .construct = &construct,
  };
  s_clu.model.bus.first_read = true;
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_tick(&clu_tick) &&
         grenton::runtime::register_reset(&clu_reset) &&
         grenton::runtime::register_global_function("getMeasurementKey", &get_measurement_key);
}

} // namespace clu_objects::clu


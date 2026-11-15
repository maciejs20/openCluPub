// Purpose: GATE CLU object (class 0 of CLU_GATE_MODBUS fv578, docs/gate-modbus/modbus.md section 2): live features
// (uptime, clock, firmware, time zone, telnet level, cloud flags, ResetReason), the setters with their checks,
// SetDateTime, OnInit at address 1 and the ClientReportInterval poll of the clients and Storage registrations.
// Indices come from the generated fv578 table by name (D-16).  Features the panel cannot have (A-64): UseCloud and
// CloudConnection read false, OverloadDetection is only stored.  The clock follows the CLU emulation (clu_model):
// 1970 + uptime until it is synchronised, here by a valid system time while UseNTP is on or by SetDateTime.
// Only from the grenton task.

// <climits> before lua.hpp: ESP <limits.h> is missing LLONG_MAX which Lua 5.3 requires.
#include <climits>

#include "lua.hpp"

#include "gate_objects.h"

#include "class_catalog.h"
#include "clu_number.h"
#include "clu/clu.h"
#include "clu_model.h"
#include "gate_tables.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace gate_objects
{
namespace
{

namespace gen = grenton::gen::clu_GATE_MODBUS_ft00000001_fv00000578_ht00000012_hv00000002;

using grenton::runtime::FeatureCell;
using grenton::runtime::HostClock;
using grenton::runtime::LiveKind;
using grenton::runtime::LiveValue;

// Looks up the index of feature `name` in the fv578 table; -1 when missing.
int feature(const char *name)
{
  for (std::size_t i = 0; i < gen::kFeaturesCount; ++i)
  {
    if (std::strcmp(gen::kFeatures[i].name, name) == 0)
    {
      return gen::kFeatures[i].index;
    }
  }
  return -1;
}

// Looks up the index of method `name` in the fv578 table; -1 when missing.
int method(const char *name)
{
  for (std::size_t i = 0; i < gen::kMethodsCount; ++i)
  {
    if (std::strcmp(gen::kMethods[i].name, name) == 0)
    {
      return gen::kMethods[i].index;
    }
  }
  return -1;
}

// Looks up the address of event `name` in the fv578 table; -1 when missing.
int event(const char *name)
{
  for (std::size_t i = 0; i < gen::kEventsCount; ++i)
  {
    if (std::strcmp(gen::kEvents[i].name, name) == 0)
    {
      return gen::kEvents[i].address;
    }
  }
  return -1;
}

const int kUptime = feature("Uptime");
const int kReportInterval = feature("ClientReportInterval");
const int kPrimaryDns = feature("PrimaryDNS");
const int kSecondaryDns = feature("SecondaryDNS");
const int kDate = feature("Date");
const int kTime = feature("Time");
const int kLocalTime = feature("LocalTime");
const int kTimeZone = feature("TimeZone");
const int kUnixTime = feature("UnixTime");
const int kFirmware = feature("FirmwareVersion");
const int kUseCloud = feature("UseCloud");
const int kCloudConnection = feature("CloudConnection");
const int kNtpTimeout = feature("NTPTimeout");
const int kUseNtp = feature("UseNTP");
const int kTelnetLevel = feature("TelnetLogLevel");
const int kTelnetBusLevel = feature("TelnetBusLogLevel");
const int kOverload = feature("OverloadDetection");
const int kResetReason = feature("ResetReason");
const int kFrameSpace = feature("ModbusMasterFrameSpace");
const int kSetDateTime = method("SetDateTime");
const int kOnInit = event("OnInit");

// XML defaults of fv578 for the cells the host keeps (G578:features).
constexpr const char *kPrimaryDnsDefault = "8.8.8.8";
constexpr const char *kSecondaryDnsDefault = "8.8.4.4";
constexpr double kNtpTimeoutDefaultMs = 5000;
constexpr double kUseNtpDefault = 1;

// State of the one GATE CLU object: set by construct(), cleared on every script load.  Grenton task only.
struct GateState
{
  bool active = false;                      // a GATE CLU object exists in the running script
  clu_objects::clu::PollTimer poll;         // ClientReportInterval countdown (100 ms steps)
  bool use_ntp = true;                      // UseNTP: a valid system time synchronises the clock
  bool clock_set = false;                   // SetDateTime wrote the clock
};

GateState s_gate;
// ResetReason of this start (set_start_cause before the load).  Grenton task only.
std::uint8_t s_reset_reason = 0;

// True when every element this plugin serves was found in the table.
bool indexes_ready()
{
  const int all[] = {kUptime,   kReportInterval, kPrimaryDns,  kSecondaryDns, kDate,          kTime,
                     kLocalTime, kTimeZone,      kUnixTime,    kFirmware,     kUseCloud,      kCloudConnection,
                     kNtpTimeout, kUseNtp,       kTelnetLevel, kTelnetBusLevel, kOverload,    kResetReason,
                     kFrameSpace, kSetDateTime,  kOnInit};
  for (const int index : all)
  {
    if (index < 0)
    {
      return false;
    }
  }
  return true;
}

// Seconds of the GATE clock: the system time once synchronised (valid system time with UseNTP on, or after
// SetDateTime), else 1970 + uptime like an unset CLU RTC.
std::int64_t clock_now(const HostClock &clock)
{
  const std::int64_t system_epoch = clock.epoch != nullptr ? clock.epoch() : 0;
  const std::uint32_t uptime_s = clock.uptime_s != nullptr ? clock.uptime_s() : 0;
  const bool synced = s_gate.clock_set || (s_gate.use_ntp && system_epoch > 0);
  return clu_objects::clu::clu_clock_now(synced, system_epoch, uptime_s);
}

// ClassPlugin::seed: the XML defaults of the host cells (DNS, NTPTimeout; UseNTP for completeness, it reads live);
// the rest start at 0.
void seed(FeatureCell &cell, int index)
{
  if (index == kPrimaryDns)
  {
    cell.set_text(kPrimaryDnsDefault);
  }
  else if (index == kSecondaryDns)
  {
    cell.set_text(kSecondaryDnsDefault);
  }
  else if (index == kNtpTimeout)
  {
    cell.number = kNtpTimeoutDefaultMs;
  }
  else if (index == kUseNtp)
  {
    cell.number = kUseNtpDefault;
  }
}

// Clock features: Date (YYYY-MM-DD), Time (hh:mm:ss), LocalTime (zone wall clock written like unix time, Z-12) and
// UnixTime (UTC).  false for other indices or without any clock.
bool read_clock(int index, const HostClock &clock, LiveValue &out)
{
  if ((index != kDate && index != kTime && index != kLocalTime && index != kUnixTime) ||
      (clock.uptime_s == nullptr && clock.epoch == nullptr))
  {
    return false;
  }
  const std::int64_t epoch = clock_now(clock);
  if (index == kUnixTime || index == kLocalTime)
  {
    out.kind = LiveKind::Int;
    out.integer = index == kUnixTime ? epoch : epoch + clu_objects::clu::zone_offset(static_cast<std::time_t>(epoch));
    return true;
  }
  const std::time_t when = static_cast<std::time_t>(epoch);
  std::tm local{};
  if (localtime_r(&when, &local) == nullptr)
  {
    out.kind = LiveKind::Nil;
    return true;
  }
  out.kind = LiveKind::Text;
  if (index == kDate)
  {
    std::snprintf(out.text, sizeof out.text, "%04d-%02d-%02d", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
  }
  else
  {
    std::snprintf(out.text, sizeof out.text, "%02d:%02d:%02d", local.tm_hour, local.tm_min, local.tm_sec);
  }
  return true;
}

// ClassPlugin::read: live values; Absent (the host cell) for DNS, NTPTimeout, TelnetBusLogLevel,
// OverloadDetection and ModbusMasterFrameSpace.
void read(int index, const HostClock &clock, LiveValue &out)
{
  out = {};
  if (index == kUptime)
  {
    out.kind = LiveKind::Int;
    out.integer = clock.uptime_s != nullptr ? static_cast<std::int64_t>(clock.uptime_s()) : 0;
  }
  else if (index == kReportInterval)
  {
    out.kind = LiveKind::Int;
    out.integer = s_gate.poll.interval_ms;
  }
  else if (index == kFirmware)
  {
    out.kind = LiveKind::Text;
    const bool given = clock.firmware != nullptr && clock.firmware[0] != '\0';
    std::snprintf(out.text, sizeof out.text, "%s", given ? clock.firmware : kFirmwareVersion);
  }
  else if (index == kTimeZone)
  {
    out.kind = LiveKind::Int;
    out.integer = clock.time_zone;
  }
  else if (index == kUseCloud || index == kCloudConnection)
  {
    // A-64: no cloud client on the panel.
    out.kind = LiveKind::Bool;
    out.flag = false;
  }
  else if (index == kTelnetLevel)
  {
    out.kind = LiveKind::Int;
    out.integer = clock.telnet_level;
  }
  else if (index == kUseNtp)
  {
    out.kind = LiveKind::Bool;
    out.flag = s_gate.use_ntp;
  }
  else if (index == kResetReason)
  {
    out.kind = LiveKind::Int;
    out.integer = s_reset_reason;
  }
  else
  {
    read_clock(index, clock, out);
  }
}

// Lua value of a bool feature at argument 3: a boolean as is, a number as != 0.
bool lua_flag(lua_State *state)
{
  if (lua_isboolean(state, 3))
  {
    return lua_toboolean(state, 3) != 0;
  }
  return luaL_checknumber(state, 3) != 0;
}

// Setters with a check: ClientReportInterval, TimeZone (into the panel settings like the CLU), TelnetLogLevel,
// TelnetBusLogLevel and ModbusMasterFrameSpace take values of their XML range and change nothing otherwise (Z-550);
// UseNTP is stored and drives the clock; UseCloud is accepted and stays off (A-64).  Each pushes nil.  -1 for
// the indices the host writes (DNS, NTPTimeout, OverloadDetection).
int write(lua_State *state, int index)
{
  const int slot = grenton::runtime::self_slot(state);
  if (index == kReportInterval)
  {
    const double ms = static_cast<double>(luaL_checknumber(state, 3));
    if (report_interval_accepts(ms))
    {
      s_gate.poll.interval_ms = static_cast<std::uint32_t>(ms);
      s_gate.poll.countdown_ms = s_gate.poll.interval_ms;
    }
  }
  else if (index == kTimeZone)
  {
    const lua_Integer zone = luaL_checkinteger(state, 3);
    if (time_zone_accepts(static_cast<std::int64_t>(zone)))
    {
      grenton::runtime::store_time_config(state, nullptr, static_cast<std::int64_t>(zone));
    }
  }
  else if (index == kTelnetLevel || index == kTelnetBusLevel || index == kFrameSpace)
  {
    const auto value = static_cast<std::int64_t>(luaL_checkinteger(state, 3));
    if (index == kTelnetLevel && log_level_accepts(value))
    {
      grenton::runtime::set_telnet_level(state, static_cast<std::int8_t>(value));
    }
    else if ((index == kTelnetBusLevel && log_level_accepts(value)) ||
             (index == kFrameSpace && frame_space_accepts(value)))
    {
      grenton::runtime::write_int_feature(state, slot, index, value);
    }
  }
  else if (index == kUseNtp)
  {
    s_gate.use_ntp = lua_flag(state);
  }
  else if (index == kUseCloud)
  {
    lua_flag(state);
  }
  else
  {
    return -1;
  }
  lua_pushnil(state);
  return 1;
}

// ClassPlugin::execute: SetDateTime takes the local wall clock written like unix time (as the CLU, Z-12) and sets
// the panel clock to its UTC; the clock counts as synchronised from then on.  Other numbers do nothing.  Pushes nil.
int execute(lua_State *state)
{
  const int number = static_cast<int>(luaL_checkinteger(state, 2));
  if (number == kSetDateTime)
  {
    if (grenton::runtime::apply_local_wall_time(state, luaL_checknumber(state, 3)))
    {
      s_gate.clock_set = true;
    }
  }
  lua_pushnil(state);
  return 1;
}

// ClassPlugin::construct: starts the report poll (1000 ms, first poll on the first tick) and stores the address
// from OBJECT:new(0, ip, …) for the address check (D-06).
void construct(lua_State *state, int slot)
{
  s_gate.active = true;
  clu_objects::clu::init_poll(s_gate.poll);
  clu_objects::clu::note_declared_ip(state, slot);
}

// 100 ms tick: the client and Storage registrations are reported every ClientReportInterval.  Nothing without a
// GATE CLU object.
void tick(lua_State *state)
{
  if (s_gate.active && clu_objects::clu::poll_step(s_gate.poll))
  {
    grenton::runtime::note_client_poll(state);
    grenton::runtime::run_poll_ticks(state);
  }
}

// Reset callback (every script load): the object of the old script is gone.
void reset()
{
  s_gate = {};
}

} // namespace

// Stores the ResetReason value of `cause` for the coming start.
void set_start_cause(StartCause cause)
{
  s_reset_reason = reset_reason_value(cause);
}

// Registers class 0 with the fv578 table, OnInit at its XML address, its tick and its reset.
bool register_clu()
{
  if (!indexes_ready())
  {
    return false;
  }
  const grenton::runtime::ClassPlugin plugin{
      .class_id = 0,
      .name = "GATE",
      .features = gen::kFeatures,
      .feature_count = gen::kFeaturesCount,
      .seed = &seed,
      .read = &read,
      .write_results = &write,
      .execute = &execute,
      .construct = &construct,
      .on_init_event = kOnInit,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_tick(&tick) &&
         grenton::runtime::register_reset(&reset);
}

} // namespace gate_objects

// Purpose: GATE CLU object (class 0 of CLU_GATE_MODBUS fv578, docs/gate-modbus/modbus.md section 2, and of
// CLU_GATE_ALARM fv578, docs/gate-alarm/alarm.md 1.4: the same object without TelnetBusLogLevel and
// ModbusMasterFrameSpace, one implementation over the table registered): live features
// (uptime, clock, firmware, time zone, telnet level, cloud flags, ResetReason), the setters with their checks,
// SetDateTime, OnInit at address 1 and the ClientReportInterval poll of the clients and Storage registrations.
// Indices come from the generated fv578 table by name (D-16).  Features openClu cannot have (A-64): UseCloud and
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
#include "gate_alarm_tables.h"
#include "gate_tables.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace gate_objects
{
namespace
{

namespace modbus_gen = grenton::gen::clu_GATE_MODBUS_ft00000001_fv00000578_ht00000012_hv00000002;
namespace alarm_gen = grenton::gen::clu_GATE_ALARM_ft00000002_fv00000578_ht00000012_hv00000002;

using grenton::gen::XmlEvent;
using grenton::gen::XmlFeature;
using grenton::gen::XmlMethod;
using grenton::runtime::FeatureCell;
using grenton::runtime::HostClock;
using grenton::runtime::LiveKind;
using grenton::runtime::LiveValue;

// One generated fv578 table (GATE MODBUS or GATE ALARM, docs/gate-alarm/alarm.md 1.4).
struct Table
{
  const XmlFeature *features;
  std::size_t feature_count;
  const XmlMethod *methods;
  std::size_t method_count;
  const XmlEvent *events;
  std::size_t event_count;
};

// Looks up the index of feature `name` in `table`; -1 when missing.
int feature(const Table &table, const char *name)
{
  for (std::size_t i = 0; i < table.feature_count; ++i)
  {
    if (std::strcmp(table.features[i].name, name) == 0)
    {
      return table.features[i].index;
    }
  }
  return -1;
}

// Looks up the index of method `name` in `table`; -1 when missing.
int method(const Table &table, const char *name)
{
  for (std::size_t i = 0; i < table.method_count; ++i)
  {
    if (std::strcmp(table.methods[i].name, name) == 0)
    {
      return table.methods[i].index;
    }
  }
  return -1;
}

// Looks up the address of event `name` in `table`; -1 when missing.
int event(const Table &table, const char *name)
{
  for (std::size_t i = 0; i < table.event_count; ++i)
  {
    if (std::strcmp(table.events[i].name, name) == 0)
    {
      return table.events[i].address;
    }
  }
  return -1;
}

// Indices of the elements the plugin serves in one table; -1 for an element the table lacks.
struct Indexes
{
  int uptime = -1;
  int report_interval = -1;
  int primary_dns = -1;
  int secondary_dns = -1;
  int date = -1;
  int time = -1;
  int local_time = -1;
  int time_zone = -1;
  int unix_time = -1;
  int firmware = -1;
  int use_cloud = -1;
  int cloud_connection = -1;
  int ntp_timeout = -1;
  int use_ntp = -1;
  int telnet_level = -1;
  int telnet_bus_level = -1;
  int overload = -1;
  int reset_reason = -1;
  int frame_space = -1;
  int set_date_time = -1;
  int on_init = -1;
};

// Indices of the elements of `table`, looked up by name (D-16).
Indexes indexes_of(const Table &table)
{
  Indexes ix;
  ix.uptime = feature(table, "Uptime");
  ix.report_interval = feature(table, "ClientReportInterval");
  ix.primary_dns = feature(table, "PrimaryDNS");
  ix.secondary_dns = feature(table, "SecondaryDNS");
  ix.date = feature(table, "Date");
  ix.time = feature(table, "Time");
  ix.local_time = feature(table, "LocalTime");
  ix.time_zone = feature(table, "TimeZone");
  ix.unix_time = feature(table, "UnixTime");
  ix.firmware = feature(table, "FirmwareVersion");
  ix.use_cloud = feature(table, "UseCloud");
  ix.cloud_connection = feature(table, "CloudConnection");
  ix.ntp_timeout = feature(table, "NTPTimeout");
  ix.use_ntp = feature(table, "UseNTP");
  ix.telnet_level = feature(table, "TelnetLogLevel");
  ix.telnet_bus_level = feature(table, "TelnetBusLogLevel");
  ix.overload = feature(table, "OverloadDetection");
  ix.reset_reason = feature(table, "ResetReason");
  ix.frame_space = feature(table, "ModbusMasterFrameSpace");
  ix.set_date_time = method(table, "SetDateTime");
  ix.on_init = event(table, "OnInit");
  return ix;
}

const Table kModbusTable{modbus_gen::kFeatures, modbus_gen::kFeaturesCount, modbus_gen::kMethods,
                         modbus_gen::kMethodsCount,  modbus_gen::kEvents,        modbus_gen::kEventsCount};
const Table kAlarmTable{alarm_gen::kFeatures, alarm_gen::kFeaturesCount, alarm_gen::kMethods,
                        alarm_gen::kMethodsCount,  alarm_gen::kEvents,        alarm_gen::kEventsCount};
const Indexes kModbusIndexes = indexes_of(kModbusTable);
const Indexes kAlarmIndexes = indexes_of(kAlarmTable);
// Indices and default firmware text of the registered table (register_clu or register_alarm_clu); grenton task only.
const Indexes *s_ix = &kModbusIndexes;
const char *s_firmware = kFirmwareVersion;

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

// True when every element this plugin serves was found in `ix`; `alarm` accepts the absence of TelnetBusLogLevel
// (24) and ModbusMasterFrameSpace (27), which the GATE ALARM table does not have (docs/gate-alarm/alarm.md 1.4).
bool indexes_ready(const Indexes &ix, bool alarm)
{
  const int all[] = {ix.uptime,    ix.report_interval, ix.primary_dns,   ix.secondary_dns, ix.date,
                     ix.time,      ix.local_time,      ix.time_zone,     ix.unix_time,     ix.firmware,
                     ix.use_cloud, ix.cloud_connection, ix.ntp_timeout,  ix.use_ntp,       ix.telnet_level,
                     ix.overload,  ix.reset_reason,    ix.set_date_time, ix.on_init};
  for (const int index : all)
  {
    if (index < 0)
    {
      return false;
    }
  }
  return alarm || (ix.telnet_bus_level >= 0 && ix.frame_space >= 0);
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
  if (index == s_ix->primary_dns)
  {
    cell.set_text(kPrimaryDnsDefault);
  }
  else if (index == s_ix->secondary_dns)
  {
    cell.set_text(kSecondaryDnsDefault);
  }
  else if (index == s_ix->ntp_timeout)
  {
    cell.number = kNtpTimeoutDefaultMs;
  }
  else if (index == s_ix->use_ntp)
  {
    cell.number = kUseNtpDefault;
  }
}

// Clock features: Date (YYYY-MM-DD), Time (hh:mm:ss), LocalTime (zone wall clock written like unix time, Z-12) and
// UnixTime (UTC).  false for other indices or without any clock.
bool read_clock(int index, const HostClock &clock, LiveValue &out)
{
  if ((index != s_ix->date && index != s_ix->time && index != s_ix->local_time && index != s_ix->unix_time) ||
      (clock.uptime_s == nullptr && clock.epoch == nullptr))
  {
    return false;
  }
  const std::int64_t epoch = clock_now(clock);
  if (index == s_ix->unix_time || index == s_ix->local_time)
  {
    out.kind = LiveKind::Int;
    out.integer =
        index == s_ix->unix_time ? epoch : epoch + clu_objects::clu::zone_offset(static_cast<std::time_t>(epoch));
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
  if (index == s_ix->date)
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
  if (index == s_ix->uptime)
  {
    out.kind = LiveKind::Int;
    out.integer = clock.uptime_s != nullptr ? static_cast<std::int64_t>(clock.uptime_s()) : 0;
  }
  else if (index == s_ix->report_interval)
  {
    out.kind = LiveKind::Int;
    out.integer = s_gate.poll.interval_ms;
  }
  else if (index == s_ix->firmware)
  {
    out.kind = LiveKind::Text;
    const bool given = clock.firmware != nullptr && clock.firmware[0] != '\0';
    std::snprintf(out.text, sizeof out.text, "%s", given ? clock.firmware : s_firmware);
  }
  else if (index == s_ix->time_zone)
  {
    out.kind = LiveKind::Int;
    out.integer = clock.time_zone;
  }
  else if (index == s_ix->use_cloud || index == s_ix->cloud_connection)
  {
    // A-64: no cloud client on openClu.
    out.kind = LiveKind::Bool;
    out.flag = false;
  }
  else if (index == s_ix->telnet_level)
  {
    out.kind = LiveKind::Int;
    out.integer = clock.telnet_level;
  }
  else if (index == s_ix->use_ntp)
  {
    out.kind = LiveKind::Bool;
    out.flag = s_gate.use_ntp;
  }
  else if (index == s_ix->reset_reason)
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

// Setters with a check: ClientReportInterval, TimeZone (into openClu's settings like the CLU), TelnetLogLevel,
// TelnetBusLogLevel and ModbusMasterFrameSpace take values of their XML range and change nothing otherwise (Z-550);
// UseNTP is stored and drives the clock; UseCloud is accepted and stays off (A-64).  Each pushes nil.  -1 for
// the indices the host writes (DNS, NTPTimeout, OverloadDetection).
int write(lua_State *state, int index)
{
  const int slot = grenton::runtime::self_slot(state);
  if (index == s_ix->report_interval)
  {
    const double ms = static_cast<double>(luaL_checknumber(state, 3));
    if (report_interval_accepts(ms))
    {
      s_gate.poll.interval_ms = static_cast<std::uint32_t>(ms);
      s_gate.poll.countdown_ms = s_gate.poll.interval_ms;
    }
  }
  else if (index == s_ix->time_zone)
  {
    const lua_Integer zone = luaL_checkinteger(state, 3);
    if (time_zone_accepts(static_cast<std::int64_t>(zone)))
    {
      grenton::runtime::store_time_config(state, nullptr, static_cast<std::int64_t>(zone));
    }
  }
  else if (index == s_ix->telnet_level || index == s_ix->telnet_bus_level || index == s_ix->frame_space)
  {
    const auto value = static_cast<std::int64_t>(luaL_checkinteger(state, 3));
    if (index == s_ix->telnet_level && log_level_accepts(value))
    {
      grenton::runtime::set_telnet_level(state, static_cast<std::int8_t>(value));
    }
    else if ((index == s_ix->telnet_bus_level && log_level_accepts(value)) ||
             (index == s_ix->frame_space && frame_space_accepts(value)))
    {
      grenton::runtime::write_int_feature(state, slot, index, value);
    }
  }
  else if (index == s_ix->use_ntp)
  {
    s_gate.use_ntp = lua_flag(state);
  }
  else if (index == s_ix->use_cloud)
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
// openClu's clock to its UTC; the clock counts as synchronised from then on.  Other numbers do nothing.  Pushes nil.
int execute(lua_State *state)
{
  const int number = static_cast<int>(luaL_checkinteger(state, 2));
  if (number == s_ix->set_date_time)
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

// Registers class 0 with `features` and the indices `ix` (default firmware text `firmware`), OnInit at its XML
// address, its tick and its reset.  false when an element is missing or the catalogue refused it.
bool register_table(const XmlFeature *features, std::size_t feature_count, const Indexes &ix, bool alarm,
                    const char *firmware)
{
  if (!indexes_ready(ix, alarm))
  {
    return false;
  }
  s_ix = &ix;
  s_firmware = firmware;
  const grenton::runtime::ClassPlugin plugin{
      .class_id = 0,
      .name = "GATE",
      .features = features,
      .feature_count = feature_count,
      .seed = &seed,
      .read = &read,
      .write_results = &write,
      .execute = &execute,
      .construct = &construct,
      .on_init_event = ix.on_init,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_tick(&tick) &&
         grenton::runtime::register_reset(&reset);
}

} // namespace

// Stores the ResetReason value of `cause` for the coming start.
void set_start_cause(StartCause cause)
{
  s_reset_reason = reset_reason_value(cause);
}

// Registers class 0 with the GATE MODBUS fv578 table.
bool register_clu()
{
  return register_table(modbus_gen::kFeatures, modbus_gen::kFeaturesCount, kModbusIndexes, false, kFirmwareVersion);
}

// Registers class 0 with the GATE ALARM fv578 table (no TelnetBusLogLevel, no ModbusMasterFrameSpace).
bool register_alarm_clu()
{
  return register_table(alarm_gen::kFeatures, alarm_gen::kFeaturesCount, kAlarmIndexes, true, kAlarmFirmwareVersion);
}

} // namespace gate_objects

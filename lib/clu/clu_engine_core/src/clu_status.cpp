// Computed reads of the CLU object features (clu_status.h): status, model, text and clock features.  Moved from the
// Lua CLU object (clu_objects clu.cpp) so both engines answer the same values.

#include "clu_status.h"

#include <cstdio>
#include <ctime>

namespace grenton::runtime::clu_object
{
namespace
{

using namespace clu_objects::clu;

// True for the feature indices computed from the clock: 5 Date, 6 Time, 7-12 calendar fields, 13 LocalTime.
bool clock_index(int index)
{
  return index >= 5 && index <= 13;
}

// Stores a text read.
void put_text(StatusValue &out, const char *text)
{
  out.kind = StatusKind::Text;
  std::snprintf(out.text, sizeof out.text, "%s", text != nullptr ? text : "");
}

// Text and flag status features: firmware (17), NTPServer, TimeZone and the cloud flag (19).  Returns true when
// `index` was answered in `out`.
bool read_text_status(int index, const StatusInput &in, StatusValue &out)
{
  if (index == kFirmwareIndex)
  {
    put_text(out, in.firmware != nullptr && in.firmware[0] != '\0' ? in.firmware : kFirmwareFallback);
    return true;
  }
  if (index == kNtpServerIndex)
  {
    put_text(out, in.ntp_server);
    return true;
  }
  if (index == kTimeZoneIndex)
  {
    out.kind = StatusKind::Int;
    out.integer = in.time_zone;
    return true;
  }
  if (index == kCloudConnectionIndex)
  {
    out.kind = StatusKind::Bool;
    out.flag = false; // no cloud client; CLU220000001 also reported false
    return true;
  }
  return false;
}

// Hidden and model features: DiscoveryMode (14, false without Z-Wave inclusion, N:112144), the poll interval (15) and
// alive time (16) as Lua numbers like lua_pushnumber of the CLU (img:0x9712a, img:0x9718e), the bus voltage AnalogIn
// (27-30, dump:273700-273842), MeasurementKey (34: the key, nil when empty, FUN_00096ada N:111741) and
// LastMeasurementSendTime (35: nil, nothing was ever sent, N:111767).  Returns true when `index` was answered.
bool read_model_value(const Model &model, int index, StatusValue &out)
{
  const Read read = read_model(model, index);
  switch (read.kind)
  {
  case ReadKind::Bool:
    out.kind = StatusKind::Bool;
    out.flag = read.flag;
    return true;
  case ReadKind::Number:
    out.kind = StatusKind::Number;
    out.number = read.number;
    return true;
  case ReadKind::Text:
    put_text(out, read.text);
    return true;
  case ReadKind::Nil:
    out.kind = StatusKind::Nil;
    return true;
  default:
    return false;
  }
}

// Status features with a live value: uptime (0), IsLocalPower (3), TelnetLogLevel (31/32), State (2) when not OK, the
// model features and the text features.  Returns true when `index` was answered in `out`.
bool read_live(const Model &model, int index, const StatusInput &in, StatusValue &out)
{
  if (index == kUptimeIndex)
  {
    out.kind = StatusKind::Int;
    out.integer = in.has_uptime ? static_cast<std::int64_t>(in.uptime_s) : 0;
    return true;
  }
  // IsLocalPower: CLU firmware always pushes true (dump:274283, lLocalCluClass_IsLocalPower get branch).
  if (index == kIsLocalPowerIndex)
  {
    out.kind = StatusKind::Bool;
    out.flag = true;
    return true;
  }
  // lLocalCluClass_TelnetLogLevel (CLU 5.13.02); 32 is lLocalCluClass_TelnetLogLevelDev, the entry after it in
  // lLocalCluClass_Properties (dump:33048), not in the OM interface XML.
  if (index == kTelnetLogLevelIndex || index == kTelnetLogLevelDevIndex)
  {
    out.kind = StatusKind::Int;
    out.integer = index == kTelnetLogLevelIndex ? in.telnet_level : in.telnet_dev_level;
    return true;
  }
  // State: number of the highest status bit (img:0x96d9a); 1 (OK) stays in the cell.
  if (index == kStateIndex)
  {
    const StateFlags flags{.telnet_debug = in.telnet_level != 0 || in.telnet_dev_level != 0,
                           .emergency = in.emergency,
                           .panic = in.panic,
                           .module_missing = in.module_missing};
    const int state = state_value(flags);
    if (state == 1)
    {
      return false;
    }
    out.kind = StatusKind::Int;
    out.integer = state;
    return true;
  }
  return read_model_value(model, index, out) || read_text_status(index, in, out);
}

// Calendar number of clock feature `index` (7 day, 8 month, 9 year, 10 weekday, 11 hour, 12 minute) from `local`.
int calendar_field(int index, const std::tm &local)
{
  switch (index)
  {
  case 7:
    return local.tm_mday;
  case 8:
    return local.tm_mon + 1;
  case 9:
    return local.tm_year + 1900;
  case 10:
    return local.tm_wday;
  case 11:
    return local.tm_hour;
  default:
    return local.tm_min;
  }
}

// Clock features 5..13 from the emulated CLU clock (1970 + uptime before the first CLU NTP point, the system time
// after it; the CLU formats its RTC whether it was set or not, never nil: N:111936-112170): LocalTime (13) as the zone
// wall-clock written like unix time, date (5) and time (6) as text, the other ones as numbers.  Nil only when the
// local time conversion fails; Absent without any clock.
void read_clock(int index, const StatusInput &in, StatusValue &out)
{
  if (!in.has_uptime && !in.has_epoch)
  {
    return;
  }
  const std::int64_t epoch = clu_clock_now(in.clock_synced, in.has_epoch ? in.epoch : 0,
                                           in.has_uptime ? in.uptime_s : 0);
  if (index == 13)
  {
    // LocalTime of the CLU (get_local_timestamp) is UTC minus the POSIX offset, i.e. the zone wall-clock written
    // like unix time.  zone_offset has the opposite sign of POSIX, so it is added (Z-12).
    out.kind = StatusKind::Int;
    out.integer = epoch + zone_offset(static_cast<std::time_t>(epoch));
    return;
  }
  const std::time_t when = static_cast<std::time_t>(epoch);
  std::tm local{};
  if (localtime_r(&when, &local) == nullptr)
  {
    out.kind = StatusKind::Nil;
    return;
  }
  if (index == 5)
  {
    out.kind = StatusKind::Text;
    std::snprintf(out.text, sizeof out.text, "%04d-%02d-%02d", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
    return;
  }
  if (index == 6)
  {
    out.kind = StatusKind::Text;
    std::snprintf(out.text, sizeof out.text, "%02d:%02d:%02d", local.tm_hour, local.tm_min, local.tm_sec);
    return;
  }
  out.kind = StatusKind::Int;
  out.integer = calendar_field(index, local);
}

} // namespace

// The live and model features first, then the clock features; anything else stays Absent.
void read_status(const Model &model, int index, const StatusInput &in, StatusValue &out)
{
  out = StatusValue{};
  if (read_live(model, index, in, out))
  {
    return;
  }
  if (clock_index(index))
  {
    read_clock(index, in, out);
  }
}

} // namespace grenton::runtime::clu_object

#pragma once

// Lua-free reads of the CLU object (class 0) features that the CLU computes instead of keeping in a cell, shared by
// the Lua engine (clu_objects clu.cpp) and the static engine (src/grenton/lite/): uptime (0), State (2) from the
// status flags, IsLocalPower (3), the clock features (5-13) of the emulated CLU clock, FirmwareVersion (17),
// CloudConnection (19), NTPServer (22), TimeZone (23), the telnet levels (31, 32) and the model features of
// clu_object.h.  The engine passes what it knows of openClu in StatusInput; Log (1) needs the engine's file store
// and stays with the engine.  Plain functions, no state; the grenton task calls them.

#include "clu_object.h"
#include "clu_version.h"

#include <cstddef>
#include <cstdint>

namespace grenton::runtime::clu_object
{

// l_local_clu_is_ready (dump 273402-273420, asm 0x97de2/0x97dee): in emergency mode the CLU takes req: only once
// tickstamp_is_timeout(emergency start, 3000) holds – strictly more than 3000 ms (asm 0x3deac) since
// l_local_clu_emergency stamped the start (dump 275920-275932), whatever OnInit did; otherwise clu_ctx.is_ready.
constexpr std::uint32_t kEmergencyReadyMs = 3000;

// True when the CLU takes a req: now: in emergency mode once more than kEmergencyReadyMs passed since
// `emergency_start_ms` (wrap-safe), otherwise `is_ready` (ONINIT_CFM).
inline bool clu_is_ready(bool emergency, std::uint32_t now_ms, std::uint32_t emergency_start_ms, bool is_ready)
{
  return emergency ? static_cast<std::uint32_t>(now_ms - emergency_start_ms) > kEmergencyReadyMs : is_ready;
}

// Feature indices served here besides the model ones (lLocalCluClass_Properties, 5.15.24 table img:0x21348).
constexpr int kUptimeIndex = 0;
constexpr int kLogIndex = 1;
constexpr int kIsLocalPowerIndex = 3;
constexpr int kFirmwareIndex = 17;
constexpr int kCloudConnectionIndex = 19;
constexpr int kNtpServerIndex = 22;
constexpr int kTimeZoneIndex = 23;
constexpr int kTelnetLogLevelIndex = 31;
// TelnetLogLevelDev: index 32 of lLocalCluClass_Properties in CLU 5.13.02 (dump:33048).
constexpr int kTelnetLogLevelDevIndex = 32;
// The CLU rejects an NTPServer of 100 characters or more: buffer of 100 bytes (5.15.24 N:111648 `99 < strlen`,
// 5.13.02 dump:273600-273620); a status read holds the whole text.
constexpr std::size_t kNtpServerMax = 99;
constexpr std::size_t kStatusTextCap = kNtpServerMax + 1;
// FirmwareVersion when the engine has no text (the version of the CLU openClu follows).
constexpr const char *kFirmwareFallback = grenton::clu_version::kFirmware;

// What the engine knows for the status features.
struct StatusInput
{
  const char *firmware = nullptr;
  // openClu's uptime in seconds and unix time of openClu's clock (0 while not synchronised); a missing source counts as
  // no clock.
  bool has_uptime = false;
  std::uint32_t uptime_s = 0;
  bool has_epoch = false;
  std::int64_t epoch = 0;
  // The emulated CLU clock took the system time at an NTP point of the CLU timer (clu_timer.h).
  bool clock_synced = false;
  // CLU features 22 and 23: the current openClu settings (D-23).
  const char *ntp_server = "";
  std::uint32_t time_zone = 0;
  std::int8_t telnet_level = 0;
  std::int8_t telnet_dev_level = 0;
  // Status flags of State (clu_model.h StateFlags).
  bool emergency = false;
  bool panic = false;
  bool module_missing = false;
};

// Kind of a status read; Absent = not computed here (the engine reads its feature cell, or Log).
enum class StatusKind : std::uint8_t
{
  Absent = 0,
  Nil,
  Int,
  Number,
  Bool,
  Text,
};

// One status read.
struct StatusValue
{
  StatusKind kind = StatusKind::Absent;
  std::int64_t integer = 0;
  double number = 0;
  bool flag = false;
  char text[kStatusTextCap] = {};
};

// Reads feature `index` of the CLU object with `model` and `in` into `out` (Absent for a cell feature, for Log and
// for State while the system is OK: the cell keeps its seed 1).
void read_status(const Model &model, int index, const StatusInput &in, StatusValue &out);

} // namespace grenton::runtime::clu_object

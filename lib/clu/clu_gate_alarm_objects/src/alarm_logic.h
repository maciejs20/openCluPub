#pragma once

// Purpose: pure decisions of the GATE ALARM objects without Lua (docs/gate-alarm/alarm.md 2, 4.2, 5): the accepted
// setter values (XML ranges of object_satel_*_v1.xml and object_jablotron_*_v1.xml), the effective code of a command,
// the events of a Value change and of the hub link.  What the gateway does with a value outside a range is not
// stated; openClu then changes nothing (as the GATE CLU object, Z-550).  No state; any thread.

#include <cstdint>

#include "value_events.h"

namespace gate_alarm_objects
{

// XML defaults of the Satel object (object_satel_v1.xml).
inline constexpr const char *kSatelIpDefault = "0.0.0.0";
inline constexpr std::int64_t kSatelPortDefault = 7094;
inline constexpr const char *kSatelAdminDefault = "1111";
inline constexpr std::int64_t kSatelUpdateDefault = 1000;
inline constexpr std::int64_t kSatelEncryptionDefault = 0;
inline constexpr const char *kSatelKeyDefault = "satel";
// UserPassword default of SatelZone and SatelOutput: "use the Satel AdminPassword" (docs/gate-alarm/alarm.md 4.2).
inline constexpr const char *kUseAdminCode = "_";
// XML defaults of the Jablotron stubs (object_jablotron_*_v1.xml).
inline constexpr const char *kJablotronAdminDefault = "1*1234";
inline constexpr std::int64_t kJablotronUpdateDefault = 1000;
inline constexpr const char *kJablotronAccessDefault = "*";

// Nr ranges of the XML: SatelZone 1-32, SatelInput / SatelOutput 1-256, JablotronSection 1-15, JablotronOutput 1-128,
// JablotronDevice 1-230.
inline constexpr std::int64_t kSatelZoneNrMax = 32;
inline constexpr std::int64_t kSatelIoNrMax = 256;
inline constexpr std::int64_t kJablotronSectionNrMax = 15;
inline constexpr std::int64_t kJablotronOutputNrMax = 128;
inline constexpr std::int64_t kJablotronDeviceNrMax = 230;

// True for a Satel Port 1-65535.
bool satel_port_accepts(std::int64_t port);
// True for a Satel UpdateTime 1000-20000 ms.
bool satel_update_accepts(std::int64_t ms);
// True for EncryptionEnabled 0 or 1.
bool encryption_accepts(std::int64_t flag);
// True for a Nr 1..`max`.
bool nr_accepts(std::int64_t nr, std::int64_t max);
// True for a SatelOutput UserPassword: "_" or 1-5 decimal digits (0-99999).
bool output_password_accepts(const char *text);
// True for a Jablotron UpdatePeriod 500-25000 ms.
bool jablotron_update_accepts(std::int64_t ms);

// Effective code of a command: `user`, or `admin` when `user` is "_" (docs/gate-alarm/alarm.md 4.2).
const char *effective_code(const char *user, const char *admin);

// Event numbers of SatelZone, SatelInput and SatelOutput (OnChange; OnArm / OnSwitchOn; OnDisarm / OnSwitchOff).
inline constexpr std::uint8_t kOnChange = 0;
inline constexpr std::uint8_t kOnRise = 1;
inline constexpr std::uint8_t kOnFall = 2;

// Events of a Value change from `prev` to `next` (1, 0 or -1): OnChange on every change, then OnArm / OnSwitchOn only
// on 0 -> 1 and OnDisarm / OnSwitchOff only on 1 -> 0 (docs/gate-alarm/alarm.md 5.1, 5.2).
grenton::value_events::Plan value_change(std::int8_t prev, std::int8_t next);

// Event numbers of the Satel object.
inline constexpr std::uint8_t kOnConnected = 0;
inline constexpr std::uint8_t kOnDisconnected = 1;
inline constexpr std::uint8_t kOnError = 2;

// What the Satel object saw of the hub link at its last tick; the start state is State 0 and no change counted.
struct LinkSeen
{
  std::int8_t state = 0;
  std::uint32_t state_seq = 0;
  std::uint32_t error_seq = 0;
};

// Events of one Satel tick: OnConnected on State 0 -> 1, OnDisconnected on 1 -> 0 (checked when `state_seq` moved),
// OnError when `error_seq` moved and `error` is not 0 (docs/gate-alarm/alarm.md 5.3); updates `seen`.
grenton::value_events::Plan link_change(LinkSeen &seen, std::int8_t state, std::uint32_t state_seq, std::uint8_t error,
                                        std::uint32_t error_seq);

} // namespace gate_alarm_objects

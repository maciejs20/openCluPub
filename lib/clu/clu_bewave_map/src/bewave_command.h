// GATE ALARM commands (docs/gate-alarm/alarm.md 4.1, 4.2, 2.5, D1): the checks a Lua command passes before it is
// queued, the exact payloads verified on the hub and the command topic. Codes are compared as text and never
// logged. Pure functions, no state, any task.
//
// Check order (ours; the spec fixes the checks, not their order): scene SwitchOff (sends nothing, no error) →
// switch off (5) → no local code (1) → effective code differs from the local code (1) → State 0 (dropped, 4) →
// target without source (6) → queue full (5).
#pragma once

#include "bewave_link.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace bewave_map
{

// Lua command.
enum class Action : std::uint8_t
{
  Arm,
  Disarm,
  SwitchOn,
  SwitchOff,
};

// What a command addresses: zone Nr, device id or scene Nr.
enum class TargetKind : std::uint8_t
{
  Zone,
  Output,
  Scene,
};

// Command switches (alarm.md 7.2 gate_alarm_arm/disarm/outputs/scenes).
struct Switches
{
  bool arm = false;
  bool disarm = false;
  bool outputs = false;
  bool scenes = false;
};

// Inputs of one check.
struct CheckInput
{
  Action action = Action::Arm;
  TargetKind kind = TargetKind::Zone;
  Switches switches;
  std::string_view local_code;     // gate_alarm_code; empty = none
  std::string_view user_password;  // UserPassword of the object
  std::string_view admin_password; // AdminPassword of the Satel object (used when UserPassword is "_")
  bool connected = false;          // State 1 (implies the confirmed hub)
  bool has_source = false;         // target has a source (present, in range, numbered, publishable name)
  bool queue_full = false;         // the queue would refuse it
};

// Result of check.
enum class CommandResult : std::uint8_t
{
  Accepted,
  Ignored,      // scene SwitchOff: nothing sent, no error
  SwitchOff,    // 5
  NoLocalCode,  // 1
  CodeMismatch, // 1
  Dropped,      // 4
  NoSource,     // 6
  QueueFull,    // 5
};

// UserPassword value that means "use the AdminPassword" (alarm.md 4.2).
inline constexpr std::string_view kUseAdminPassword = "_";

// Runs the checks in the order of the file header.
CommandResult check(const CheckInput &in);

// LastError a result sets; None for Accepted and Ignored.
LinkError error_of(CommandResult r);

// Exact payload of an action on a target kind (`{"on_off":1}`, `{"on_off":0}`, `{"action":"ARM"}`,
// `{"action":"DISARM"}`, `{"action":"START"}`); nullptr for a combination that sends nothing.
const char *payload(Action a, TargetKind k);

// Command topic of a target below `sub_prefix` (device by id, zone and scene by current full name); false when it
// does not fit `cap`.
bool target_topic(TargetKind k, std::string_view sub_prefix, std::uint16_t id, std::string_view name, char *out,
                  std::size_t cap);

} // namespace bewave_map

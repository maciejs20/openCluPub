#pragma once

// Purpose: the alarm port of the GATE ALARM objects (docs/gate-alarm/alarm.md 2, 4.1, 5): the state the firmware
// takes from the alarm hub (connection, last error, values by Nr) and the command path to it, injected as function
// pointers so the classes in this library run without MQTT in a native test.  The firmware maps Target, Action and
// CommandResult to its own transport; this library does not depend on it.
// Threads: set_alarm_port() and every port_* function from the grenton task (or a native test) only.

#include <cstdint>

namespace gate_alarm_objects
{

// Object kind a command goes to.
enum class Target : std::uint8_t
{
  Zone,   // SatelZone (an arming profile)
  Output, // SatelOutput (a device output or a scene)
};

// What a command asks for.
enum class Action : std::uint8_t
{
  Arm,
  Disarm,
  SwitchOn,
  SwitchOff,
};

// Answer of the port to a command: queued for sending, or refused (nothing is sent).
enum class CommandResult : std::uint8_t
{
  Queued,
  Refused,
};

// Port functions; a null pointer reads as "no port" for that element.  state: 0 down, 1 up; last_error: LastError
// code (docs/gate-alarm/alarm.md 5.3); state_seq / error_seq grow on every change of state / last_error; *_value(nr):
// 1, 0 or -1 (unknown); command(target, nr, action, code): never blocks, `code` is the effective code of the object.
struct AlarmPort
{
  std::int8_t (*state)() = nullptr;
  std::uint8_t (*last_error)() = nullptr;
  std::uint32_t (*state_seq)() = nullptr;
  std::uint32_t (*error_seq)() = nullptr;
  std::int8_t (*zone_value)(std::uint16_t nr) = nullptr;
  std::int8_t (*input_value)(std::uint16_t nr) = nullptr;
  std::int8_t (*output_value)(std::uint16_t nr) = nullptr;
  CommandResult (*command)(Target target, std::uint16_t nr, Action action, const char *code) = nullptr;
};

// LastError without a port: MQTT not available (docs/gate-alarm/alarm.md 5.3, code 2).
inline constexpr std::uint8_t kNoPortError = 2;
// Value of an element whose state is unknown (no port, no connection, no source).
inline constexpr std::int8_t kUnknownValue = -1;

// Installs the port (a copy); a default-constructed AlarmPort removes it.
void set_alarm_port(const AlarmPort &port);

// State of the hub link: the port's answer, 0 without a port.
std::int8_t port_state();
// LastError: the port's answer, kNoPortError without a port.
std::uint8_t port_last_error();
// Change counters of state and last_error; 0 without a port.
std::uint32_t port_state_seq();
std::uint32_t port_error_seq();
// Value of the zone, input or output `nr`; kUnknownValue without a port.
std::int8_t port_zone_value(std::uint16_t nr);
std::int8_t port_input_value(std::uint16_t nr);
std::int8_t port_output_value(std::uint16_t nr);
// Passes a command to the port; Refused (nothing sent) without a port.
CommandResult port_command(Target target, std::uint16_t nr, Action action, const char *code);

} // namespace gate_alarm_objects

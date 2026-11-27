// Purpose: the installed alarm port of the GATE ALARM objects and its defaults without a port (alarm_port.h,
// docs/gate-alarm/alarm.md 5.3).  Grenton task only.

#include "alarm_port.h"

namespace gate_alarm_objects
{
namespace
{

// The installed port (a copy); written by set_alarm_port(), read by the port_* functions, both on the grenton task.
AlarmPort s_port;

} // namespace

// Stores a copy of `port`.
void set_alarm_port(const AlarmPort &port)
{
  s_port = port;
}

// Hub link state from the port, 0 without one.
std::int8_t port_state()
{
  return s_port.state != nullptr ? s_port.state() : 0;
}

// LastError from the port, kNoPortError without one.
std::uint8_t port_last_error()
{
  return s_port.last_error != nullptr ? s_port.last_error() : kNoPortError;
}

// State change counter from the port, 0 without one.
std::uint32_t port_state_seq()
{
  return s_port.state_seq != nullptr ? s_port.state_seq() : 0;
}

// LastError change counter from the port, 0 without one.
std::uint32_t port_error_seq()
{
  return s_port.error_seq != nullptr ? s_port.error_seq() : 0;
}

// Zone value from the port, kUnknownValue without one.
std::int8_t port_zone_value(std::uint16_t nr)
{
  return s_port.zone_value != nullptr ? s_port.zone_value(nr) : kUnknownValue;
}

// Input value from the port, kUnknownValue without one.
std::int8_t port_input_value(std::uint16_t nr)
{
  return s_port.input_value != nullptr ? s_port.input_value(nr) : kUnknownValue;
}

// Output value from the port, kUnknownValue without one.
std::int8_t port_output_value(std::uint16_t nr)
{
  return s_port.output_value != nullptr ? s_port.output_value(nr) : kUnknownValue;
}

// Command through the port; Refused without one (nothing published).
CommandResult port_command(Target target, std::uint16_t nr, Action action, const char *code)
{
  return s_port.command != nullptr ? s_port.command(target, nr, action, code) : CommandResult::Refused;
}

} // namespace gate_alarm_objects

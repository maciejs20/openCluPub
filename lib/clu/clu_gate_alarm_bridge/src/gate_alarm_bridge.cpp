// Implementation of the GATE ALARM alarm port over the beWave mapper (gate_alarm_bridge.h).
#include "gate_alarm_bridge.h"

#include <string_view>

namespace gate_alarm_bridge
{
namespace
{

// The installed mapper; written by install(), read by the port functions, both on the grenton task.
bewave_map::Mapper *s_mapper = nullptr;

// Port: State of the hub link.
std::int8_t port_state()
{
  return static_cast<std::int8_t>(s_mapper->link().state());
}

// Port: LastError code.
std::uint8_t port_last_error()
{
  return static_cast<std::uint8_t>(s_mapper->link().last_error());
}

// Port: State change counter.
std::uint32_t port_state_seq()
{
  return s_mapper->link().state_seq();
}

// Port: LastError change counter.
std::uint32_t port_error_seq()
{
  return s_mapper->link().error_seq();
}

// Port: SatelZone Value.
std::int8_t port_zone(std::uint16_t nr)
{
  return s_mapper->zone_value(nr);
}

// Port: SatelInput Value.
std::int8_t port_input(std::uint16_t nr)
{
  return s_mapper->input_value(nr);
}

// Port: SatelOutput Value (device output or scene).
std::int8_t port_output(std::uint16_t nr)
{
  return s_mapper->output_value(nr);
}

// Port: a command with the effective code of the object (UserPassword, or AdminPassword for "_", resolved by the
// object), so the mapper gets no separate admin password.  The target kind follows from the action.
gate_alarm_objects::CommandResult port_command(gate_alarm_objects::Target, std::uint16_t nr,
                                               gate_alarm_objects::Action action, const char *code)
{
  const std::string_view c = code != nullptr ? std::string_view(code) : std::string_view();
  return port_result(s_mapper->command(mapper_action(action), nr, c, std::string_view()));
}

} // namespace

// Installs every port function, or the empty port.
void install(bewave_map::Mapper *m)
{
  s_mapper = m;
  gate_alarm_objects::AlarmPort p;
  if (m != nullptr)
  {
    p.state = &port_state;
    p.last_error = &port_last_error;
    p.state_seq = &port_state_seq;
    p.error_seq = &port_error_seq;
    p.zone_value = &port_zone;
    p.input_value = &port_input;
    p.output_value = &port_output;
    p.command = &port_command;
  }
  gate_alarm_objects::set_alarm_port(p);
}

// Ignored sends nothing but is not an error for the object.
gate_alarm_objects::CommandResult port_result(bewave_map::CommandResult r)
{
  return r == bewave_map::CommandResult::Accepted || r == bewave_map::CommandResult::Ignored
             ? gate_alarm_objects::CommandResult::Queued
             : gate_alarm_objects::CommandResult::Refused;
}

// One case per action, so a reordered enum cannot map silently.
bewave_map::Action mapper_action(gate_alarm_objects::Action a)
{
  switch (a)
  {
  case gate_alarm_objects::Action::Arm:
    return bewave_map::Action::Arm;
  case gate_alarm_objects::Action::Disarm:
    return bewave_map::Action::Disarm;
  case gate_alarm_objects::Action::SwitchOn:
    return bewave_map::Action::SwitchOn;
  case gate_alarm_objects::Action::SwitchOff:
    break;
  }
  return bewave_map::Action::SwitchOff;
}

} // namespace gate_alarm_bridge

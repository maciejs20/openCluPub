#pragma once

// Fake alarm port of the GATE ALARM object tests (native tests only, lib/clu/clu_gate_alarm_objects alarm_port.h): the
// test sets the hub state, last error, change counters and values by Nr, and reads back the last command.
// Single-threaded tests.

#include "alarm_port.h"

#include <cstdint>
#include <cstdio>

namespace test_support
{

// State of the fake hub and the record of the last command.
struct FakeAlarm
{
  std::int8_t state = 0;
  std::uint8_t last_error = 0;
  std::uint32_t state_seq = 0;
  std::uint32_t error_seq = 0;
  std::int8_t zones[33] = {};
  std::int8_t inputs[257] = {};
  std::int8_t outputs[257] = {};
  int commands = 0;
  gate_alarm_objects::Target target = gate_alarm_objects::Target::Zone;
  std::uint16_t nr = 0;
  gate_alarm_objects::Action action = gate_alarm_objects::Action::Arm;
  char code[48] = {};
};

// The one fake hub of a test executable.
inline FakeAlarm &fake_alarm()
{
  static FakeAlarm alarm;
  return alarm;
}

// Resets the fake hub: State 0, LastError 0, every value -1, no command.
inline void fake_alarm_reset()
{
  FakeAlarm &a = fake_alarm();
  a = FakeAlarm{};
  for (auto &v : a.zones)
  {
    v = -1;
  }
  for (auto &v : a.inputs)
  {
    v = -1;
  }
  for (auto &v : a.outputs)
  {
    v = -1;
  }
}

// Port functions over fake_alarm().
inline std::int8_t fake_state()
{
  return fake_alarm().state;
}
// LastError of the fake hub.
inline std::uint8_t fake_last_error()
{
  return fake_alarm().last_error;
}
// State change counter of the fake hub.
inline std::uint32_t fake_state_seq()
{
  return fake_alarm().state_seq;
}
// LastError change counter of the fake hub.
inline std::uint32_t fake_error_seq()
{
  return fake_alarm().error_seq;
}
// Zone value of the fake hub (-1 outside 0-32).
inline std::int8_t fake_zone(std::uint16_t nr)
{
  return nr < 33 ? fake_alarm().zones[nr] : -1;
}
// Input value of the fake hub (-1 outside 0-256).
inline std::int8_t fake_input(std::uint16_t nr)
{
  return nr < 257 ? fake_alarm().inputs[nr] : -1;
}
// Output value of the fake hub (-1 outside 0-256).
inline std::int8_t fake_output(std::uint16_t nr)
{
  return nr < 257 ? fake_alarm().outputs[nr] : -1;
}
// Records the command and queues it.
inline gate_alarm_objects::CommandResult fake_command(gate_alarm_objects::Target target, std::uint16_t nr,
                                                      gate_alarm_objects::Action action, const char *code)
{
  FakeAlarm &a = fake_alarm();
  a.commands += 1;
  a.target = target;
  a.nr = nr;
  a.action = action;
  std::snprintf(a.code, sizeof a.code, "%s", code);
  return gate_alarm_objects::CommandResult::Queued;
}

// Installs the fake port.
inline void install_fake_alarm_port()
{
  gate_alarm_objects::AlarmPort port;
  port.state = &fake_state;
  port.last_error = &fake_last_error;
  port.state_seq = &fake_state_seq;
  port.error_seq = &fake_error_seq;
  port.zone_value = &fake_zone;
  port.input_value = &fake_input;
  port.output_value = &fake_output;
  port.command = &fake_command;
  gate_alarm_objects::set_alarm_port(port);
}

} // namespace test_support

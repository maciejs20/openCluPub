// Implementation of the GATE ALARM command checks and encoding (bewave_command.h).
#include "bewave_command.h"

#include "bewave_topic.h"

namespace bewave_map
{
namespace
{

// True when the switch of the action and target is on; scenes need both scenes and outputs (alarm.md 2.5).
bool switch_on(Action a, TargetKind k, const Switches &s)
{
  switch (a)
  {
  case Action::Arm:
    return s.arm;
  case Action::Disarm:
    return s.disarm;
  default:
    return k == TargetKind::Scene ? (s.scenes && s.outputs) : s.outputs;
  }
}

// Code step of the checks (alarm.md 4.2): no local code or effective code differs → 1.
CommandResult code_check(const CheckInput &in)
{
  if (in.local_code.empty())
  {
    return CommandResult::NoLocalCode;
  }
  const std::string_view effective = in.user_password == kUseAdminPassword ? in.admin_password : in.user_password;
  return effective == in.local_code ? CommandResult::Accepted : CommandResult::CodeMismatch;
}

// Delivery step of the checks: State 0, no source, queue full.
CommandResult delivery_check(const CheckInput &in)
{
  if (!in.connected)
  {
    return CommandResult::Dropped;
  }
  if (!in.has_source)
  {
    return CommandResult::NoSource;
  }
  return in.queue_full ? CommandResult::QueueFull : CommandResult::Accepted;
}

} // namespace

// Checks in the documented order.
CommandResult check(const CheckInput &in)
{
  if (in.kind == TargetKind::Scene && in.action == Action::SwitchOff)
  {
    return CommandResult::Ignored;
  }
  if (!switch_on(in.action, in.kind, in.switches))
  {
    return CommandResult::SwitchOff;
  }
  const CommandResult code = code_check(in);
  if (code != CommandResult::Accepted)
  {
    return code;
  }
  return delivery_check(in);
}

// Result → LastError (alarm.md 5.3).
LinkError error_of(CommandResult r)
{
  switch (r)
  {
  case CommandResult::SwitchOff:
  case CommandResult::QueueFull:
    return LinkError::Refused;
  case CommandResult::NoLocalCode:
  case CommandResult::CodeMismatch:
    return LinkError::Code;
  case CommandResult::Dropped:
    return LinkError::Dropped;
  case CommandResult::NoSource:
    return LinkError::NoSource;
  default:
    return LinkError::None;
  }
}

// Payloads verified in [BW] (alarm.md 4.1).
const char *payload(Action a, TargetKind k)
{
  if (k == TargetKind::Zone)
  {
    if (a == Action::Arm)
    {
      return "{\"action\":\"ARM\"}";
    }
    return a == Action::Disarm ? "{\"action\":\"DISARM\"}" : nullptr;
  }
  if (k == TargetKind::Scene)
  {
    return a == Action::SwitchOn ? "{\"action\":\"START\"}" : nullptr;
  }
  if (a == Action::SwitchOn)
  {
    return "{\"on_off\":1}";
  }
  return a == Action::SwitchOff ? "{\"on_off\":0}" : nullptr;
}

// Maps the target kind to the topic kind of bewave_topic.
bool target_topic(TargetKind k, std::string_view sub_prefix, std::uint16_t id, std::string_view name, char *out,
                  std::size_t cap)
{
  const TopicKind tk = k == TargetKind::Zone    ? TopicKind::Profile
                       : k == TargetKind::Scene ? TopicKind::Scene
                                                : TopicKind::Device;
  return command_topic(tk, sub_prefix, id, name, out, cap);
}

} // namespace bewave_map

// Binding check of a module port against the plugin channels (docs/clu-plugins.md 4.4): kind
// compatibility table and the irregularity of one binding.  Pure logic, part of lib/plugins/plugins_model.

#include "channel_binding.h"

#include <cstring>

#include "target_parse.h"

namespace plugins
{

// Kind table of 4.4.  Returns true when the channel kind fits the port direction.
bool binding_compatible(ChannelKind kind, PortDir dir)
{
  switch (kind)
  {
  case ChannelKind::DigitalIn:
    return dir == PortDir::In;
  case ChannelKind::DigitalOut:
    return dir == PortDir::Out;
  case ChannelKind::ValueIn:
    // An IO module input takes no analog value: the channel's threshold makes 0/1 (decision 2026-10-09).
    return dir == PortDir::In;
  case ChannelKind::ValueOut:
    return dir == PortDir::Out || dir == PortDir::Value;
  case ChannelKind::AnalogValue:
    // A value port; which value ports (ANALOG_DIN AIN1–6) and their range are checked by adc_value.h.
    return dir == PortDir::Value;
  }
  return false;
}

// Parses the target, finds the channel and checks it.  Returns the first irregularity found.
BindingIssue check_binding(const char *target, PortDir dir, const char *plugin_id, const ChannelRef *channels,
                           std::size_t count)
{
  // No '/' = a screen element (button3, led.3) or no binding; its own syntax is not checked here.
  if (target == nullptr || std::strchr(target, '/') == nullptr)
  {
    return BindingIssue::None;
  }
  TargetParts parts;
  const TargetParseError err = parse_target(target, parts);
  if (err != TargetParseError::Ok)
  {
    return BindingIssue::BadTarget;
  }
  if (plugin_id == nullptr || std::strcmp(parts.plugin, plugin_id) != 0)
  {
    return BindingIssue::UnknownPlugin;
  }
  for (std::size_t i = 0; i < count; ++i)
  {
    if (channels[i].id == nullptr || std::strcmp(channels[i].id, parts.channel) != 0)
    {
      continue;
    }
    if (!channels[i].enabled)
    {
      return BindingIssue::ChannelDisabled;
    }
    return binding_compatible(channels[i].kind, dir) ? BindingIssue::None : BindingIssue::KindMismatch;
  }
  return BindingIssue::UnknownChannel;
}

// Compares "<plugin>/<channel>" without building the string.  Returns true on an exact match.
bool target_names_channel(const char *target, const char *plugin_id, const char *channel_id)
{
  if (target == nullptr || plugin_id == nullptr || channel_id == nullptr)
  {
    return false;
  }
  const std::size_t plen = std::strlen(plugin_id);
  if (std::strncmp(target, plugin_id, plen) != 0 || target[plen] != '/')
  {
    return false;
  }
  return std::strcmp(target + plen + 1, channel_id) == 0;
}

// Same generation, and a found place still inside the copy.
bool port_hint_usable(const PortHint &hint, uint32_t gen, uint8_t module_count, uint8_t port_count)
{
  if (hint.gen != gen)
  {
    return false;
  }
  return !hint.found || (hint.module < module_count && hint.port < port_count);
}

// Prefix "<plugin_id>/" compared without building the string.
bool target_in_plugin(const char *target, const char *plugin_id)
{
  if (target == nullptr || plugin_id == nullptr)
  {
    return false;
  }
  const std::size_t plen = std::strlen(plugin_id);
  return plen > 0 && std::strncmp(target, plugin_id, plen) == 0 && target[plen] == '/';
}

// Linear scan of the id list; nullptr entries never match.
bool target_in_any_plugin(const char *target, const char *const *ids, std::size_t n)
{
  if (ids == nullptr)
  {
    return false;
  }
  for (std::size_t i = 0; i < n; ++i)
  {
    if (ids[i] != nullptr && target_in_plugin(target, ids[i]))
    {
      return true;
    }
  }
  return false;
}

// Fixed API text of each issue.
const char *binding_issue_name(BindingIssue issue)
{
  switch (issue)
  {
  case BindingIssue::None: return "none";
  case BindingIssue::BadTarget: return "bad_target";
  case BindingIssue::UnknownPlugin: return "unknown_plugin";
  case BindingIssue::UnknownChannel: return "unknown_channel";
  case BindingIssue::ChannelDisabled: return "channel_disabled";
  case BindingIssue::KindMismatch: return "kind_mismatch";
  case BindingIssue::RangeMismatch: return "range_mismatch";
  }
  return "none";
}

} // namespace plugins

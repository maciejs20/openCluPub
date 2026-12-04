// Automatic binding of a new 1-Wire thermometer and the check of thermometers Object Manager does not know yet.
// Part of lib/modules/grenton_devices; see sensor_autobind.h.  Pure logic, no I/O.

#include "sensor_autobind.h"

#include <cstdio>
#include <cstring>

namespace grenton::devices
{
namespace
{

// True when `type_name` is the 1-Wire sensor type (ONE_WIRE).
bool is_sensor(const char *type_name)
{
  TypeView view;
  return find_type(type_name, view) && view.one_wire;
}

// True when `type_name` is a hub module type.
bool is_hub(const char *type_name)
{
  TypeView view;
  return find_type(type_name, view) && view.hub;
}

// True when a port of a module of `list` names `target`, or a module has serial number `sn`.
bool known(const List &list, const SensorBind &in)
{
  for (uint8_t i = 0; i < list.count; ++i)
  {
    const Module &m = list.modules[i];
    if (m.sn == in.sn)
    {
      return true;
    }
    for (uint8_t p = 0; p < m.port_count; ++p)
    {
      if (std::strcmp(m.target[p], in.target) == 0)
      {
        return true;
      }
    }
  }
  return false;
}

// Refusal before the hub choice: a full sensor list (board limit) or a full module list; NoHub without a hub module;
// Added when a hub may be looked for.
AutoBind room(const List &list)
{
  size_t bus = 0;
  size_t sensors = 0;
  count_kinds(list, bus, sensors);
  if (sensors >= limits().sensors || list.count >= kMaxModules)
  {
    return AutoBind::ListFull;
  }
  for (uint8_t i = 0; i < list.count; ++i)
  {
    if (is_hub(list.modules[i].type))
    {
      return AutoBind::Added;
    }
  }
  return AutoBind::NoHub;
}

// Appends the hub of `in` (create_hub) and gives its SN in `hub`; the refusal mapped as auto_bind_sensor() says.
AutoBind create_hub(List &list, const SensorBind &in, uint32_t &hub)
{
  const ValidationResult r = add_module(list, in.clu_sn, kAutoHubType, in.allowed);
  if (!r.ok())
  {
    return r.error == Error::TooMany || r.error == Error::TooManyModules ? AutoBind::ListFull : AutoBind::NoHub;
  }
  hub = list.modules[list.count - 1].sn;
  return AutoBind::Added;
}

// True when a module of `list` has a port bound to `target`.
bool target_named(const List &list, const char *target)
{
  for (uint8_t i = 0; i < list.count; ++i)
  {
    for (uint8_t p = 0; p < list.modules[i].port_count; ++p)
    {
      if (std::strcmp(list.modules[i].target[p], target) == 0)
      {
        return true;
      }
    }
  }
  return false;
}

} // namespace

// Known, then the list room, then the hub with room; the entry takes the ONE_WIRE type, the SN, the name and the
// source of `in`.
AutoBind auto_bind_sensor(List &list, const SensorBind &in, uint32_t *hub_added)
{
  if (hub_added != nullptr)
  {
    *hub_added = 0;
  }
  if (known(list, in))
  {
    return AutoBind::Known;
  }
  AutoBind r = room(list);
  uint32_t created = 0;
  if (r == AutoBind::NoHub && in.create_hub)
  {
    r = create_hub(list, in, created);
  }
  if (r != AutoBind::Added)
  {
    return r;
  }
  const uint32_t hub = hub_with_room(list);
  if (hub == 0)
  {
    return AutoBind::HubFull;
  }
  Module *m = append_module(list, "ONE_WIRE");
  if (m == nullptr)
  {
    if (created != 0)
    {
      remove_last_module(list);
    }
    return list.count >= kMaxModules ? AutoBind::ListFull : AutoBind::NoMemory;
  }
  if (hub_added != nullptr)
  {
    *hub_added = created;
  }
  m->sn = in.sn;
  m->hub = hub;
  std::snprintf(m->name, sizeof m->name, "%s", in.name);
  std::snprintf(m->target[0], sizeof m->target[0], "%s", in.target);
  return AutoBind::Added;
}

// Only an added entry can be lost by a failed save.
AutoBind bind_outcome(AutoBind r, bool saved)
{
  return r == AutoBind::Added && !saved ? AutoBind::SaveFailed : r;
}

// Added and Known need no warning.
bool listed_unbound(AutoBind r)
{
  return r != AutoBind::Added && r != AutoBind::Known;
}

// Texts of docs/api.md (onewire.unbound_new[].reason).
const char *autobind_reason(AutoBind r)
{
  switch (r)
  {
  case AutoBind::Added: return "added";
  case AutoBind::Known: return "known";
  case AutoBind::NoHub: return "no_hub";
  case AutoBind::HubFull: return "hub_full";
  case AutoBind::ListFull: return "list_full";
  case AutoBind::NoMemory: return "no_memory";
  case AutoBind::SaveFailed: return "save_failed";
  }
  return "no_memory";
}

// validate() first, then the hook of the locked set (none on a board without one).
ValidationResult check_auto_bind(uint32_t clu_sn, const List &base, const List &next, TypeMask allowed)
{
  const ValidationResult checked = validate(clu_sn, next, allowed);
  if (!checked.ok())
  {
    return checked;
  }
  const ModuleSetHooks &hooks = module_set_hooks();
  return hooks.sensors_kept != nullptr ? hooks.sensors_kept(base, next) : checked;
}

// A ONE_WIRE entry, its port 0 a bus target, and no project object with its SN.
bool new_sensor(const Module &m, bool (*has_object)(uint32_t sn), char *rom, size_t rom_cap)
{
  constexpr size_t kPrefixLen = sizeof kOneWireTargetPrefix - 1;
  if (!is_sensor(m.type) || m.port_count == 0 ||
      std::strncmp(m.target[0], kOneWireTargetPrefix, kPrefixLen) != 0)
  {
    return false;
  }
  if (has_object != nullptr && has_object(m.sn))
  {
    return false;
  }
  std::snprintf(rom, rom_cap, "%s", m.target[0] + kPrefixLen);
  return true;
}

// Every bus thermometer of `base` whose source is gone from `next`, in `base` order; the first present one refuses.
ValidationResult check_sensor_removal(const List &base, const List &next, bool (*present)(const char *rom))
{
  ValidationResult r;
  constexpr size_t kPrefixLen = sizeof kOneWireTargetPrefix - 1;
  for (uint8_t i = 0; present != nullptr && i < base.count; ++i)
  {
    const Module &m = base.modules[i];
    if (!is_sensor(m.type) || m.port_count == 0 || std::strncmp(m.target[0], kOneWireTargetPrefix, kPrefixLen) != 0 ||
        target_named(next, m.target[0]) || !present(m.target[0] + kPrefixLen))
    {
      continue;
    }
    r.error = Error::SensorPresent;
    std::snprintf(r.type, sizeof r.type, "%s", m.target[0] + kPrefixLen);
    return r;
  }
  return r;
}

} // namespace grenton::devices

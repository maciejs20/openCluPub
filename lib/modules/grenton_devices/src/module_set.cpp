// Fixed module set of a board (grenton_devices.h, board_model::ModuleSet): the rule a list of such a board keeps
// (check_module_set, check_sensors_kept), the list built from devices.json (build_module_set) and the starting list
// (default_list).  Pure logic on the public API of the module list; the set itself is a table of the board spec.

#include "grenton_devices.h"

#include <cstdio>
#include <cstring>
#include <utility>

namespace grenton::devices
{
namespace
{

// The module set in force (set_module_set() once at start, read-only afterwards).
board_model::ModuleSet s_set{nullptr, 0, false, false, false};
// The hooks of its rules (set_module_set(), Z-802): a pointer to the caller's table (4 bytes of RAM instead of a
// copy); nullptr without a set.
const ModuleSetHooks *s_hooks = nullptr;
// What module_set_hooks() gives without a table: every hook null.
constexpr ModuleSetHooks kNoHooks{};

// A failed result with `error` and the field path `field`.
ValidationResult refuse(Error error, const char *field)
{
  ValidationResult result;
  result.error = error;
  std::snprintf(result.field, sizeof result.field, "%s", field);
  return result;
}

// True when `module` is a 1-Wire sensor (a catalogue type with one_wire).
bool is_sensor(const Module &module)
{
  TypeView view;
  return find_type(module.type, view) && view.one_wire;
}

// Target of port `port_id` in the bindings of `fixed`, "" when the table does not list the port.
const char *table_target(const board_model::FixedModule &fixed, const char *port_id)
{
  for (uint8_t b = 0; b < fixed.binding_count; ++b)
  {
    if (std::strcmp(fixed.bindings[b].port, port_id) == 0)
    {
      return fixed.bindings[b].target;
    }
  }
  return "";
}

// The locked binding (board_model::binding_locked: every binding of a locked set) of port `port_id` in `fixed`,
// nullptr when the port has none.
const board_model::FixedBinding *locked_binding(const board_model::FixedModule &fixed, const char *port_id)
{
  for (uint8_t b = 0; b < fixed.binding_count; ++b)
  {
    if (board_model::binding_locked(s_set, fixed.bindings[b]) && std::strcmp(fixed.bindings[b].port, port_id) == 0)
    {
      return &fixed.bindings[b];
    }
  }
  return nullptr;
}

// Copies `text` into the target row `dst`; false when it does not fit.
bool set_target(Target &dst, const char *text)
{
  const int n = std::snprintf(dst, sizeof dst, "%s", text);
  return n >= 0 && static_cast<size_t>(n) < sizeof dst;
}

// FixedBinding (field "modules[i].ports.<id>") on the first port of `module` (position `index` in the list) whose
// target differs from the board table of `fixed`; ok otherwise.
ValidationResult check_bindings(const board_model::FixedModule &fixed, const Module &module, uint8_t index)
{
  for (uint8_t p = 0; p < module.port_count; ++p)
  {
    PortView port;
    if (!port_at(module.type, p, port) || std::strcmp(module.target[p], table_target(fixed, port.id)) == 0)
    {
      continue;
    }
    char path[sizeof ValidationResult::field];
    std::snprintf(path, sizeof path, "modules[%u].ports.%s", static_cast<unsigned>(index), port.id);
    return refuse(Error::FixedBinding, path);
  }
  return ValidationResult{};
}

// FixedBinding (field "modules[i].ports.<id>") on the first locked binding of `fixed` whose port on `module`
// (position `index` in the list) has another target; ok otherwise (Z-794).
ValidationResult check_locked_bindings(const board_model::FixedModule &fixed, const Module &module, uint8_t index)
{
  for (uint8_t p = 0; p < module.port_count; ++p)
  {
    PortView port;
    const board_model::FixedBinding *lock = port_at(module.type, p, port) ? locked_binding(fixed, port.id) : nullptr;
    if (lock != nullptr && std::strcmp(module.target[p], lock->target) != 0)
    {
      char path[sizeof ValidationResult::field];
      std::snprintf(path, sizeof path, "modules[%u].ports.%s", static_cast<unsigned>(index), port.id);
      return refuse(Error::FixedBinding, path);
    }
  }
  return ValidationResult{};
}

// Index in `list` of the module with type `type` and SN `sn`, or list.count without one.
uint8_t find_module(const List &list, const char *type, uint32_t sn)
{
  for (uint8_t i = 0; i < list.count; ++i)
  {
    if (list.modules[i].sn == sn && std::strcmp(list.modules[i].type, type) == 0)
    {
      return i;
    }
  }
  return list.count;
}

// Appends fixed module `nth` of the set to `out` with its SN; the name and targets come from `from` (a module of the
// loaded list, unlocked set only; a locked binding of the table still wins, Z-794) or from the board table.  false
// without memory or for a type or target the catalogue does not take (a board spec error, refused by validate()).
bool append_fixed(uint32_t panel_sn, uint8_t nth, const Module *from, List &out)
{
  const board_model::FixedModule &fixed = s_set.modules[nth];
  Module *module = append_module(out, fixed.type);
  if (module == nullptr)
  {
    return false;
  }
  module->sn = default_sn(panel_sn, static_cast<uint32_t>(nth) + 1u);
  if (from != nullptr)
  {
    std::snprintf(module->name, sizeof module->name, "%s", from->name);
    for (uint8_t p = 0; p < module->port_count; ++p)
    {
      PortView port;
      const bool known = port_at(module->type, p, port);
      const board_model::FixedBinding *lock = known ? locked_binding(fixed, port.id) : nullptr;
      if (lock != nullptr)
      {
        if (!set_target(module->target[p], lock->target))
        {
          return false;
        }
      }
      else if (p < from->port_count)
      {
        std::memcpy(module->target[p], from->target[p], sizeof(Target));
      }
    }
    return true;
  }
  std::snprintf(module->name, sizeof module->name, "%s", fixed.name);
  for (uint8_t p = 0; p < module->port_count; ++p)
  {
    PortView port;
    if (port_at(module->type, p, port) && !set_target(module->target[p], table_target(fixed, port.id)))
    {
      return false;
    }
  }
  return true;
}

// True when `module` is one of the fixed modules of the set (its type and SN at a position of the set).
bool is_fixed_identity(uint32_t panel_sn, const Module &module)
{
  for (uint8_t nth = 0; nth < s_set.count; ++nth)
  {
    if (module.sn == default_sn(panel_sn, static_cast<uint32_t>(nth) + 1u) &&
        std::strcmp(module.type, s_set.modules[nth].type) == 0)
    {
      return true;
    }
  }
  return false;
}

// Appends a copy of module `src` (type, SN, hub, name, targets: a sensor, or an extra module of an open set) to
// `out`; false without memory.
bool append_copy(const Module &src, List &out)
{
  Module *module = append_module(out, src.type);
  if (module == nullptr)
  {
    return false;
  }
  module->sn = src.sn;
  module->hub = src.hub;
  std::memcpy(module->name, src.name, sizeof module->name);
  for (uint8_t p = 0; p < module->port_count && p < src.port_count; ++p)
  {
    std::memcpy(module->target[p], src.target[p], sizeof(Target));
  }
  return true;
}

// True when the hub SN `hub` names a fixed module of `list`: the hub's position among the TF-Bus modules of the list
// (the fixed ones come first, check_module_set()) is inside the set.
bool fixed_hub(const List &list, uint32_t hub)
{
  uint8_t nth = 0;
  for (uint8_t i = 0; i < list.count; ++i)
  {
    if (is_sensor(list.modules[i]))
    {
      continue;
    }
    if (list.modules[i].sn == hub)
    {
      return nth < s_set.count;
    }
    ++nth;
  }
  return false;
}

// Records in `mig` how the stored fixed module `stored` (position `nth` of the set) differs from the table: its name
// and every port whose stored source the table removes or replaces (an empty stored port loses nothing).
void note_migration(uint8_t nth, const Module &stored, FixedMigration &mig)
{
  const board_model::FixedModule &fixed = s_set.modules[nth];
  if (std::strcmp(stored.name, fixed.name) != 0)
  {
    if (mig.renamed < FixedMigration::kCap)
    {
      mig.renamed_module[mig.renamed] = nth;
      std::memcpy(mig.renamed_old[mig.renamed], stored.name, sizeof stored.name);
    }
    ++mig.renamed;
  }
  for (uint8_t p = 0; p < stored.port_count; ++p)
  {
    PortView port;
    if (!port_at(stored.type, p, port) || stored.target[p][0] == '\0' ||
        std::strcmp(stored.target[p], table_target(fixed, port.id)) == 0)
    {
      continue;
    }
    if (mig.bindings < FixedMigration::kCap)
    {
      mig.binding_module[mig.bindings] = nth;
      mig.binding_port[mig.bindings] = port.id;
      std::memcpy(mig.binding_old[mig.bindings], stored.target[p], sizeof(Target));
    }
    ++mig.bindings;
  }
}

// Appends every fixed module of the set to `next` (append_fixed(); a locked set from the table, reporting what it
// replaces in the stored module of `loaded` into `migration` when given, Z-936).  false without memory.
bool append_fixed_modules(uint32_t panel_sn, const List &loaded, List &next, FixedMigration *migration)
{
  for (uint8_t nth = 0; nth < s_set.count; ++nth)
  {
    const uint32_t sn = default_sn(panel_sn, static_cast<uint32_t>(nth) + 1u);
    const uint8_t stored = find_module(loaded, s_set.modules[nth].type, sn);
    if (s_set.locked && migration != nullptr && stored < loaded.count)
    {
      note_migration(nth, loaded.modules[stored], *migration);
    }
    const uint8_t at = s_set.locked ? loaded.count : stored;
    if (!append_fixed(panel_sn, nth, at < loaded.count ? &loaded.modules[at] : nullptr, next))
    {
      return false;
    }
  }
  return true;
}

} // namespace

// Stores the board's module set and the hooks of its rules.  Start only (see the header).
void set_module_set(const board_model::ModuleSet &set, const ModuleSetHooks &hooks)
{
  s_set = set;
  s_hooks = &hooks;
}

// Stores a module set without hooks (a board without a fixed set).  Start only.
void set_module_set(const board_model::ModuleSet &set)
{
  s_set = set;
  s_hooks = nullptr;
}

// Returns the hooks in force.
const ModuleSetHooks &module_set_hooks()
{
  return s_hooks != nullptr ? *s_hooks : kNoHooks;
}

// Returns the module set in force.
const board_model::ModuleSet &module_set()
{
  return s_set;
}

// Walks the TF-Bus modules of `list` against the set: identity first (type, SN), then with a locked set the table name
// and every binding, else the locked bindings only.  An open set lets further modules follow the fixed ones (validate()
// checks them like any module).
ValidationResult check_module_set(uint32_t panel_sn, const List &list)
{
  if (s_set.count == 0)
  {
    return ValidationResult{};
  }
  uint8_t nth = 0;
  for (uint8_t i = 0; i < list.count; ++i)
  {
    const Module &module = list.modules[i];
    if (is_sensor(module))
    {
      continue;
    }
    char path[sizeof ValidationResult::field];
    std::snprintf(path, sizeof path, "modules[%u]", static_cast<unsigned>(i));
    // A module past the set of an open set is a module of the operator's own.
    if (nth >= s_set.count && s_set.open)
    {
      continue;
    }
    // A module past the set, or one of another type or SN than the set has at this position.
    if (nth >= s_set.count || std::strcmp(module.type, s_set.modules[nth].type) != 0 ||
        module.sn != default_sn(panel_sn, static_cast<uint32_t>(nth) + 1u))
    {
      return refuse(Error::FixedModules, path);
    }
    if (s_set.locked)
    {
      if (std::strcmp(module.name, s_set.modules[nth].name) != 0)
      {
        std::snprintf(path, sizeof path, "modules[%u].name", static_cast<unsigned>(i));
        return refuse(Error::FixedModules, path);
      }
      const ValidationResult bound = check_bindings(s_set.modules[nth], module, i);
      if (!bound.ok())
      {
        return bound;
      }
    }
    const ValidationResult wired = check_locked_bindings(s_set.modules[nth], module, i);
    if (!wired.ok())
    {
      return wired;
    }
    ++nth;
  }
  return nth < s_set.count ? refuse(Error::FixedModules, "modules") : ValidationResult{};
}

// Every locked binding (board_model::binding_locked) of every fixed module, in table order.
void locked_bindings_to_json(JsonArray out)
{
  for (uint8_t nth = 0; s_set.modules != nullptr && nth < s_set.count; ++nth)
  {
    const board_model::FixedModule &fixed = s_set.modules[nth];
    for (uint8_t b = 0; b < fixed.binding_count; ++b)
    {
      if (!board_model::binding_locked(s_set, fixed.bindings[b]))
      {
        continue;
      }
      JsonObject item = out.add<JsonObject>();
      item["module"] = nth;
      item["port"] = fixed.bindings[b].port;
      item["target"] = fixed.bindings[b].target;
    }
  }
}

// Every sensor of `base` on a fixed hub must be found in `next` by SN with the same hub and targets (locked set
// only).
ValidationResult check_sensors_kept(const List &base, const List &next)
{
  if (s_set.count == 0 || !s_set.locked)
  {
    return ValidationResult{};
  }
  for (uint8_t i = 0; i < base.count; ++i)
  {
    const Module &old = base.modules[i];
    // Only a sensor on a fixed hub is part of the board's fixed wiring (Z-936).
    if (!is_sensor(old) || !fixed_hub(base, old.hub))
    {
      continue;
    }
    const uint8_t j = find_module(next, old.type, old.sn);
    bool kept = j < next.count && next.modules[j].hub == old.hub && next.modules[j].port_count == old.port_count;
    for (uint8_t p = 0; kept && p < old.port_count; ++p)
    {
      kept = std::strcmp(next.modules[j].target[p], old.target[p]) == 0;
    }
    if (!kept)
    {
      char path[sizeof ValidationResult::field];
      std::snprintf(path, sizeof path, "modules[%u]", static_cast<unsigned>(i));
      return refuse(Error::FixedSensor, path);
    }
  }
  return ValidationResult{};
}

// Stages: the set's modules, the loaded sensors (and, with an open set, the other loaded TF-Bus modules in their
// order), the orphan fix, the validation.
ValidationResult build_module_set(uint32_t panel_sn, const List &loaded, List &out, OrphanFix &orphans,
                                  TypeMask allowed, FixedMigration *migration)
{
  orphans = OrphanFix{};
  if (migration != nullptr)
  {
    *migration = FixedMigration{};
  }
  List next;
  if (s_set.count == 0)
  {
    if (!copy_list(loaded, next))
    {
      return refuse(Error::NoMemory, "modules");
    }
  }
  if (!append_fixed_modules(panel_sn, loaded, next, migration))
  {
    return refuse(Error::NoMemory, "modules");
  }
  for (uint8_t i = 0; s_set.count > 0 && i < loaded.count; ++i)
  {
    const Module &module = loaded.modules[i];
    const bool keep = is_sensor(module) || (s_set.open && !is_fixed_identity(panel_sn, module));
    if (keep && !append_copy(module, next))
    {
      return refuse(Error::NoMemory, "modules");
    }
  }
  // Sensors that hung on a dropped module (or on none) go to a hub of the set with room.
  fix_orphan_sensors(next, orphans);
  const ValidationResult valid = validate(panel_sn, next, allowed);
  if (valid.ok())
  {
    next.rev = loaded.rev;
    out = std::move(next);
  }
  else
  {
    clear_list(out);
  }
  return valid;
}

// The fixed set of the board, or an empty list on a configurable board: a CLU with an empty bus reports no module
// (P-8, op. 2026-10-13); the dashboard shows the empty list as an error.
ValidationResult default_list(uint32_t panel_sn, List &out, TypeMask allowed)
{
  clear_list(out);
  // Through the hook, so a board without a set does not link the build (Z-802).
  const ModuleSetHooks &hooks = module_set_hooks();
  if (s_set.count > 0 && hooks.build != nullptr)
  {
    const List none;
    OrphanFix orphans;
    return hooks.build(panel_sn, none, out, orphans, allowed, nullptr);
  }
  return {};
}

} // namespace grenton::devices

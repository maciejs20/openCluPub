// Purpose: the Satel classes of CLU_GATE_ALARM (docs/gate-alarm/alarm.md 2.1-2.4, 4.2, 5): Satel (103, the hub link,
// at most one object), SatelZone (100), SatelInput (101) and SatelOutput (102).  State, LastError and every Value
// come from the alarm port (alarm_port.h); a tick compares them with the last seen values and raises the events of
// alarm_logic.h.  The elements of Satel that address a real Satel panel (IP, Port, UpdateTime, encryption) are
// stored and read back only (the link goes through openClu's MQTT settings, deviation A-85).  Codes are never logged.
// Only from the grenton task.

// <climits> before lua.hpp: ESP <limits.h> is missing LLONG_MAX which Lua 5.3 requires.
#include <climits>

#include "lua.hpp"

#include "gate_alarm_objects.h"

#include "alarm_logic.h"
#include "alarm_lookup.h"
#include "class_catalog.h"
#include "gate_alarm_tables.h"

#include <cstdint>
#include <cstring>

namespace gate_alarm_objects
{
namespace
{

namespace satel_gen = grenton::gen::object_satel_v1;
namespace zone_gen = grenton::gen::object_satel_zone_v1;
namespace input_gen = grenton::gen::object_satel_input_v1;
namespace output_gen = grenton::gen::object_satel_output_v1;

using detail::feature_index;
using detail::method_index;
using grenton::runtime::FeatureCell;
using grenton::runtime::HostClock;
using grenton::runtime::LiveKind;
using grenton::runtime::LiveValue;

// ---- Satel (103) ----

// Feature indices of object_satel_v1.xml.
const int kState = feature_index(satel_gen::kFeatures, satel_gen::kFeaturesCount, "State");
const int kLastError = feature_index(satel_gen::kFeatures, satel_gen::kFeaturesCount, "LastError");
const int kIp = feature_index(satel_gen::kFeatures, satel_gen::kFeaturesCount, "IP");
const int kPort = feature_index(satel_gen::kFeatures, satel_gen::kFeaturesCount, "Port");
const int kAdminPassword = feature_index(satel_gen::kFeatures, satel_gen::kFeaturesCount, "AdminPassword");
const int kUpdateTime = feature_index(satel_gen::kFeatures, satel_gen::kFeaturesCount, "UpdateTime");
const int kEncryption = feature_index(satel_gen::kFeatures, satel_gen::kFeaturesCount, "EncryptionEnabled");
const int kEncryptionKey = feature_index(satel_gen::kFeatures, satel_gen::kFeaturesCount, "EncryptionKey");

// Hub link as the Satel object saw it at its last tick; cleared on every script load.  Grenton task only.
LinkSeen s_link;

// Slot of the Satel object of the running script, -1 without one (at most one per script).
int satel_slot(lua_State *state)
{
  int slot = -1;
  return grenton::runtime::collect_class_slots(state, satel_gen::kClassId, &slot, 1) == 1 ? slot : -1;
}

// ClassPlugin::seed of Satel: the XML defaults (IP 0.0.0.0, Port 7094, AdminPassword 1111, UpdateTime 1000,
// EncryptionEnabled 0, EncryptionKey satel); State and LastError are read live.
void seed_satel(FeatureCell &cell, int index)
{
  if (index == kIp)
  {
    cell.set_text(kSatelIpDefault);
  }
  else if (index == kPort)
  {
    cell.number = static_cast<double>(kSatelPortDefault);
  }
  else if (index == kAdminPassword)
  {
    cell.set_text(kSatelAdminDefault);
  }
  else if (index == kUpdateTime)
  {
    cell.number = static_cast<double>(kSatelUpdateDefault);
  }
  else if (index == kEncryption)
  {
    cell.number = static_cast<double>(kSatelEncryptionDefault);
  }
  else if (index == kEncryptionKey)
  {
    cell.set_text(kSatelKeyDefault);
  }
}

// ClassPlugin::read of Satel: State and LastError from the port; Absent (the cell) for the rest.
void read_satel(int index, const HostClock &, LiveValue &out)
{
  out = {};
  if (index == kState)
  {
    out.kind = LiveKind::Int;
    out.integer = port_state();
  }
  else if (index == kLastError)
  {
    out.kind = LiveKind::Int;
    out.integer = port_last_error();
  }
}

// ClassPlugin::write of Satel: Port (1-65535), UpdateTime (1000-20000) and EncryptionEnabled (0/1) are stored only
// inside their range, otherwise nothing changes; false for IP, AdminPassword and EncryptionKey (the host stores them).
bool write_satel(lua_State *state, int index)
{
  if (index != kPort && index != kUpdateTime && index != kEncryption)
  {
    return false;
  }
  const auto value = static_cast<std::int64_t>(luaL_checkinteger(state, 3));
  const bool ok = (index == kPort && satel_port_accepts(value)) ||
                  (index == kUpdateTime && satel_update_accepts(value)) ||
                  (index == kEncryption && encryption_accepts(value));
  if (ok)
  {
    grenton::runtime::write_int_feature(state, grenton::runtime::self_slot(state), index, value);
  }
  return true;
}

// ClassPlugin::reserve of Satel: at most one object per script (maxInstances 1).
bool reserve_satel(lua_State *state)
{
  return satel_slot(state) < 0;
}

// Raises the events of `plan` on `slot`.
void raise_plan(lua_State *state, int slot, const grenton::value_events::Plan &plan)
{
  for (std::uint8_t i = 0; i < plan.count; ++i)
  {
    grenton::runtime::raise_event(state, slot, plan.steps[i].event);
  }
}

// 100 ms tick of Satel: OnConnected / OnDisconnected / OnError from the moved port counters.
void tick_satel(lua_State *state)
{
  const int slot = satel_slot(state);
  if (slot < 0)
  {
    return;
  }
  raise_plan(state, slot,
             link_change(s_link, port_state(), port_state_seq(), port_last_error(), port_error_seq()));
}

// Reset callback (every script load): the new Satel object starts from State 0 and no counted change.
void reset_satel()
{
  s_link = {};
}

// ---- SatelZone, SatelInput, SatelOutput ----

// One element class: its table, Nr range, source in the port, command target and methods.
struct ElementSpec
{
  int class_id;
  const char *name;
  const grenton::gen::XmlFeature *features;
  std::size_t feature_count;
  std::int64_t nr_max;
  std::int8_t (*value)(std::uint16_t nr);
  Target target;
  int value_index;
  int nr_index;
  int password_index; // -1: no UserPassword (SatelInput)
  int on_method;      // ArmZone / SwitchOn; -1 for SatelInput
  int off_method;     // DisarmZone / SwitchOff; -1 for SatelInput
  Action on_action;
  Action off_action;
  bool password_checked; // UserPassword limited to "_" or 0-99999 (SatelOutput)
  bool commands;         // UserPassword and two command methods (SatelZone, SatelOutput)
};

const ElementSpec kZone{
    .class_id = zone_gen::kClassId,
    .name = zone_gen::kName,
    .features = zone_gen::kFeatures,
    .feature_count = zone_gen::kFeaturesCount,
    .nr_max = kSatelZoneNrMax,
    .value = &port_zone_value,
    .target = Target::Zone,
    .value_index = feature_index(zone_gen::kFeatures, zone_gen::kFeaturesCount, "Value"),
    .nr_index = feature_index(zone_gen::kFeatures, zone_gen::kFeaturesCount, "Nr"),
    .password_index = feature_index(zone_gen::kFeatures, zone_gen::kFeaturesCount, "UserPassword"),
    .on_method = method_index(zone_gen::kMethods, zone_gen::kMethodsCount, "ArmZone"),
    .off_method = method_index(zone_gen::kMethods, zone_gen::kMethodsCount, "DisarmZone"),
    .on_action = Action::Arm,
    .off_action = Action::Disarm,
    .password_checked = false,
    .commands = true,
};

const ElementSpec kInput{
    .class_id = input_gen::kClassId,
    .name = input_gen::kName,
    .features = input_gen::kFeatures,
    .feature_count = input_gen::kFeaturesCount,
    .nr_max = kSatelIoNrMax,
    .value = &port_input_value,
    .target = Target::Output,
    .value_index = feature_index(input_gen::kFeatures, input_gen::kFeaturesCount, "Value"),
    .nr_index = feature_index(input_gen::kFeatures, input_gen::kFeaturesCount, "Nr"),
    .password_index = -1,
    .on_method = -1,
    .off_method = -1,
    .on_action = Action::SwitchOn,
    .off_action = Action::SwitchOff,
    .password_checked = false,
    .commands = false,
};

const ElementSpec kOutput{
    .class_id = output_gen::kClassId,
    .name = output_gen::kName,
    .features = output_gen::kFeatures,
    .feature_count = output_gen::kFeaturesCount,
    .nr_max = kSatelIoNrMax,
    .value = &port_output_value,
    .target = Target::Output,
    .value_index = feature_index(output_gen::kFeatures, output_gen::kFeaturesCount, "Value"),
    .nr_index = feature_index(output_gen::kFeatures, output_gen::kFeaturesCount, "Nr"),
    .password_index = feature_index(output_gen::kFeatures, output_gen::kFeaturesCount, "UserPassword"),
    .on_method = method_index(output_gen::kMethods, output_gen::kMethodsCount, "SwitchOn"),
    .off_method = method_index(output_gen::kMethods, output_gen::kMethodsCount, "SwitchOff"),
    .on_action = Action::SwitchOn,
    .off_action = Action::SwitchOff,
    .password_checked = true,
    .commands = true,
};

// Seed shared by the element classes: Value -1 (unknown until the first tick), UserPassword "_"; Nr starts at 0.
void seed_element(const ElementSpec &spec, FeatureCell &cell, int index)
{
  if (index == spec.value_index)
  {
    cell.number = kUnknownValue;
  }
  else if (index == spec.password_index)
  {
    cell.set_text(kUseAdminCode);
  }
}

// Nr of `slot`, or 0 when not readable.
std::uint16_t element_nr(lua_State *state, const ElementSpec &spec, int slot)
{
  std::int64_t nr = 0;
  grenton::runtime::read_int_feature(state, slot, spec.nr_index, nr);
  return nr >= 0 && nr <= spec.nr_max ? static_cast<std::uint16_t>(nr) : 0;
}

// Value cell of `slot` (kUnknownValue when not readable).
std::int8_t element_value(lua_State *state, const ElementSpec &spec, int slot)
{
  std::int64_t value = kUnknownValue;
  grenton::runtime::read_int_feature(state, slot, spec.value_index, value);
  return static_cast<std::int8_t>(value);
}

// Writes `next` into the Value cell of `slot` and raises `plan` on it.
void take_value(lua_State *state, const ElementSpec &spec, int slot, std::int8_t next,
                const grenton::value_events::Plan &plan)
{
  grenton::runtime::write_int_feature(state, slot, spec.value_index, next);
  raise_plan(state, slot, plan);
}

// Setter shared by the element classes: Nr inside 1..nr_max takes the new source at once and raises OnChange (only)
// when its value differs from Value; a SatelOutput UserPassword outside "_" / 0-99999 changes nothing.  false for
// the other indices (the host stores them).
bool write_element(const ElementSpec &spec, lua_State *state, int index)
{
  const int slot = grenton::runtime::self_slot(state);
  if (index == spec.nr_index)
  {
    const auto nr = static_cast<std::int64_t>(luaL_checkinteger(state, 3));
    if (nr_accepts(nr, spec.nr_max))
    {
      grenton::runtime::write_int_feature(state, slot, index, nr);
      const std::int8_t next = spec.value(static_cast<std::uint16_t>(nr));
      if (next != element_value(state, spec, slot))
      {
        grenton::value_events::Plan plan;
        plan.add(kOnChange);
        take_value(state, spec, slot, next, plan);
      }
    }
    return true;
  }
  if (index == spec.password_index && spec.password_checked)
  {
    const char *text = lua_isstring(state, 3) ? lua_tostring(state, 3) : nullptr;
    if (output_password_accepts(text))
    {
      grenton::runtime::write_str_feature(state, slot, index, text);
    }
    return true;
  }
  return false;
}

// Effective code of `slot` into `out`: its UserPassword, or the AdminPassword of the Satel object when it is "_"
// (the XML default 1111 when the script has no Satel object).
void element_code(lua_State *state, const ElementSpec &spec, int slot, char *out, std::size_t cap)
{
  char user[grenton::runtime::kFeatureTextCap] = {};
  grenton::runtime::read_str_feature(state, slot, spec.password_index, user, sizeof user);
  char admin[grenton::runtime::kFeatureTextCap] = {};
  std::strncpy(admin, kSatelAdminDefault, sizeof admin - 1);
  const int satel = satel_slot(state);
  if (satel >= 0)
  {
    grenton::runtime::read_str_feature(state, satel, kAdminPassword, admin, sizeof admin);
  }
  std::strncpy(out, effective_code(user, admin), cap - 1);
  out[cap - 1] = '\0';
}

// Execute shared by the element classes: ArmZone / DisarmZone / SwitchOn / SwitchOff pass the effective code to the
// port, which never blocks; other numbers do nothing.  Pushes nil.
int execute_element(const ElementSpec &spec, lua_State *state)
{
  const int number = static_cast<int>(luaL_checkinteger(state, 2));
  if (number >= 0 && (number == spec.on_method || number == spec.off_method))
  {
    const int slot = grenton::runtime::self_slot(state);
    char code[grenton::runtime::kFeatureTextCap] = {};
    element_code(state, spec, slot, code, sizeof code);
    const Action action = number == spec.on_method ? spec.on_action : spec.off_action;
    port_command(spec.target, element_nr(state, spec, slot), action, code);
  }
  lua_pushnil(state);
  return 1;
}

// Tick shared by the element classes: every object takes Value from the port for its Nr and raises the events of
// the change (value_change).
void tick_element(const ElementSpec &spec, lua_State *state)
{
  for (int slot = 0;; ++slot)
  {
    const int cls = grenton::runtime::slot_class(state, slot);
    if (cls < 0)
    {
      break;
    }
    if (cls != spec.class_id)
    {
      continue;
    }
    const std::int8_t prev = element_value(state, spec, slot);
    const std::int8_t next = spec.value(element_nr(state, spec, slot));
    if (next != prev)
    {
      take_value(state, spec, slot, next, value_change(prev, next));
    }
  }
}

// True when every element of `spec` the logic needs was found in its table.
bool element_ready(const ElementSpec &spec)
{
  const bool commands = !spec.commands || (spec.on_method >= 0 && spec.off_method >= 0 && spec.password_index >= 0);
  return spec.value_index >= 0 && spec.nr_index >= 0 && commands;
}

// Plugin glue of SatelZone.
void seed_zone(FeatureCell &cell, int index)
{
  seed_element(kZone, cell, index);
}
// Setter glue of SatelZone.
bool write_zone(lua_State *state, int index)
{
  return write_element(kZone, state, index);
}
// Execute glue of SatelZone.
int execute_zone(lua_State *state)
{
  return execute_element(kZone, state);
}
// Tick glue of SatelZone.
void tick_zone(lua_State *state)
{
  tick_element(kZone, state);
}

// Plugin glue of SatelInput.
void seed_input(FeatureCell &cell, int index)
{
  seed_element(kInput, cell, index);
}
// Setter glue of SatelInput.
bool write_input(lua_State *state, int index)
{
  return write_element(kInput, state, index);
}
// Execute glue of SatelInput (no methods besides SetNr: pushes nil).
int execute_input(lua_State *state)
{
  return execute_element(kInput, state);
}
// Tick glue of SatelInput.
void tick_input(lua_State *state)
{
  tick_element(kInput, state);
}

// Plugin glue of SatelOutput.
void seed_output(FeatureCell &cell, int index)
{
  seed_element(kOutput, cell, index);
}
// Setter glue of SatelOutput.
bool write_output(lua_State *state, int index)
{
  return write_element(kOutput, state, index);
}
// Execute glue of SatelOutput.
int execute_output(lua_State *state)
{
  return execute_element(kOutput, state);
}
// Tick glue of SatelOutput.
void tick_output(lua_State *state)
{
  tick_element(kOutput, state);
}

// Registers one element class with its glue functions and tick; false when an index is missing or it was refused.
bool register_element(const ElementSpec &spec, void (*seed)(FeatureCell &, int), bool (*write)(lua_State *, int),
                      int (*execute)(lua_State *), void (*tick)(lua_State *))
{
  if (!element_ready(spec))
  {
    return false;
  }
  const grenton::runtime::ClassPlugin plugin{
      .class_id = spec.class_id,
      .name = spec.name,
      .features = spec.features,
      .feature_count = spec.feature_count,
      .seed = seed,
      .write = write,
      .execute = execute,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_tick(tick);
}

} // namespace

// Registers Satel (103) with its tick and reset.
bool register_satel()
{
  const int all[] = {kState, kLastError, kIp, kPort, kAdminPassword, kUpdateTime, kEncryption, kEncryptionKey};
  for (const int index : all)
  {
    if (index < 0)
    {
      return false;
    }
  }
  const grenton::runtime::ClassPlugin plugin{
      .class_id = satel_gen::kClassId,
      .name = satel_gen::kName,
      .features = satel_gen::kFeatures,
      .feature_count = satel_gen::kFeaturesCount,
      .seed = &seed_satel,
      .read = &read_satel,
      .write = &write_satel,
      .reserve = &reserve_satel,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_tick(&tick_satel) &&
         grenton::runtime::register_reset(&reset_satel);
}

// Registers SatelZone (100).
bool register_satel_zone()
{
  return register_element(kZone, &seed_zone, &write_zone, &execute_zone, &tick_zone);
}

// Registers SatelInput (101).
bool register_satel_input()
{
  return register_element(kInput, &seed_input, &write_input, &execute_input, &tick_input);
}

// Registers SatelOutput (102).
bool register_satel_output()
{
  return register_element(kOutput, &seed_output, &write_output, &execute_output, &tick_output);
}

} // namespace gate_alarm_objects

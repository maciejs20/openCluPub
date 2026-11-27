// Purpose: the Jablotron stubs of CLU_GATE_ALARM (docs/gate-alarm/alarm.md 2.6, D4, deviation A-84): Jablotron (150,
// at most one object), JablotronSection (151), JablotronOutput (152) and JablotronDevice (153) load from om.lua, keep
// their features with the XML defaults and range checks, read State / Value -1 ("no connection"), accept every
// method without effect and never raise an event.  The page lists them as "not supported" (jablotron_objects()).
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

namespace gate_alarm_objects
{
namespace
{

namespace hub_gen = grenton::gen::object_jablotron_v1;
namespace section_gen = grenton::gen::object_jablotron_section_v1;
namespace output_gen = grenton::gen::object_jablotron_output_v1;
namespace device_gen = grenton::gen::object_jablotron_device_v1;

using detail::feature_index;
using grenton::runtime::FeatureCell;
using grenton::runtime::HostClock;
using grenton::runtime::LiveKind;
using grenton::runtime::LiveValue;

// Classes of the stubs, in the order jablotron_objects() lists them.
constexpr int kStubClasses[] = {hub_gen::kClassId, section_gen::kClassId, output_gen::kClassId,
                                device_gen::kClassId};

// True once a stub object was made in the running script; cleared on every script load.  Grenton task only.
bool s_in_use = false;

const int kAdminCode = feature_index(hub_gen::kFeatures, hub_gen::kFeaturesCount, "AdminCode");
const int kUpdatePeriod = feature_index(hub_gen::kFeatures, hub_gen::kFeaturesCount, "UpdatePeriod");
// State / Nr / AccessCode of JablotronSection and JablotronOutput, Value / Nr of JablotronDevice.
const int kSectionState = feature_index(section_gen::kFeatures, section_gen::kFeaturesCount, "State");
const int kSectionNr = feature_index(section_gen::kFeatures, section_gen::kFeaturesCount, "Nr");
const int kSectionCode = feature_index(section_gen::kFeatures, section_gen::kFeaturesCount, "AccessCode");
const int kOutputState = feature_index(output_gen::kFeatures, output_gen::kFeaturesCount, "State");
const int kOutputNr = feature_index(output_gen::kFeatures, output_gen::kFeaturesCount, "Nr");
const int kOutputCode = feature_index(output_gen::kFeatures, output_gen::kFeaturesCount, "AccessCode");
const int kDeviceValue = feature_index(device_gen::kFeatures, device_gen::kFeaturesCount, "Value");
const int kDeviceNr = feature_index(device_gen::kFeatures, device_gen::kFeaturesCount, "Nr");

// Stores integer argument 3 into `index` of the calling object when `ok` accepts it; nothing otherwise.
void store_checked(lua_State *state, int index, bool (*ok)(std::int64_t))
{
  const auto value = static_cast<std::int64_t>(luaL_checkinteger(state, 3));
  if (ok(value))
  {
    grenton::runtime::write_int_feature(state, grenton::runtime::self_slot(state), index, value);
  }
}

// Nr checks of the three element stubs (XML ranges 1-15, 1-128, 1-230).
bool section_nr_ok(std::int64_t nr)
{
  return nr_accepts(nr, kJablotronSectionNrMax);
}
// JablotronOutput Nr 1-128.
bool output_nr_ok(std::int64_t nr)
{
  return nr_accepts(nr, kJablotronOutputNrMax);
}
// JablotronDevice Nr 1-230.
bool device_nr_ok(std::int64_t nr)
{
  return nr_accepts(nr, kJablotronDeviceNrMax);
}

// ClassPlugin::read of the element stubs: State / Value always -1; Absent for the stored features.
void read_unknown(int index, const HostClock &, LiveValue &out, int state_index)
{
  out = {};
  if (index == state_index)
  {
    out.kind = LiveKind::Int;
    out.integer = kUnknownValue;
  }
}

// Read glue of JablotronSection.
void read_section(int index, const HostClock &clock, LiveValue &out)
{
  read_unknown(index, clock, out, kSectionState);
}
// Read glue of JablotronOutput.
void read_output(int index, const HostClock &clock, LiveValue &out)
{
  read_unknown(index, clock, out, kOutputState);
}
// Read glue of JablotronDevice.
void read_device(int index, const HostClock &clock, LiveValue &out)
{
  read_unknown(index, clock, out, kDeviceValue);
}

// Seed of Jablotron: AdminCode 1*1234, UpdatePeriod 1000.
void seed_hub(FeatureCell &cell, int index)
{
  if (index == kAdminCode)
  {
    cell.set_text(kJablotronAdminDefault);
  }
  else if (index == kUpdatePeriod)
  {
    cell.number = static_cast<double>(kJablotronUpdateDefault);
  }
}

// Seed of JablotronSection and JablotronOutput: AccessCode "*" (the same index 2 in both tables, checked at
// registration).
void seed_coded(FeatureCell &cell, int index)
{
  if (index == kSectionCode)
  {
    cell.set_text(kJablotronAccessDefault);
  }
}

// Setter of Jablotron: UpdatePeriod inside 500-25000 only; false for AdminCode (the host stores it).
bool write_hub(lua_State *state, int index)
{
  if (index != kUpdatePeriod)
  {
    return false;
  }
  store_checked(state, index, &jablotron_update_accepts);
  return true;
}

// Setter of JablotronSection: Nr 1-15; false for AccessCode.
bool write_section(lua_State *state, int index)
{
  if (index != kSectionNr)
  {
    return false;
  }
  store_checked(state, index, &section_nr_ok);
  return true;
}

// Setter of JablotronOutput: Nr 1-128; false for AccessCode.
bool write_output(lua_State *state, int index)
{
  if (index != kOutputNr)
  {
    return false;
  }
  store_checked(state, index, &output_nr_ok);
  return true;
}

// Setter of JablotronDevice: Nr 1-230.
bool write_device(lua_State *state, int index)
{
  if (index != kDeviceNr)
  {
    return false;
  }
  store_checked(state, index, &device_nr_ok);
  return true;
}

// Execute of every stub: accepted, no effect, pushes nil.
int execute_ignored(lua_State *state)
{
  lua_pushnil(state);
  return 1;
}

// Construct of every stub: marks the script as using Jablotron objects.
void construct_stub(lua_State *, int)
{
  s_in_use = true;
}

// ClassPlugin::reserve of Jablotron: at most one object per script (maxInstances 1).
bool reserve_hub(lua_State *state)
{
  int slot = -1;
  return grenton::runtime::collect_class_slots(state, hub_gen::kClassId, &slot, 1) == 0;
}

// Reset callback (every script load): no stub object yet.
void reset_stubs()
{
  s_in_use = false;
}

// Registers `plugin` with the construct and execute of the stubs.
bool register_stub(grenton::runtime::ClassPlugin plugin)
{
  plugin.execute = &execute_ignored;
  plugin.construct = &construct_stub;
  return grenton::runtime::register_class(plugin);
}

} // namespace

// Registers Jablotron (150) with the stub reset.
bool register_jablotron()
{
  if (kAdminCode < 0 || kUpdatePeriod < 0)
  {
    return false;
  }
  grenton::runtime::ClassPlugin plugin{};
  plugin.class_id = hub_gen::kClassId;
  plugin.name = hub_gen::kName;
  plugin.features = hub_gen::kFeatures;
  plugin.feature_count = hub_gen::kFeaturesCount;
  plugin.seed = &seed_hub;
  plugin.write = &write_hub;
  plugin.reserve = &reserve_hub;
  return register_stub(plugin) && grenton::runtime::register_reset(&reset_stubs);
}

// Registers JablotronSection (151).
bool register_jablotron_section()
{
  if (kSectionState < 0 || kSectionNr < 0 || kSectionCode < 0)
  {
    return false;
  }
  grenton::runtime::ClassPlugin plugin{};
  plugin.class_id = section_gen::kClassId;
  plugin.name = section_gen::kName;
  plugin.features = section_gen::kFeatures;
  plugin.feature_count = section_gen::kFeaturesCount;
  plugin.seed = &seed_coded;
  plugin.read = &read_section;
  plugin.write = &write_section;
  return register_stub(plugin);
}

// Registers JablotronOutput (152); its AccessCode shares the seed of JablotronSection (same index).
bool register_jablotron_output()
{
  if (kOutputState < 0 || kOutputNr < 0 || kOutputCode != kSectionCode)
  {
    return false;
  }
  grenton::runtime::ClassPlugin plugin{};
  plugin.class_id = output_gen::kClassId;
  plugin.name = output_gen::kName;
  plugin.features = output_gen::kFeatures;
  plugin.feature_count = output_gen::kFeaturesCount;
  plugin.seed = &seed_coded;
  plugin.read = &read_output;
  plugin.write = &write_output;
  return register_stub(plugin);
}

// Registers JablotronDevice (153).
bool register_jablotron_device()
{
  if (kDeviceValue < 0 || kDeviceNr < 0)
  {
    return false;
  }
  grenton::runtime::ClassPlugin plugin{};
  plugin.class_id = device_gen::kClassId;
  plugin.name = device_gen::kName;
  plugin.features = device_gen::kFeatures;
  plugin.feature_count = device_gen::kFeaturesCount;
  plugin.read = &read_device;
  plugin.write = &write_device;
  return register_stub(plugin);
}

// True after a stub object was made in the running script.
bool jablotron_in_use()
{
  return s_in_use;
}

// Names of the stub objects, class by class in creation order.
std::size_t jablotron_objects(lua_State *state, const char **names, std::size_t cap)
{
  std::size_t written = 0;
  for (const int cls : kStubClasses)
  {
    for (int slot = 0; written < cap; ++slot)
    {
      const int found = grenton::runtime::slot_class(state, slot);
      if (found < 0)
      {
        break;
      }
      if (found == cls)
      {
        names[written] = grenton::runtime::slot_name(state, slot);
        ++written;
      }
    }
  }
  return written;
}

} // namespace gate_alarm_objects

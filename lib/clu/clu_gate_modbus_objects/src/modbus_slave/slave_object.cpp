// Purpose: GATE slave objects ModbusSlaveConfigRTU (class 202) and ModbusSlaveRTU (class 204) of CLU_GATE_MODBUS
// (docs/gate-modbus/modbus.md 8): the Lua side (setters with the OM ranges, getters, SetValue) and the slave step
// that publishes the register map to the RS-485 port and turns master writes into Value and OnValueChange.  The
// decisions are in slave_model.h, the request handling in lib/proto/modbus_rtu (modbus_slave.h).
//
// State: one block per object, taken by OBJECT:new (object_table, on demand) and freed on every script load.  The
// map the port serves is a copy; `s_dirty` asks for a new copy after a configuration change, a new object or a
// SetValue the port could not take.  A ModbusSlaveConfigRTU object turns the port into a slave (M:5830-5832); class
// 202 allows one object (maxInstances 1 of fv578): a second OBJECT:new returns nil (Z-538).
// Only from the grenton task (and the main thread of a native test).

// <climits> before lua.hpp: ESP <limits.h> is missing LLONG_MAX which Lua 5.3 requires.
#include <climits>

#include "lua.hpp"

#include "gate_modbus_objects.h"

#include "class_catalog.h"
#include "gate_tables.h"
#include "modbus_slave/slave_model.h"
#include "object_table.h"

#include <cmath>
#include <cstdint>
#include <new>

namespace gate_objects
{
namespace
{

namespace gen_cfg = grenton::gen::object_modbus_config_v1;
namespace gen_rtu = grenton::gen::object_modbus_slave_rtu_v1;

// One ModbusSlaveRTU object: configuration, value and its entry in the published map (-1 = not in the map).
struct SlaveObject
{
  slave::Config config;
  slave::Values values;
  std::uint16_t regs[4] = {};
  std::int32_t entry = -1;
  bool started = false; // InitialValue applied (first publish after the load)
};

object_table::ObjectTable<SlaveObject> s_slaves{"modbus slave", static_cast<std::size_t>(grenton::runtime::kVmSlotCap)};
object_table::ObjectTable<slave::PortConfig> s_config{"modbus slave cfg", 1};
SlavePort s_port;
// The map the port holds differs from the objects (new object, configuration change, refused SetValue, load).
bool s_dirty = true;

// True when every index the classes serve matches the generated tables.
bool indexes_ready()
{
  const int cfg_need[] = {slave::kPortSpeed, slave::kPortParity, slave::kPortStopBits};
  const int rtu_need[] = {slave::kDeviceAddress, slave::kRegisterAddress, slave::kRegisterType, slave::kDataType,
                          slave::kDataWidth,     slave::kEndianness,      slave::kInitialValue, slave::kValue,
                          slave::kRawValue};
  std::size_t found_cfg = 0;
  for (const int index : cfg_need)
  {
    for (std::size_t i = 0; i < gen_cfg::kFeaturesCount; ++i)
    {
      found_cfg += gen_cfg::kFeatures[i].index == index ? 1u : 0u;
    }
  }
  std::size_t found_rtu = 0;
  for (const int index : rtu_need)
  {
    for (std::size_t i = 0; i < gen_rtu::kFeaturesCount; ++i)
    {
      found_rtu += gen_rtu::kFeatures[i].index == index ? 1u : 0u;
    }
  }
  return found_cfg == gen_cfg::kFeaturesCount && found_cfg == sizeof cfg_need / sizeof cfg_need[0] &&
         found_rtu == gen_rtu::kFeaturesCount && found_rtu == sizeof rtu_need / sizeof rtu_need[0] &&
         gen_rtu::kEventsCount == 1;
}

// Pushes `v` as a Lua integer when it is whole and fits, else as a number.
void push_number(lua_State *state, double v)
{
  constexpr double kIntLimit = 9007199254740992.0; // 2^53: every whole double below is exact
  if (std::floor(v) == v && std::fabs(v) < kIntLimit)
  {
    lua_pushinteger(state, static_cast<lua_Integer>(v));
    return;
  }
  lua_pushnumber(state, static_cast<lua_Number>(v));
}

// ---- ModbusSlaveConfigRTU (202) ----

// ClassPlugin::reserve: one object per script (maxInstances 1).
bool reserve_config(lua_State *)
{
  return s_config.count() == 0;
}

// ClassPlugin::construct: takes the block; the port becomes a slave on the next step.
void construct_config(lua_State *, int slot)
{
  s_config.find_or_create(slot);
  s_dirty = true;
}

// ClassPlugin::push_results: the three port features; -1 for other indices and objects without a block.
int push_config(lua_State *state, int index)
{
  const slave::PortConfig *c = s_config.find(grenton::runtime::self_slot(state));
  double v = 0;
  if (c == nullptr || !slave::get_port(*c, index, v))
  {
    return -1;
  }
  push_number(state, v);
  return 1;
}

// ClassPlugin::write_results: values of the XML lists are stored (the port takes them on the next step), others
// change nothing (as the ModbusRTU setters, Z-531).  Pushes nil; -1 for other indices.
int write_config(lua_State *state, int index)
{
  slave::PortConfig *c = s_config.find(grenton::runtime::self_slot(state));
  double unused = 0;
  if (c == nullptr || !slave::get_port(*c, index, unused))
  {
    return -1;
  }
  if (slave::set_port(*c, index, static_cast<double>(luaL_checknumber(state, 3))))
  {
    s_dirty = true;
  }
  lua_pushnil(state);
  return 1;
}

// ---- ModbusSlaveRTU (204) ----

// ClassPlugin::construct: takes the block; the map is published again on the next step.
void construct_slave(lua_State *, int slot)
{
  s_slaves.find_or_create(slot);
  s_dirty = true;
}

// ClassPlugin::push_results: configuration, Value and RawValue; -1 for InitialValue (set only) and objects without a
// block.
int push_slave(lua_State *state, int index)
{
  const SlaveObject *o = s_slaves.find(grenton::runtime::self_slot(state));
  double v = 0;
  if (o == nullptr || index == slave::kInitialValue)
  {
    return -1;
  }
  if (index == slave::kValue || index == slave::kRawValue)
  {
    push_number(state, index == slave::kValue ? o->values.value : o->values.raw);
    return 1;
  }
  if (!slave::get_number(o->config, index, v))
  {
    return -1;
  }
  push_number(state, v);
  return 1;
}

// ClassPlugin::write_results: setters of features 2-9 take values of the OM range and change nothing otherwise; a
// change republishes the map.  Pushes nil; -1 for Value and RawValue (get only).
int write_slave(lua_State *state, int index)
{
  SlaveObject *o = s_slaves.find(grenton::runtime::self_slot(state));
  if (o == nullptr || index > slave::kInitialValue)
  {
    return -1;
  }
  const bool changed = index == slave::kInitialValue
                           ? slave::set_text(o->config, index, luaL_checkstring(state, 3))
                           : slave::set_number(o->config, index, static_cast<double>(luaL_checknumber(state, 3)));
  // InitialValue is used once, at the first publish; a later change does not move the map.
  s_dirty = s_dirty || (changed && index != slave::kInitialValue);
  lua_pushnil(state);
  return 1;
}

// Stores `v` into object `o`: registers and values; false (unchanged) when the value does not fit the format.
bool store_value(SlaveObject &o, double v)
{
  std::uint16_t regs[4] = {};
  slave::Values values;
  if (!slave::encode(o.config, v, regs, values))
  {
    return false;
  }
  for (int i = 0; i < 4; ++i)
  {
    o.regs[i] = regs[i];
  }
  o.values = values;
  return true;
}

// ClassPlugin::execute: SetValue (0) with a number or numeric text stores the value and hands its registers to the
// port; a value that does not fit is ignored (Z-538).  SetValue fires no OnValueChange (the XML ties the event to a
// Modbus master, Z-538).  Pushes nil.
int execute_slave(lua_State *state)
{
  const int method = static_cast<int>(luaL_checkinteger(state, 2));
  SlaveObject *o = s_slaves.find(grenton::runtime::self_slot(state));
  double v = 0;
  const char *text = lua_type(state, 3) == LUA_TNUMBER || lua_type(state, 3) == LUA_TSTRING
                         ? lua_tostring(state, 3)
                         : nullptr;
  if (o != nullptr && method == slave::kSetValue && slave::parse_value(text, v) && store_value(*o, v))
  {
    const bool taken = o->entry >= 0 && !s_dirty && s_port.set != nullptr &&
                       s_port.set(static_cast<std::uint16_t>(o->entry), o->regs);
    s_dirty = s_dirty || (o->entry >= 0 && !taken);
  }
  lua_pushnil(state);
  return 1;
}

// Object of map entry `entry`, or nullptr.
SlaveObject *object_of_entry(std::uint16_t entry, int &slot)
{
  for (std::size_t i = 0; i < s_slaves.count(); ++i)
  {
    SlaveObject *o = s_slaves.at(i);
    if (o->entry == entry)
    {
      slot = s_slaves.key_at(i);
      return o;
    }
  }
  return nullptr;
}

// Takes the entries a master wrote (at most one pass over the map): Value from the registers, OnValueChange when it
// changed (Z-538).
void take_writes(lua_State *state)
{
  if (s_port.take == nullptr)
  {
    return;
  }
  std::uint16_t index = 0;
  std::uint16_t regs[4] = {};
  for (std::size_t n = 0; n < s_slaves.count() && s_port.take(index, regs); ++n)
  {
    int slot = -1;
    SlaveObject *o = object_of_entry(index, slot);
    slave::Values values;
    if (o == nullptr || !slave::decode(o->config, regs, values))
    {
      continue;
    }
    for (int i = 0; i < 4; ++i)
    {
      o->regs[i] = regs[i];
    }
    const bool changed = values.value != o->values.value;
    o->values = values;
    if (changed)
    {
      grenton::runtime::raise_event(state, slot, slave::kOnValueChange);
    }
  }
}

// Builds the map of every usable object (InitialValue applied to new ones, the registers of the current value) and
// hands it to the port; false when it could not (no memory, port refused).  Outside the slave role the port is told
// to end it.
bool publish()
{
  if (s_port.publish == nullptr)
  {
    return true;
  }
  if (!modbus_slave_mode())
  {
    return s_port.publish(nullptr, nullptr, 0);
  }
  const std::size_t n = s_slaves.count();
  modbus_rtu::SlaveRegister *map = n != 0 ? new (std::nothrow) modbus_rtu::SlaveRegister[n] : nullptr;
  if (n != 0 && map == nullptr)
  {
    return false;
  }
  std::uint16_t used = 0;
  for (std::size_t i = 0; i < n; ++i)
  {
    SlaveObject &o = *s_slaves.at(i);
    o.entry = -1;
    double v = 0;
    if (!o.started)
    {
      // An InitialValue that is no number or does not fit leaves Value 0 (Z-538).
      o.started = true;
      if (!slave::parse_value(o.config.initial_value, v) || !store_value(o, v))
      {
        store_value(o, 0);
      }
    }
    else if (!store_value(o, o.values.value))
    {
      // The value does not fit a changed format: the registers start from 0.
      store_value(o, 0);
    }
    if (slave::entry_of(o.config, map[used]))
    {
      for (int k = 0; k < 4; ++k)
      {
        map[used].regs[k] = o.regs[k];
      }
      o.entry = used;
      ++used;
    }
  }
  const modbus_rtu::SerialParams serial = slave::serial_params(*s_config.at(0));
  const bool ok = s_port.publish(&serial, map, used);
  delete[] map;
  return ok;
}

// Reset callback (new script): blocks freed; the next step publishes the new script's map (or ends the slave role).
void reset_slaves()
{
  s_slaves.clear();
  s_config.clear();
  s_dirty = true;
}

} // namespace

// Copies the port.
void set_slave_port(const SlavePort &port)
{
  s_port = port;
  s_dirty = true;
}

// A ModbusSlaveConfigRTU object exists.
bool modbus_slave_mode()
{
  return s_config.count() != 0;
}

// Writes first (they belong to the map the port holds), then a pending publish.
void modbus_slave_step(lua_State *state)
{
  if (modbus_slave_mode())
  {
    take_writes(state);
  }
  if (s_dirty)
  {
    s_dirty = !publish();
  }
}

// The slave pass with an unpublished map and in the slave role.
std::uint32_t modbus_slave_due_left_ms(std::uint32_t slave_pass_ms)
{
  return s_dirty || modbus_slave_mode() ? slave_pass_ms : UINT32_MAX;
}

// First slave object in creation order with slave::needs_emergency.
int modbus_slave_emergency_slot()
{
  for (std::size_t i = 0; i < s_slaves.count(); ++i)
  {
    if (slave::needs_emergency(s_slaves.at(i)->config))
    {
      return s_slaves.key_at(i);
    }
  }
  return -1;
}

// Registers class 202 with the generated table, its pool check and its reset.
bool register_modbus_slave_config()
{
  if (!indexes_ready())
  {
    return false;
  }
  const grenton::runtime::ClassPlugin plugin{
      .class_id = gen_cfg::kClassId,
      .name = gen_cfg::kName,
      .features = gen_cfg::kFeatures,
      .feature_count = gen_cfg::kFeaturesCount,
      .write_results = &write_config,
      .construct = &construct_config,
      .push_results = &push_config,
      .reserve = &reserve_config,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_reset(&reset_slaves);
}

// Registers class 204 with the generated table and its object hooks (the reset is the one of class 202).
bool register_modbus_slave_rtu()
{
  if (!indexes_ready())
  {
    return false;
  }
  const grenton::runtime::ClassPlugin plugin{
      .class_id = gen_rtu::kClassId,
      .name = gen_rtu::kName,
      .features = gen_rtu::kFeatures,
      .feature_count = gen_rtu::kFeaturesCount,
      .write_results = &write_slave,
      .execute = &execute_slave,
      .construct = &construct_slave,
      .push_results = &push_slave,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_reset(&reset_slaves);
}

} // namespace gate_objects

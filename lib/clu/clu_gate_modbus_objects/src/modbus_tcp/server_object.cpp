// Purpose: GATE ModbusServer object (class 206 of CLU_GATE_MODBUS, object_modbus_server_v1.xml,
// docs/gate-modbus/modbus.md 8.3-8.4): the ModbusSlaveRTU object logic (modbus_slave/slave_model.h) on a TCP port.
// The Lua side (Port, the slave setters, getters, SetValue), the register map of the objects and the serve of one
// request ADU, which the firmware calls from the grenton task for each request a listener's connection received.
//
// State: one block per object, taken by OBJECT:new (object_table, on demand) and freed on every script load.  The
// map is one array of entries grouped by Port (creation order inside a group), with its write queue and the port of
// each entry, in one block of the firmware allocator taken when it is rebuilt (`s_dirty`: new object, configuration
// change, script load) and freed on the load; a request is served by a SlaveMap over the entries of its port, the
// entries a master wrote become Value with OnValueChange right after it.  Only from the grenton task (and the main
// thread of a native test).

// <climits> before lua.hpp: ESP <limits.h> is missing LLONG_MAX which Lua 5.3 requires.
#include <climits>

#include "lua.hpp"

#include "gate_modbus_objects.h"

#include "class_catalog.h"
#include "gate_tables.h"
#include "modbus_master/master_core.h"
#include "modbus_slave/slave_model.h"
#include "modbus_tcp.h"
#include "modbus_tcp/tcp_model.h"
#include "object_table.h"

#include <cstdint>
#include <new>

namespace gate_objects
{
namespace
{

namespace gen = grenton::gen::object_modbus_server_v1;

// One ModbusServer object: configuration, Port, value and its entry in the map (-1 = not in the map).
struct ServerObject
{
  slave::Config config;
  std::uint16_t port = modbus_tcp::kDefaultPort;
  slave::Values values;
  std::uint16_t regs[4] = {};
  std::int32_t entry = -1;
  bool started = false; // InitialValue applied (first map build after the load)
};

// Name of the map block on the memory page.
constexpr const char *kMapBlock = "modbus server map";
// The queue and port arrays follow the entries in the same block.
static_assert(alignof(modbus_rtu::SlaveRegister) >= alignof(std::uint16_t) &&
                  sizeof(modbus_rtu::SlaveRegister) % alignof(std::uint16_t) == 0,
              "uint16_t arrays after the entries must be aligned");

// The register map in one block: entries grouped by port, the write queue of each group and the port of each entry.
struct Map
{
  void *block = nullptr;
  std::size_t bytes = 0;
  modbus_rtu::SlaveRegister *entries = nullptr;
  std::uint16_t *queue = nullptr;
  std::uint16_t *ports = nullptr;
  std::uint16_t count = 0;
};

object_table::ObjectTable<ServerObject> s_servers{"modbus server",
                                                  static_cast<std::size_t>(grenton::runtime::kVmSlotCap)};
Map s_map;
// The map differs from the objects (new object, configuration change, load) and is rebuilt before its next use.
bool s_dirty = true;
bool s_map_failed = false;

// True when every index the class serves matches the generated table.
bool indexes_ready()
{
  const int need[] = {tcp::kPort,         slave::kDeviceAddress, slave::kRegisterAddress, slave::kRegisterType,
                      slave::kDataType,   slave::kDataWidth,     slave::kEndianness,      slave::kInitialValue,
                      slave::kValue,      slave::kRawValue};
  std::size_t found = 0;
  for (const int index : need)
  {
    for (std::size_t i = 0; i < gen::kFeaturesCount; ++i)
    {
      found += gen::kFeatures[i].index == index ? 1u : 0u;
    }
  }
  return found == sizeof need / sizeof need[0] && found == gen::kFeaturesCount && gen::kEventsCount == 1;
}

// Frees the map block.
void free_map()
{
  object_table::release_block(s_map.block, s_map.bytes, kMapBlock);
  s_map = {};
}

// One block for `n` entries with their queue and ports (the firmware allocator: PSRAM on openClu); false without
// memory.
bool allocate_map(Map &m, std::size_t n)
{
  m.bytes = n * (sizeof(modbus_rtu::SlaveRegister) + 2 * sizeof(std::uint16_t));
  m.block = object_table::allocate_block(m.bytes, kMapBlock);
  if (m.block == nullptr)
  {
    return false;
  }
  m.entries = static_cast<modbus_rtu::SlaveRegister *>(m.block);
  for (std::size_t i = 0; i < n; ++i)
  {
    new (&m.entries[i]) modbus_rtu::SlaveRegister();
  }
  // Both uint16_t arrays follow the entries (aligned, see the static_assert above).
  m.queue = reinterpret_cast<std::uint16_t *>(m.entries + n);
  m.ports = m.queue + n;
  return true;
}

// Stores `v` into object `o`: registers and values; false (unchanged) when the value does not fit the format.
bool store_value(ServerObject &o, double v)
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

// Registers of object `o` at the map build: InitialValue at the first build after the load (a text that is not a
// number or does not fit leaves 0, as ModbusSlaveRTU, Z-538), then the current value (0 when it no longer fits).
void prepare_value(ServerObject &o)
{
  double v = 0;
  if (!o.started)
  {
    o.started = true;
    if (!slave::parse_value(o.config.initial_value, v) || !store_value(o, v))
    {
      store_value(o, 0);
    }
  }
  else if (!store_value(o, o.values.value))
  {
    store_value(o, 0);
  }
}

// Appends the usable objects of `port` (creation order) to `m` from index `used`; returns the new count.
std::uint16_t append_port(Map &m, std::uint16_t used, std::uint16_t port)
{
  for (std::size_t i = 0; i < s_servers.count(); ++i)
  {
    ServerObject &o = *s_servers.at(i);
    if (o.port != port || o.entry != -2)
    {
      continue;
    }
    o.entry = -1;
    if (slave::entry_of(o.config, m.entries[used]))
    {
      for (int k = 0; k < 4; ++k)
      {
        m.entries[used].regs[k] = o.regs[k];
      }
      m.ports[used] = port;
      o.entry = used;
      ++used;
    }
  }
  return used;
}

// Builds the map of every usable object grouped by port; false without memory (the old map is freed, every request
// goes unanswered until a build succeeds).
bool rebuild()
{
  free_map();
  const std::size_t n = s_servers.count();
  if (n == 0)
  {
    return true;
  }
  Map m;
  if (!allocate_map(m, n))
  {
    return false;
  }
  // -2 marks an object not yet placed in its group.
  for (std::size_t i = 0; i < n; ++i)
  {
    ServerObject &o = *s_servers.at(i);
    prepare_value(o);
    o.entry = -2;
  }
  std::uint16_t used = 0;
  for (std::size_t i = 0; i < n; ++i)
  {
    const ServerObject &o = *s_servers.at(i);
    if (o.entry == -2)
    {
      used = append_port(m, used, o.port);
    }
  }
  m.count = used;
  s_map = m;
  return true;
}

// Rebuilds a dirty map; false when the map is not usable.
bool map_ready()
{
  if (s_dirty)
  {
    s_map_failed = !rebuild();
    s_dirty = s_map_failed;
  }
  return !s_map_failed;
}

// Object of map entry `entry` and its slot, or nullptr.
ServerObject *object_of_entry(std::uint16_t entry, int &slot)
{
  for (std::size_t i = 0; i < s_servers.count(); ++i)
  {
    ServerObject *o = s_servers.at(i);
    if (o->entry == entry)
    {
      slot = s_servers.key_at(i);
      return o;
    }
  }
  return nullptr;
}

// Takes every entry `map` (the group starting at `first`) queued: Value from the registers, OnValueChange when it
// changed (as ModbusSlaveRTU, Z-538).
void take_writes(lua_State *state, modbus_rtu::SlaveMap &map, std::uint16_t first)
{
  std::uint16_t index = 0;
  std::uint16_t regs[4] = {};
  while (map.take(index, regs))
  {
    int slot = -1;
    ServerObject *o = object_of_entry(static_cast<std::uint16_t>(first + index), slot);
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

// ClassPlugin::construct: takes the block with the ModbusServer defaults; the map is rebuilt before its next use.
void construct(lua_State *, int slot)
{
  if (s_servers.find(slot) == nullptr)
  {
    ServerObject *o = s_servers.find_or_create(slot);
    if (o != nullptr)
    {
      o->config = tcp::server_defaults();
    }
  }
  s_dirty = true;
}

// ClassPlugin::push_results: Port, configuration, Value and RawValue; -1 for InitialValue (set only) and objects
// without a block.
int push_results(lua_State *state, int index)
{
  const ServerObject *o = s_servers.find(grenton::runtime::self_slot(state));
  double v = 0;
  if (o == nullptr || index == slave::kInitialValue)
  {
    return -1;
  }
  if (index == tcp::kPort)
  {
    lua_pushinteger(state, o->port);
    return 1;
  }
  if (index == slave::kValue || index == slave::kRawValue)
  {
    master::push_number(state, index == slave::kValue ? o->values.value : o->values.raw);
    return 1;
  }
  if (!slave::get_number(o->config, index, v))
  {
    return -1;
  }
  master::push_number(state, v);
  return 1;
}

// ClassPlugin::write_results: Port 1-65535 and the slave setters of features 2-9 take values of the OM range and
// change nothing otherwise; a change rebuilds the map (InitialValue is used at the first build only).  Pushes nil;
// -1 for Value and RawValue (get only).
int write_results(lua_State *state, int index)
{
  ServerObject *o = s_servers.find(grenton::runtime::self_slot(state));
  if (o == nullptr || index > slave::kInitialValue)
  {
    return -1;
  }
  bool changed = false;
  if (index == tcp::kPort)
  {
    changed = tcp::set_port(o->port, static_cast<double>(luaL_checknumber(state, 3)));
  }
  else if (index == slave::kInitialValue)
  {
    slave::set_text(o->config, index, luaL_checkstring(state, 3));
  }
  else
  {
    changed = slave::set_number(o->config, index, static_cast<double>(luaL_checknumber(state, 3)));
  }
  s_dirty = s_dirty || changed;
  lua_pushnil(state);
  return 1;
}

// ClassPlugin::execute: SetValue (0) with a number or numeric text stores the value and its registers in the map; a
// value that does not fit is ignored and SetValue fires no OnValueChange (as ModbusSlaveRTU, Z-538).  Pushes nil.
int execute(lua_State *state)
{
  const int method = static_cast<int>(luaL_checkinteger(state, 2));
  ServerObject *o = s_servers.find(grenton::runtime::self_slot(state));
  double v = 0;
  const char *text = lua_type(state, 3) == LUA_TNUMBER || lua_type(state, 3) == LUA_TSTRING
                         ? lua_tostring(state, 3)
                         : nullptr;
  if (o != nullptr && method == slave::kSetValue && slave::parse_value(text, v) && store_value(*o, v) &&
      !s_dirty && o->entry >= 0 && o->entry < s_map.count)
  {
    for (int k = 0; k < 4; ++k)
    {
      s_map.entries[o->entry].regs[k] = o->regs[k];
    }
  }
  lua_pushnil(state);
  return 1;
}

// Reset callback (new script): blocks and map freed; the next use rebuilds the new script's map.
void reset_servers()
{
  free_map();
  s_servers.clear();
  s_dirty = true;
  s_map_failed = false;
}

} // namespace

// A dirty map is rebuilt on the step, so InitialValue reaches Value soon after the load even without a request.
void modbus_server_step()
{
  if (s_servers.count() != 0)
  {
    map_ready();
  }
}

// The server pass while objects exist.
std::uint32_t modbus_server_due_left_ms(std::uint32_t server_pass_ms)
{
  return s_servers.count() != 0 ? server_pass_ms : UINT32_MAX;
}

// First ModbusServer object in creation order with slave::needs_emergency.
int modbus_server_emergency_slot()
{
  for (std::size_t i = 0; i < s_servers.count(); ++i)
  {
    if (slave::needs_emergency(s_servers.at(i)->config))
    {
      return s_servers.key_at(i);
    }
  }
  return -1;
}

// Distinct ports in creation order.
std::size_t modbus_server_ports(std::uint16_t *out, std::size_t cap)
{
  std::size_t n = 0;
  for (std::size_t i = 0; i < s_servers.count(); ++i)
  {
    const std::uint16_t port = s_servers.at(i)->port;
    bool seen = false;
    for (std::size_t k = 0; k < n && !seen; ++k)
    {
      seen = out[k] == port;
    }
    if (!seen && n < cap)
    {
      out[n++] = port;
    }
  }
  return n;
}

// The group of `port` served through a SlaveMap over its entries; the writes taken right after.
bool modbus_server_serve(lua_State *state, std::uint16_t port, std::uint8_t *buf, std::size_t len,
                         std::uint8_t *out, std::size_t cap, std::size_t &out_len)
{
  out_len = 0;
  if (!map_ready())
  {
    return false;
  }
  std::uint16_t first = 0;
  while (first < s_map.count && s_map.ports[first] != port)
  {
    ++first;
  }
  std::uint16_t end = first;
  while (end < s_map.count && s_map.ports[end] == port)
  {
    ++end;
  }
  if (first == end)
  {
    return false;
  }
  modbus_rtu::SlaveMap map;
  map.init(s_map.entries + first, s_map.queue + first, static_cast<std::uint16_t>(end - first));
  std::uint8_t exception = 0;
  const modbus_rtu::ServeResult r = modbus_tcp::serve(map, buf, len, out, cap, out_len, exception);
  take_writes(state, map, first);
  return r == modbus_rtu::ServeResult::Reply;
}

// Last build result.
bool modbus_server_map_failed()
{
  return s_map_failed;
}

// Registers class 206 with the generated table, its object hooks and its reset.
bool register_modbus_server()
{
  if (!indexes_ready())
  {
    return false;
  }
  const grenton::runtime::ClassPlugin plugin{
      .class_id = gen::kClassId,
      .name = gen::kName,
      .features = gen::kFeatures,
      .feature_count = gen::kFeaturesCount,
      .write_results = &write_results,
      .execute = &execute,
      .construct = &construct,
      .push_results = &push_results,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_reset(&reset_servers);
}

} // namespace gate_objects

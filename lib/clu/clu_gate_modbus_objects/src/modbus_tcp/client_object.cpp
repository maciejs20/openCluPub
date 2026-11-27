// Purpose: GATE ModbusClient object (class 205 of CLU_GATE_MODBUS, object_modbus_client_v1.xml,
// docs/gate-modbus/modbus.md 4-7 and 8.4): the ModbusRTU object logic (modbus_master/master_core.h) with a TCP
// transport.  The Lua side (SocketAddress, the register setters mapped onto the ModbusRTU indices, getters, ReadValue /
// WriteValue) and the client part of modbus_tcp_step().
//
// State: one block per object, taken by OBJECT:new (object_table, on demand) and freed on every script load.  Each
// object has at most one transaction in flight (its own ticket); the firmware port runs one transaction per server
// connection at a time and answers Full for another one (retried on the next step).  Objects are started in turn from
// the one after the last started (Z-532).  ReadValue / WriteValue that wait park the calling coroutine (park_poll)
// like ModbusRTU.
// Only from the grenton task (and the main thread of a native test).

// <climits> before lua.hpp: ESP <limits.h> is missing LLONG_MAX which Lua 5.3 requires.
#include <climits>

#include "lua.hpp"

#include "gate_modbus_objects.h"

#include "class_catalog.h"
#include "gate_tables.h"
#include "modbus_master/master_core.h"
#include "modbus_tcp.h"
#include "modbus_tcp/tcp_model.h"
#include "object_table.h"

#include <cmath>
#include <cstdint>

namespace gate_objects
{
namespace
{

namespace gen = grenton::gen::object_modbus_client_v1;
using rtu::Action;

// Continuation context: the slot times two plus the kind of wait.
constexpr lua_KContext kWaitWrite = 1;

// One ModbusClient object: the shared master state, the SocketAddress and the transaction in flight.
struct ClientObject
{
  master::State master;
  char address[tcp::kAddressCap] = {};
  bool in_flight = false;
  Action action = Action::None;
  std::uint32_t ticket = 0;
  rtu::Decoded after; // the state a successful write leaves
};

object_table::ObjectTable<ClientObject> s_clients{"modbus client",
                                                  static_cast<std::size_t>(grenton::runtime::kVmSlotCap)};
TcpPort s_port;
std::size_t s_cursor = 0;

// True when every index the plugin serves matches the generated table: SocketAddress and the mapped register
// features.
bool indexes_ready()
{
  std::size_t found = 0;
  for (std::size_t i = 0; i < gen::kFeaturesCount; ++i)
  {
    const int index = gen::kFeatures[i].index;
    found += index == tcp::kSocketAddress || tcp::rtu_index(index) >= 0 ? 1u : 0u;
  }
  constexpr std::size_t kClientFeatures = 20;
  return found == gen::kFeaturesCount && found == kClientFeatures && gen::kEventsCount == 4;
}

// True while object `slot` still has a transfer of the waited kind pending or in flight.
bool still_busy(int slot, bool write)
{
  const ClientObject *o = s_clients.find(slot);
  if (o == nullptr)
  {
    return false;
  }
  const bool flying = o->in_flight && o->action == (write ? Action::Write : Action::Read);
  return flying || (write ? o->master.pending.write : o->master.pending.read);
}

// Continuation of a waiting ReadValue / WriteValue: parks again while the transfer is not done, then returns nil.
int wait_cont(lua_State *state, int, lua_KContext ctx)
{
  const int slot = static_cast<int>(ctx / 2);
  const bool write = (ctx % 2) == kWaitWrite;
  if (still_busy(slot, write))
  {
    grenton::runtime::park_poll(state, slot);
    return lua_yieldk(state, 0, ctx, &wait_cont);
  }
  lua_pushnil(state);
  return 1;
}

// Starts transfer `a` of object `o` (`slot`): built and submitted, or ended at once (-6 unusable request or
// SocketAddress, -7 no socket); a busy connection leaves it pending.
void begin(lua_State *state, int slot, ClientObject &o, Action a, std::uint32_t now_ms)
{
  master::take_pending(o.master.pending, a, now_ms);
  TcpJob job;
  rtu::Decoded after;
  if (!master::build(o.master, a, job.request, after, true) ||
      !modbus_tcp::parse_socket_address(o.address, job.ip, job.port))
  {
    master::complete(state, slot, o.master, a, rtu::kErrInvalidState, after);
    return;
  }
  job.timeout_ms = o.master.config.timeout_ms;
  std::uint32_t ticket = 0;
  const modbus_rtu::SubmitResult r =
      s_port.submit != nullptr ? s_port.submit(job, ticket) : modbus_rtu::SubmitResult::NoBus;
  if (r == modbus_rtu::SubmitResult::Ok)
  {
    o.in_flight = true;
    o.action = a;
    o.ticket = ticket;
    o.after = after;
    return;
  }
  if (r == modbus_rtu::SubmitResult::Full)
  {
    master::restore_pending(o.master.pending, a);
    return;
  }
  const std::int16_t code = r == modbus_rtu::SubmitResult::NoBus ? rtu::kErrConnection : rtu::kErrInvalidState;
  master::complete(state, slot, o.master, a, code, after);
}

// Takes the result of the transaction of `o` (`slot`) when it is done.
void take_result(lua_State *state, int slot, ClientObject &o)
{
  modbus_rtu::Result result;
  const modbus_rtu::TakeResult t =
      s_port.take != nullptr ? s_port.take(o.ticket, result) : modbus_rtu::TakeResult::Unknown;
  if (t == modbus_rtu::TakeResult::Pending)
  {
    return;
  }
  if (t == modbus_rtu::TakeResult::Unknown)
  {
    // The port lost the ticket: like a connection that failed.
    result.error = modbus_rtu::TxError::Aborted;
  }
  o.in_flight = false;
  master::finish(state, slot, o.master, o.action, result, o.after);
}

// ClassPlugin::construct: takes the object's block with the ModbusClient defaults; the initial transfer is pending.
void construct(lua_State *, int slot)
{
  ClientObject *o = s_clients.find(slot);
  if (o == nullptr)
  {
    o = s_clients.find_or_create(slot);
    if (o != nullptr)
    {
      o->master.config = tcp::client_defaults();
    }
  }
}

// ClassPlugin::push_results: SocketAddress, then the ModbusRTU getters by the mapped index; -1 for InitialValue and
// objects without a block.
int push_results(lua_State *state, int index)
{
  const ClientObject *o = s_clients.find(grenton::runtime::self_slot(state));
  if (o == nullptr)
  {
    return -1;
  }
  if (index == tcp::kSocketAddress)
  {
    lua_pushstring(state, o->address);
    return 1;
  }
  const int mapped = tcp::rtu_index(index);
  return mapped < 0 ? -1 : master::push_feature(state, o->master, mapped);
}

// ClassPlugin::write_results: SocketAddress (a text that fits is stored), then the ModbusRTU setters by the mapped
// index (OM ranges, others change nothing).  Pushes nil; -1 for the get-only features.
int write_results(lua_State *state, int index)
{
  ClientObject *o = s_clients.find(grenton::runtime::self_slot(state));
  if (o == nullptr)
  {
    return -1;
  }
  if (index == tcp::kSocketAddress)
  {
    tcp::set_address(o->address, luaL_checkstring(state, 3));
    lua_pushnil(state);
    return 1;
  }
  const int mapped = tcp::rtu_index(index);
  return mapped < 0 ? -1 : master::write_feature(state, o->master, mapped);
}

// Parks the caller of ReadValue / WriteValue until its transfer is done when it has to wait and can yield; else nil.
int wait_or_return(lua_State *state, int slot, bool write, bool waits)
{
  if (waits && grenton::runtime::can_yield(state))
  {
    const lua_KContext ctx = static_cast<lua_KContext>(slot) * 2 + (write ? kWaitWrite : 0);
    grenton::runtime::park_poll(state, slot);
    return lua_yieldk(state, 0, ctx, &wait_cont);
  }
  lua_pushnil(state);
  return 1;
}

// ClassPlugin::execute: ReadValue (0) and WriteValue (1, value as number or numeric text; anything else ends with
// ErrorCode -6) queue their transfer and wait as rtu::read_waits / rtu::write_waits say (as ModbusRTU).  Other
// numbers: nil.
int execute(lua_State *state)
{
  const int method = static_cast<int>(luaL_checkinteger(state, 2));
  const int slot = grenton::runtime::self_slot(state);
  ClientObject *o = s_clients.find(slot);
  if (o == nullptr || (method != rtu::kReadValue && method != rtu::kWriteValue))
  {
    lua_pushnil(state);
    return 1;
  }
  if (method == rtu::kReadValue)
  {
    o->master.pending.read = true;
    return wait_or_return(state, slot, false,
                          rtu::read_waits(grenton::runtime::has_event_handler(state, slot, rtu::kOnValueRead)));
  }
  int is_number = 0;
  const lua_Number v = lua_tonumberx(state, 3, &is_number);
  o->master.write_value = is_number != 0 ? static_cast<double>(v) : std::nan("");
  o->master.pending.write = true;
  const bool waits = rtu::write_waits(grenton::runtime::has_event_handler(state, slot, rtu::kOnValueChange),
                                      grenton::runtime::has_event_handler(state, slot, rtu::kOnValueRead));
  return wait_or_return(state, slot, true, waits);
}

// Reset callback (new script): the transactions in flight withdrawn, blocks freed.
void reset_clients()
{
  for (std::size_t i = 0; i < s_clients.count(); ++i)
  {
    const ClientObject *o = s_clients.at(i);
    if (o->in_flight && s_port.cancel != nullptr)
    {
      s_port.cancel(o->ticket);
    }
  }
  s_cursor = 0;
  s_clients.clear();
}

} // namespace

// Copies the port.
void set_tcp_port(const TcpPort &port)
{
  s_port = port;
}

// Client part of the TCP step: every finished transaction, then every object with work (from the one after the last
// started), then the ModbusServer part.
void modbus_tcp_step(lua_State *state, std::uint32_t now_ms)
{
  const std::size_t n = s_clients.count();
  for (std::size_t i = 0; i < n; ++i)
  {
    ClientObject *o = s_clients.at(i);
    if (o->in_flight)
    {
      take_result(state, s_clients.key_at(i), *o);
    }
  }
  const std::size_t start = s_cursor;
  for (std::size_t k = 0; k < n; ++k)
  {
    const std::size_t i = (start + k) % n;
    ClientObject *o = s_clients.at(i);
    if (o->in_flight)
    {
      continue;
    }
    const Action a = rtu::next_action(o->master.config, o->master.pending, now_ms);
    if (a != Action::None)
    {
      s_cursor = (i + 1) % n;
      begin(state, s_clients.key_at(i), *o, a, now_ms);
    }
  }
  modbus_server_step();
}

// The earliest of the server part, the due clients and the in-flight pass; never below the in-flight pass while a
// client transaction runs.
std::uint32_t modbus_tcp_due_left_ms(std::uint32_t now_ms, std::uint32_t in_flight_ms, std::uint32_t server_pass_ms)
{
  std::uint32_t left = modbus_server_due_left_ms(server_pass_ms);
  bool flying = false;
  for (std::size_t i = 0; i < s_clients.count(); ++i)
  {
    const ClientObject *o = s_clients.at(i);
    flying = flying || o->in_flight;
    const std::uint32_t l = o->in_flight ? in_flight_ms : rtu::due_left_ms(o->master.config, o->master.pending, now_ms);
    left = l < left ? l : left;
  }
  // A due object whose connection carries another transaction is retried at the in-flight pace, not in a busy loop.
  return flying && left < in_flight_ms ? in_flight_ms : left;
}

// First client with float 16/48, else the first such server object.
int modbus_tcp_emergency_slot()
{
  for (std::size_t i = 0; i < s_clients.count(); ++i)
  {
    if (rtu::needs_emergency(s_clients.at(i)->master.config))
    {
      return s_clients.key_at(i);
    }
  }
  return modbus_server_emergency_slot();
}

// Registers class 205 with the generated table, its object hooks and its reset.
bool register_modbus_client()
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
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_reset(&reset_clients);
}

} // namespace gate_objects

// Purpose: GATE ModbusRTU object (class 203 of CLU_GATE_MODBUS, object_modbus_rtu_v1.xml, docs/gate-modbus/modbus.md
// sections 4-7): the Lua side (setters with the OM ranges, getters, ReadValue / WriteValue) and the transaction
// pump modbus_step() that the firmware calls every grenton loop pass.  The decisions are in rtu_model.h, the object
// logic shared with ModbusClient (205) in modbus_master/master_core.h.
//
// State: one block per object, taken by OBJECT:new (object_table, on demand) and freed on every script load; no pool
// of its own (A-65).  At most one transaction of all objects is in flight (`s_flight`); the objects are served in
// turn from the one after the last served (Z-532).  ReadValue / WriteValue that wait for their transfer park the
// calling coroutine (park_poll) and are resumed by the Vm every loop pass until their object has no such transfer
// pending or in flight.
// Only from the grenton task (and the main thread of a native test).

// <climits> before lua.hpp: ESP <limits.h> is missing LLONG_MAX which Lua 5.3 requires.
#include <climits>

#include "lua.hpp"

#include "gate_modbus_objects.h"

#include "class_catalog.h"
#include "gate_tables.h"
#include "modbus_master/master_core.h"
#include "modbus_rtu/rtu_model.h"
#include "object_table.h"

#include <cmath>
#include <cstdint>

namespace gate_objects
{
namespace
{

namespace gen = grenton::gen::object_modbus_rtu_v1;
using rtu::Action;

// ModbusMasterFrameSpace of the GATE CLU object (fv578 XML feature 27) and the class of that object.
constexpr int kGateFrameSpace = 27;
constexpr int kGateCluClass = 0;
// Owner number of the GATE jobs on the bus queue (the Modbus channel plugin is 1 and does not run in GATE mode).
constexpr std::uint8_t kGateOwner = 2;
// Continuation context: the slot times two plus the kind of wait.
constexpr lua_KContext kWaitWrite = 1;

// One ModbusRTU object: the shared master state (configuration, value state, pending work).
using RtuObject = master::State;

// The transaction in flight.
struct Flight
{
  bool active = false;
  int slot = -1;
  std::uint32_t ticket = 0;
  Action action = Action::None;
  rtu::Decoded after; // the state a successful write leaves
};

object_table::ObjectTable<RtuObject> s_objects{"modbus rtu", static_cast<std::size_t>(grenton::runtime::kVmSlotCap)};
ModbusPort s_port;
Flight s_flight;
std::size_t s_cursor = 0;

// True when every index the plugin serves matches the generated table.
bool indexes_ready()
{
  const int need[] = {rtu::kSpeed,          rtu::kParity,        rtu::kStopBits,      rtu::kDeviceAddress,
                      rtu::kResponseTimeout, rtu::kRefreshInterval, rtu::kRegisterAddress, rtu::kRegisterType,
                      rtu::kAlwaysWriteMultiple, rtu::kInputOutputCount, rtu::kDataType, rtu::kDataWidth,
                      rtu::kEndianness,    rtu::kBitFieldWidth, rtu::kBitFieldPosition, rtu::kDivisor,
                      rtu::kInitialValueAccess, rtu::kInitialValue, rtu::kValue,     rtu::kRawValue,
                      rtu::kIsValueValid,  rtu::kErrorCode};
  std::size_t found = 0;
  for (const int index : need)
  {
    for (std::size_t i = 0; i < gen::kFeaturesCount; ++i)
    {
      found += gen::kFeatures[i].index == index ? 1u : 0u;
    }
  }
  return found == sizeof need / sizeof need[0] && gen::kFeaturesCount == found && gen::kEventsCount == 4;
}

// ModbusMasterFrameSpace of the GATE CLU object of the script; 0 without one.
std::uint8_t frame_space(lua_State *state)
{
  int slot = -1;
  std::int64_t chars = 0;
  if (grenton::runtime::collect_class_slots(state, kGateCluClass, &slot, 1) != 1 ||
      !grenton::runtime::read_int_feature(state, slot, kGateFrameSpace, chars) || chars < 0)
  {
    return 0;
  }
  return static_cast<std::uint8_t>(chars);
}

// True while object `slot` still has a transfer of the waited kind pending or in flight.
bool still_busy(int slot, bool write)
{
  const RtuObject *o = s_objects.find(slot);
  if (o == nullptr)
  {
    return false;
  }
  const bool flying = s_flight.active && s_flight.slot == slot &&
                      s_flight.action == (write ? Action::Write : Action::Read);
  return flying || (write ? o->pending.write : o->pending.read);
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

// Starts transfer `a` of object `o` (`slot`): built and submitted, or ended at once (-6 unusable, -7 no bus);
// a full bus queue leaves it pending.
void begin(lua_State *state, int slot, RtuObject &o, Action a, std::uint32_t now_ms)
{
  master::take_pending(o.pending, a, now_ms);
  modbus_rtu::Job job;
  rtu::Decoded after;
  if (!master::build(o, a, job.request, after))
  {
    master::complete(state, slot, o, a, rtu::kErrInvalidState, after);
    return;
  }
  job.owner = kGateOwner;
  job.timeout_ms = o.config.timeout_ms;
  job.serial = rtu::serial_params(o.config);
  job.frame_space_chars = frame_space(state);
  std::uint32_t ticket = 0;
  const modbus_rtu::SubmitResult r =
      s_port.submit != nullptr ? s_port.submit(job, ticket) : modbus_rtu::SubmitResult::NoBus;
  if (r == modbus_rtu::SubmitResult::Ok)
  {
    s_flight = Flight{true, slot, ticket, a, after};
    return;
  }
  if (r == modbus_rtu::SubmitResult::Full)
  {
    master::restore_pending(o.pending, a);
    return;
  }
  // NoBus: no enabled RS485 bus (Z-551); Invalid: the request is outside the Modbus limits.
  const std::int16_t code = r == modbus_rtu::SubmitResult::NoBus ? rtu::kErrConnection : rtu::kErrInvalidState;
  master::complete(state, slot, o, a, code, after);
}

// Takes the result of the transaction in flight; false while it is still pending.
bool take_flight(lua_State *state)
{
  modbus_rtu::Result result;
  const modbus_rtu::TakeResult t =
      s_port.take != nullptr ? s_port.take(s_flight.ticket, result) : modbus_rtu::TakeResult::Unknown;
  if (t == modbus_rtu::TakeResult::Pending)
  {
    return false;
  }
  if (t == modbus_rtu::TakeResult::Unknown)
  {
    // The bus dropped the ticket (switched off): like an aborted transaction (Z-551).
    result.error = modbus_rtu::TxError::Aborted;
  }
  const Flight f = s_flight;
  s_flight = {};
  RtuObject *o = s_objects.find(f.slot);
  if (o == nullptr)
  {
    return true;
  }
  master::finish(state, f.slot, *o, f.action, result, f.after);
  return true;
}

// ClassPlugin::construct: takes the object's block; the initial transfer is pending from now on.
void construct(lua_State *, int slot)
{
  s_objects.find_or_create(slot);
}

// ClassPlugin::push_results: configuration with the readback rules, Divisor ("0" for coils, discrete inputs and
// float), Value, RawValue, IsValueValid, ErrorCode; -1 for InitialValue (set only) and objects without a block.
int push_results(lua_State *state, int index)
{
  const RtuObject *o = s_objects.find(grenton::runtime::self_slot(state));
  return o == nullptr ? -1 : master::push_feature(state, *o, index);
}

// ClassPlugin::write_results: setters of features 0-21 take values of the OM range and change nothing otherwise
// (Z-531, Z-550); a new RefreshInterval starts its period now.  Pushes nil.  -1 for the get-only features.
int write_results(lua_State *state, int index)
{
  RtuObject *o = s_objects.find(grenton::runtime::self_slot(state));
  return o == nullptr ? -1 : master::write_feature(state, *o, index);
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
// ErrorCode -6) queue their transfer and wait as rtu::read_waits / rtu::write_waits say.  Other numbers and the
// slave role: nil.
int execute(lua_State *state)
{
  const int method = static_cast<int>(luaL_checkinteger(state, 2));
  const int slot = grenton::runtime::self_slot(state);
  RtuObject *o = s_objects.find(slot);
  // In the slave role the ModbusRTU objects are ignored (M:5830-5832): no transfer is queued, nothing waits.
  if (o == nullptr || (method != rtu::kReadValue && method != rtu::kWriteValue) || modbus_slave_mode())
  {
    lua_pushnil(state);
    return 1;
  }
  if (method == rtu::kReadValue)
  {
    o->pending.read = true;
    return wait_or_return(state, slot, false,
                          rtu::read_waits(grenton::runtime::has_event_handler(state, slot, rtu::kOnValueRead)));
  }
  int is_number = 0;
  const lua_Number v = lua_tonumberx(state, 3, &is_number);
  o->write_value = is_number != 0 ? static_cast<double>(v) : std::nan("");
  o->pending.write = true;
  const bool waits = rtu::write_waits(grenton::runtime::has_event_handler(state, slot, rtu::kOnValueChange),
                                      grenton::runtime::has_event_handler(state, slot, rtu::kOnValueRead));
  return wait_or_return(state, slot, true, waits);
}

// Reset callback (new script): blocks freed, the transaction in flight withdrawn.
void reset_objects()
{
  if (s_flight.active && s_port.cancel != nullptr)
  {
    s_port.cancel(s_flight.ticket);
  }
  s_flight = {};
  s_cursor = 0;
  s_objects.clear();
}

} // namespace

// Copies the port.
void set_modbus_port(const ModbusPort &port)
{
  s_port = port;
}

// Slave objects first, then the TCP objects (they run beside either RS-485 role, M:5836-5839); in the slave role
// nothing more.  Then the result, then the next object with work, starting after the last one served.
void modbus_step(lua_State *state, std::uint32_t now_ms)
{
  modbus_slave_step(state);
  modbus_tcp_step(state, now_ms);
  if (modbus_slave_mode())
  {
    return;
  }
  if (s_flight.active && !take_flight(state))
  {
    return;
  }
  const std::size_t n = s_objects.count();
  for (std::size_t k = 0; k < n; ++k)
  {
    const std::size_t i = (s_cursor + k) % n;
    RtuObject *o = s_objects.at(i);
    const Action a = rtu::next_action(o->config, o->pending, now_ms);
    if (a != Action::None)
    {
      s_cursor = (i + 1) % n;
      begin(state, s_objects.key_at(i), *o, a, now_ms);
      return;
    }
  }
}

// First ModbusRTU object in creation order with rtu::needs_emergency, else the first such slave object, else the
// first such TCP object.
int modbus_emergency_slot()
{
  for (std::size_t i = 0; i < s_objects.count(); ++i)
  {
    if (rtu::needs_emergency(s_objects.at(i)->config))
    {
      return s_objects.key_at(i);
    }
  }
  const int slave = modbus_slave_emergency_slot();
  return slave >= 0 ? slave : modbus_tcp_emergency_slot();
}

// Slave and TCP parts, then the in-flight pass, or the earliest due object (none in the slave role).
std::uint32_t modbus_due_left_ms(std::uint32_t now_ms, std::uint32_t in_flight_ms, std::uint32_t slave_pass_ms)
{
  const std::uint32_t own_slave_left = modbus_slave_due_left_ms(slave_pass_ms);
  const std::uint32_t tcp_left = modbus_tcp_due_left_ms(now_ms, in_flight_ms, slave_pass_ms);
  const std::uint32_t slave_left = tcp_left < own_slave_left ? tcp_left : own_slave_left;
  if (modbus_slave_mode())
  {
    return slave_left;
  }
  if (s_flight.active)
  {
    return in_flight_ms < slave_left ? in_flight_ms : slave_left;
  }
  std::uint32_t left = slave_left;
  for (std::size_t i = 0; i < s_objects.count(); ++i)
  {
    const RtuObject *o = s_objects.at(i);
    const std::uint32_t l = rtu::due_left_ms(o->config, o->pending, now_ms);
    left = l < left ? l : left;
  }
  return left;
}

// Registers class 203 with the generated table, its object hooks and its reset.
bool register_modbus_rtu()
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
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_reset(&reset_objects);
}

} // namespace gate_objects

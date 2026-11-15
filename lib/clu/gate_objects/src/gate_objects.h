#pragma once

// Purpose: public API of the CLU_GATE_MODBUS classes (docs/gate-modbus/modbus.md sections 2-7): the GATE CLU object
// (class 0, fv578 table), the GATE Timer (class 6, object_gate_timer_v2.xml), the ModbusRTU master object
// (class 203, object_modbus_rtu_v1.xml), the slave objects ModbusSlaveConfigRTU (202) and ModbusSlaveRTU (204,
// docs/gate-modbus/modbus.md 8), the Modbus TCP objects ModbusClient (205) and ModbusServer (206, docs/gate-modbus/
// modbus.md 8.4), the registration list the firmware passes to clu_registry::register_all(Identity::GateModbus, …),
// and the Modbus ports the firmware lends the objects.
// Threads: register_*, set_start_cause(), set_modbus_port(), set_slave_port() and set_tcp_port() from the grenton task
// (or a native test) before the script load; the plugins, modbus_step(), modbus_due_left_ms() and the ModbusServer
// functions run on the grenton task only.
// Invariants: at most one ModbusRTU transaction of the GATE objects is in flight (the GATE has one RS-485 port);
// while a ModbusSlaveConfigRTU object exists the port is a slave and the ModbusRTU objects start no transaction
// (M:5830-5832); the TCP objects run beside either role (M:5836-5839), each ModbusClient object with at most one
// transaction in flight.

#include <cstddef>
#include <cstdint>

#include "gate_model.h"
#include "modbus_bus.h"
#include "modbus_slave.h"
#include "modbus_tcp.h"

struct lua_State;

namespace gate_objects
{

// Registers the GATE CLU object (class 0) with its tick and reset; false when the catalogue refused it.
bool register_clu();

// Registers the GATE Timer (class 6) with its tick and reset; false when the catalogue refused it.
bool register_timer();

// Registers the ModbusRTU object (class 203) with its reset; false when the catalogue refused it.
bool register_modbus_rtu();

// Registers ModbusSlaveConfigRTU (class 202, at most one object) with its reset; false when the catalogue refused it.
bool register_modbus_slave_config();

// Registers ModbusSlaveRTU (class 204) with its reset; false when the catalogue refused it.
bool register_modbus_slave_rtu();

// Registers ModbusClient (class 205) with its reset; false when the catalogue refused it.
bool register_modbus_client();

// Registers ModbusServer (class 206) with its reset; false when the catalogue refused it.
bool register_modbus_server();

// Registration list of the GATE identity, in registration order.
inline constexpr bool (*kRegistrations[])() = {&register_clu,
                                               &register_timer,
                                               &register_modbus_rtu,
                                               &register_modbus_slave_config,
                                               &register_modbus_slave_rtu,
                                               &register_modbus_client,
                                               &register_modbus_server};
inline constexpr std::size_t kRegistrationCount = sizeof kRegistrations / sizeof kRegistrations[0];

// Cause of the coming script start, read by ResetReason (feature 26) of the GATE CLU object.  The host sets it
// before every script load.
void set_start_cause(StartCause cause);

// RS-485 line of the ModbusRTU objects, given by the firmware (the first enabled RS485 bus of the panel).  submit
// answers NoBus without a usable bus and Full while the bus queue is full (retried on the next step); take answers
// Unknown for a ticket the bus dropped (switched off); cancel withdraws a ticket of an old script.
struct ModbusPort
{
  modbus_rtu::SubmitResult (*submit)(const modbus_rtu::Job &job, std::uint32_t &ticket) = nullptr;
  modbus_rtu::TakeResult (*take)(std::uint32_t ticket, modbus_rtu::Result &out) = nullptr;
  void (*cancel)(std::uint32_t ticket) = nullptr;
};

// Installs the port (a copy); without one every transaction ends with ErrorCode -7 (no bus, Z-551).
void set_modbus_port(const ModbusPort &port);

// Slave side of the RS-485 port, given by the firmware.  publish hands over the slave map: `serial` is the format of
// the slave port, nullptr ends the slave role (the port is a master again); false when the map could not be taken
// (lock busy, no memory: published again on the next step).  set stores the registers of entry `index` (SetValue);
// false when the lock was busy.  take gives the oldest entry a master wrote; false when none.
struct SlavePort
{
  bool (*publish)(const modbus_rtu::SerialParams *serial, const modbus_rtu::SlaveRegister *entries,
                  std::uint16_t count) = nullptr;
  bool (*set)(std::uint16_t index, const std::uint16_t *regs) = nullptr;
  bool (*take)(std::uint16_t &index, std::uint16_t *regs) = nullptr;
};

// Installs the slave port (a copy).  Without one the slave objects keep their values and no master reaches them.
void set_slave_port(const SlavePort &port);

// One Modbus TCP transaction of a ModbusClient object: the server's IPv4 address (host order) and port, the time
// for the connection and the answer, and the request (any unit id 0-255).
struct TcpJob
{
  std::uint32_t ip = 0;
  std::uint16_t port = 0;
  std::uint16_t timeout_ms = 0;
  modbus_rtu::Request request;
};

// TCP side of the ModbusClient objects, given by the firmware.  submit answers Full while the connection to that
// server carries another transaction (retried on the next step), NoBus when no socket is left (ErrorCode -7) and
// Invalid for a request it cannot frame (-6); a connection that fails or closes ends the transaction with
// TxError::Aborted (-7).  take answers Unknown for a ticket it does not know; cancel withdraws a ticket of an old
// script.
struct TcpPort
{
  modbus_rtu::SubmitResult (*submit)(const TcpJob &job, std::uint32_t &ticket) = nullptr;
  modbus_rtu::TakeResult (*take)(std::uint32_t ticket, modbus_rtu::Result &out) = nullptr;
  void (*cancel)(std::uint32_t ticket) = nullptr;
};

// Installs the TCP port (a copy); without one every ModbusClient transaction ends with ErrorCode -7.
void set_tcp_port(const TcpPort &port);

// One step of the TCP objects (part of modbus_step): the results of the ModbusClient transactions in flight, the
// next due ones, and a pending rebuild of the ModbusServer register map.
void modbus_tcp_step(lua_State *state, std::uint32_t now_ms);

// Milliseconds until modbus_tcp_step() has work (part of modbus_due_left_ms): `in_flight_ms` while a ModbusClient
// transaction is in flight, `server_pass_ms` while ModbusServer objects exist (their sockets are polled at that
// pace), the earliest due client otherwise, UINT32_MAX without TCP objects.
std::uint32_t modbus_tcp_due_left_ms(std::uint32_t now_ms, std::uint32_t in_flight_ms, std::uint32_t server_pass_ms);

// Slot of the first ModbusClient, then ModbusServer object with float 16/48 (part of modbus_emergency_slot); -1
// when none.
int modbus_tcp_emergency_slot();

// Distinct Port values of the ModbusServer objects in creation order (at most `cap` written); their number.  The
// firmware keeps one listener per port (Z-538).
std::size_t modbus_server_ports(std::uint16_t *out, std::size_t cap);

// Serves the request ADU `buf` (`len` bytes, exactly one ADU, modbus_tcp::kCrcRoom bytes of room after it) that
// arrived on listener `port` with the ModbusServer objects of that port: a master write becomes Value with
// OnValueChange at once.  True with a reply in `out` (`cap` at least modbus_tcp::kBufferBytes, `out_len` bytes);
// false for no reply (unit id not served, malformed PDU, no object on the port, no memory for the map).
bool modbus_server_serve(lua_State *state, std::uint16_t port, std::uint8_t *buf, std::size_t len,
                         std::uint8_t *out, std::size_t cap, std::size_t &out_len);

// ModbusServer part of modbus_tcp_step(): a pending rebuild of the register map.
void modbus_server_step();

// Milliseconds until the ModbusServer part has work: `server_pass_ms` while ModbusServer objects exist, UINT32_MAX
// otherwise (part of modbus_tcp_due_left_ms).
std::uint32_t modbus_server_due_left_ms(std::uint32_t server_pass_ms);

// Slot of the first ModbusServer object with float 16/48 (part of modbus_tcp_emergency_slot); -1 when none.
int modbus_server_emergency_slot();

// True when the last ModbusServer register map could not be built (no memory; retried on every step).
bool modbus_server_map_failed();

// True while the script has a ModbusSlaveConfigRTU object (the RS-485 port is a slave).
bool modbus_slave_mode();

// Slot of the first ModbusRTU object, then of the first ModbusSlaveRTU object (creation order), whose configuration
// sends the GATE into emergency mode (float with DataWidth 16 or 48, M:6304; for the slave Z-538); -1 when none.
// The firmware asks right after the project load.
int modbus_emergency_slot();

// Slot of the first ModbusSlaveRTU object with float 16/48 (part of modbus_emergency_slot); -1 when none.
int modbus_slave_emergency_slot();

// One step of the Modbus objects at `now_ms`: the slave objects (master writes taken into Value with OnValueChange,
// a changed map published), then, outside the slave role, the ModbusRTU objects: the result of the transaction in
// flight (Value, RawValue, IsValueValid, ErrorCode and events of its object) and the next due transaction.  Every
// grenton loop pass while the scripts run.
void modbus_step(lua_State *state, std::uint32_t now_ms);

// One step of the slave objects (part of modbus_step).
void modbus_slave_step(lua_State *state);

// Milliseconds until modbus_step() has work: 0 with work due, the poll pass while a transaction is in flight
// (`in_flight_ms`), `slave_pass_ms` while the port is a slave (master writes are fetched at that pace) and while
// ModbusServer objects exist (their sockets are polled at that pace), UINT32_MAX without Modbus objects.
std::uint32_t modbus_due_left_ms(std::uint32_t now_ms, std::uint32_t in_flight_ms,
                                 std::uint32_t slave_pass_ms = UINT32_MAX);

// Milliseconds until modbus_slave_step() has work: `slave_pass_ms` with an unpublished map (a refused publish is
// retried at that pace, not in a busy loop) and in the slave role, UINT32_MAX otherwise (part of modbus_due_left_ms).
std::uint32_t modbus_slave_due_left_ms(std::uint32_t slave_pass_ms);

} // namespace gate_objects

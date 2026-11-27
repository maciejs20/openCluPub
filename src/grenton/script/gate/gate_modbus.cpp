// RS-485 line of the GATE ModbusRTU objects (lib/clu/gate_objects, class 203): the port handed to gate_objects is the
// first enabled RS485 bus of openClu (lowest id; the GATE has one RS-485 port), its jobs go through the bounded
// per-bus queue of the RS485 transport (plugins::rs485_submit, PSRAM where the board has it), the cluio task runs
// them and the grenton task takes the results (plugins::rs485_take) in gate_modbus_step().  The slave objects (202,
// 204) publish their register map to the transport (plugins::rs485_slave_*), which serves a master on that bus in the
// cluio task.  The TCP objects (205, 206) get their sockets from gate_modbus_tcp.cpp, stepped here before the
// objects.  Built with the GATE identity only (src/grenton/script/gate/).  Grenton task only.

#include "grenton/script/script.h"

#include <cstdio>

#include "app/app_config.h"
#include "class_catalog.h"
#include "gate_modbus_objects.h"
#include "plugins/plugins.h"

namespace grenton::internal
{
namespace
{

// "No bus" marker of s_ticket_bus.
constexpr std::uint8_t kNoBus = 0xFF;
// Bus of the GATE ticket in flight (the bus chosen at submit; a later bus change does not move it).  Grenton task.
std::uint8_t s_ticket_bus = kNoBus;

// Lowest bus index that is configured and enabled (any state but Off); kNoBus without one.
std::uint8_t first_enabled_bus()
{
  for (std::uint8_t i = 0; i < board_model::kMaxRs485Buses; ++i)
  {
    plugins::Rs485BusView view;
    if (plugins::rs485_view(i, view) && view.state != modbus_rtu::BusState::Off)
    {
      return i;
    }
  }
  return kNoBus;
}

// ModbusPort::submit: queues `job` on the first enabled bus; NoBus without one.
modbus_rtu::SubmitResult submit(const modbus_rtu::Job &job, std::uint32_t &ticket)
{
  const std::uint8_t bus = first_enabled_bus();
  if (bus == kNoBus)
  {
    return modbus_rtu::SubmitResult::NoBus;
  }
  const modbus_rtu::SubmitResult r = plugins::rs485_submit(bus, job, ticket);
  if (r == modbus_rtu::SubmitResult::Ok)
  {
    s_ticket_bus = bus;
  }
  return r;
}

// ModbusPort::take: result of `ticket` on its bus; Unknown when no ticket is out.
modbus_rtu::TakeResult take(std::uint32_t ticket, modbus_rtu::Result &out)
{
  if (s_ticket_bus == kNoBus)
  {
    return modbus_rtu::TakeResult::Unknown;
  }
  const modbus_rtu::TakeResult r = plugins::rs485_take(s_ticket_bus, ticket, out);
  if (r != modbus_rtu::TakeResult::Pending)
  {
    s_ticket_bus = kNoBus;
  }
  return r;
}

// ModbusPort::cancel: withdraws `ticket` (a job in flight finishes and its result expires on the bus).
void cancel(std::uint32_t ticket)
{
  if (s_ticket_bus != kNoBus)
  {
    plugins::rs485_cancel(s_ticket_bus, ticket);
    s_ticket_bus = kNoBus;
  }
}

} // namespace

// Hands the port above to the ModbusRTU objects, the slave side of the transport to the slave objects and the TCP
// port to the ModbusClient objects.
void install_gate_modbus_port()
{
  install_gate_modbus_tcp_port();
  gate_objects::ModbusPort port;
  port.submit = &submit;
  port.take = &take;
  port.cancel = &cancel;
  gate_objects::set_modbus_port(port);
  gate_objects::SlavePort slave;
  slave.publish = &plugins::rs485_slave_publish;
  slave.set = &plugins::rs485_slave_set;
  slave.take = &plugins::rs485_slave_take;
  gate_objects::set_slave_port(slave);
}

// Symbol of the first object of gate_objects::modbus_emergency_slot().
bool gate_modbus_emergency_object(lua_State *state, char *name, std::size_t cap)
{
  const int slot = gate_objects::modbus_emergency_slot();
  if (slot < 0)
  {
    return false;
  }
  std::snprintf(name, cap, "%s", grenton::runtime::slot_name(state, slot));
  return true;
}

// One step of the TCP sockets (answers taken, requests served), then of the Modbus objects (gate_objects::modbus_step),
// so a ModbusClient result reaches its object in the same pass.
void gate_modbus_step(lua_State *state, std::uint32_t now_ms)
{
  gate_modbus_tcp_step(state, now_ms);
  gate_objects::modbus_step(state, now_ms);
}

// Time until the Modbus objects have work: cfg::kGateModbusPassMs while a transaction is in flight,
// cfg::kGateSlavePassMs in the slave role and while ModbusServer objects exist.
std::uint32_t gate_modbus_due_left_ms(std::uint32_t now_ms)
{
  return gate_objects::modbus_due_left_ms(now_ms, cfg::kGateModbusPassMs, cfg::kGateSlavePassMs);
}

} // namespace grenton::internal

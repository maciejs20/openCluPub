// Readers of the areas tfbus and gate of the fault evaluation (diag/fault_read.h): the TF-Bus module state from the
// public getters of tfbus (tfbus image only) and the GATE inputs from the held Grenton snapshot, the grenton getters
// of the GATE MODBUS identity and the GATE ALARM runtime status, and the plugins RS485 view of bus rs485-1, each under
// `if constexpr` of its board features. No logic beyond reading and copying. App loop only.

#include "diag/fault_read.h"

#include <cstring>

#include "bsp/board.h"
#include "plugins/plugins.h"
#include "tfbus/tfbus.h"

namespace faults
{

namespace
{

// The fault model reason of a GATE ALARM State 0 reason (grenton::gate_alarm_reason_text names).
GateAlarmReason alarm_reason(uint8_t reason)
{
  struct Row
  {
    const char *text;
    GateAlarmReason r;
  };
  static constexpr Row kRows[] = {
    { "mqtt_off", GateAlarmReason::MqttOff },     { "no_prefix", GateAlarmReason::NoPrefix },
    { "broker", GateAlarmReason::Broker },        { "no_live_message", GateAlarmReason::NoLiveMessage },
    { "other_hub", GateAlarmReason::OtherHub },
  };
  const char *text = nullptr;
  if constexpr (grenton::kGateAlarm)
  {
    text = grenton::gate_alarm_reason_text(reason);
  }
  for (const Row &row : kRows)
  {
    if (text != nullptr && std::strcmp(text, row.text) == 0)
    {
      return row.r;
    }
  }
  return GateAlarmReason::None;
}

// GATE ALARM runtime fields; the held copy of the last read is used while the lock wait runs out, and "not running"
// until the first read (as {"running":false} of /api/status).
void read_alarm(GateInputs &g, ReadHold &hold)
{
  if constexpr (grenton::kGateAlarm)
  {
    grenton::GateAlarmStatus st;
    if (grenton::gate_alarm_status(st))
    {
      hold.alarm = st;
    }
  }
  const grenton::GateAlarmStatus &a = hold.alarm;
  g.alarm = true;
  g.alarm_running = a.running;
  g.alarm_state = a.state;
  g.reason = alarm_reason(a.reason);
  g.map_damaged = a.map_damaged;
  g.map_save_failed = a.map_save_failed;
  g.unknown_values = a.unknown_values;
  g.refused = a.refused;
  g.dropped = a.dropped;
  g.unconfirmed = a.unconfirmed;
  g.oversize = a.oversize;
  g.over_capacity = a.over_capacity;
  g.jablotron = a.jablotron_in_use;
}

// GATE MODBUS identity: bus rs485-1 (index 0) configured and started, the ModbusServer register map.
void read_modbus_gate(GateInputs &g)
{
  if constexpr (board::kFeatures.rs485)
  {
    g.rs485 = true;
    plugins::Rs485BusView v;
    g.bus_present = plugins::rs485_view(0, v);
    g.bus_dead = g.bus_present
                 && (v.state == modbus_rtu::BusState::DriverError || v.state == modbus_rtu::BusState::PinConflict);
  }
  if constexpr (grenton::kGateAvailable)
  {
    g.tcp_map_failed = grenton::gate_tcp_map_failed();
  }
}

} // namespace

// See diag/fault_read.h.
void read_gate(GateInputs &g, const grenton::Snapshot &s, ReadHold &hold)
{
  g.present = true;
  g.modbus_identity = std::strcmp(grenton::identity_name(), "gate-modbus") == 0;
  read_modbus_gate(g);
  g.float_emergency = s.lua_loaded && s.lua_emergency == grenton::EmergencyCause::GateModbusFloat;
  g.float_object = s.lua;
  if constexpr (grenton::kGateAlarm)
  {
    read_alarm(g, hold);
  }
}

// See diag/fault_read.h.
void read_tfbus(TfbusInputs &t)
{
  if constexpr (board::kFeatures.tfbus_slave)
  {
    t.present = true;
    t.kind = tfbus::fault_kind();
    const char *why = tfbus::fault();
    t.reason = why != nullptr ? why : "";
    t.anomalies = tfbus::anomaly_bits();
    t.not_started = tfbus::not_started();
    t.status_no_memory = tfbus::status_no_memory();
  }
}

} // namespace faults

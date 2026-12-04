// Evaluation of the areas tfbus and gate (fault_eval.h evaluate_gate, O0 catalogue §1 tfbus, gate, §3): the TF-Bus
// anomaly bits of the module status (former page table of anomaly texts) united with the 1.21.0 /health/ready kind,
// the GATE MODBUS identity rules and the GATE ALARM runtime rules of the overview page (D14) in firmware. Pure: any
// task.

#include <cstdint>
#include <iterator>

#include "fault_catalog.h"
#include "fault_emit.h"
#include "fault_eval.h"

namespace faults
{

// Bit n of tfbus::status::anomalies() is kAnomaly* = 1 << n (tfbus_snapshot.h); the API name of each bit is the code
// name in snake case (the native test checks every bit).
const uint8_t kTfbusAnomalyCode[17] = {
  code("tfbus.uartFailed"),    code("tfbus.noClu"),         code("tfbus.addressLost"),
  code("tfbus.xorRising"),     code("tfbus.guardTripped"),  code("tfbus.latencyHigh"),
  code("tfbus.noMemory"),      code("tfbus.copyWriteFailed"), code("tfbus.configMissing"),
  code("tfbus.inputDropped"),  code("tfbus.screenNoSnapshot"), code("tfbus.uartErrors"),
  code("tfbus.repliesLate"),   code("tfbus.staleRequests"), code("tfbus.lineErrors"),
  code("tfbus.fifoOverflows"),  code("tfbus.outputsFailed"),
};

namespace
{

using detail::emit;

// Source text of every TF-Bus code (the module itself) and of the GATE ALARM codes.
constexpr const char *kTfbusSource = "tfbus";
constexpr const char *kAlarmSource = "gate_alarm";

// Anomaly bit positions in catalogue order of their codes (fault_catalog.h area tfbus).
constexpr uint8_t kTfbusOrder[] = { 0, 4, 6, 1, 2, 3, 5, 12, 13, 14, 15, 8, 9, 10, 7, 11, 16 };
static_assert(std::size(kTfbusOrder) == std::size(kTfbusAnomalyCode));

// Anomaly bit of a /health/ready kind (the kinds with an anomaly of the same meaning), 0 for the others.
uint32_t kind_bit(TfbusFault k)
{
  switch (k)
  {
  case TfbusFault::UartFailed:
    return 1u << 0;
  case TfbusFault::GuardTripped:
    return 1u << 4;
  case TfbusFault::NoMemory:
    return 1u << 6;
  case TfbusFault::ScreenNoSnapshot:
    return 1u << 10;
  case TfbusFault::NotStarted:
  case TfbusFault::None:
    break;
  }
  return 0;
}

// Area tfbus: not started (the health kind NotStarted also covers the status memory, which has its own code), every
// anomaly bit united with its health kind, then the status memory flag (D9).
void eval_tfbus(const TfbusInputs &t, Sink &sink)
{
  const bool kind_not_started = t.kind == TfbusFault::NotStarted && !t.status_no_memory;
  emit(sink, t.not_started || kind_not_started, code("tfbus.notStarted"), kTfbusSource);
  const uint32_t bits = t.anomalies | kind_bit(t.kind);
  for (const uint8_t n : kTfbusOrder)
  {
    emit(sink, (bits & (1u << n)) != 0, kTfbusAnomalyCode[n], kTfbusSource);
  }
  emit(sink, t.status_no_memory, code("tfbus.statusNoMemory"), kTfbusSource);
}

// The code of a State 0 reason; kFullCount for None.
uint8_t reason_code(GateAlarmReason r)
{
  switch (r)
  {
  case GateAlarmReason::MqttOff:
    return code("gate.alarmMqttOff");
  case GateAlarmReason::NoPrefix:
    return code("gate.alarmNoPrefix");
  case GateAlarmReason::Broker:
    return code("gate.alarmNoBroker");
  case GateAlarmReason::NoLiveMessage:
    return code("gate.alarmPanelSilent");
  case GateAlarmReason::OtherHub:
    return code("gate.alarmOtherHub");
  case GateAlarmReason::None:
    break;
  }
  return kFullCount;
}

// GATE ALARM runtime: not running gives only gate.alarmNotRunning; else the State 0 reason, the map flags, the six
// counters since start and the Jablotron stubs.
void eval_alarm(const GateInputs &g, Sink &sink)
{
  if (!g.alarm_running)
  {
    sink.add(code("gate.alarmNotRunning"), kAlarmSource);
    return;
  }
  const uint8_t reason = reason_code(g.reason);
  emit(sink, g.alarm_state == 0 && reason != kFullCount, reason, kAlarmSource);
  emit(sink, g.map_damaged, code("gate.alarmMapDamaged"), kAlarmSource);
  emit(sink, g.map_save_failed, code("gate.alarmMapSaveFailed"), kAlarmSource);
  emit(sink, g.unknown_values > 0, code("gate.alarmUnknownValues"), kAlarmSource);
  emit(sink, g.refused > 0, code("gate.alarmCmdRefused"), kAlarmSource);
  emit(sink, g.dropped > 0, code("gate.alarmCmdDropped"), kAlarmSource);
  emit(sink, g.unconfirmed > 0, code("gate.alarmCmdUnconfirmed"), kAlarmSource);
  emit(sink, g.oversize > 0, code("gate.alarmMsgOversize"), kAlarmSource);
  emit(sink, g.over_capacity > 0, code("gate.alarmMapFull"), kAlarmSource);
  emit(sink, g.jablotron, code("gate.alarmJablotron"), kAlarmSource);
}

// Area gate: the GATE MODBUS bus rs485-1 missing or not started (Z-551), the ModbusServer map without memory, the
// float emergency (source: the object's Lua name), then the GATE ALARM runtime.
void eval_gate(const GateInputs &g, Sink &sink)
{
  emit(sink, g.modbus_identity && g.rs485 && (!g.bus_present || g.bus_dead), code("gate.modbusNoRs485"), "rs485-1");
  emit(sink, g.tcp_map_failed, code("gate.modbusServerNoMemory"), "clu");
  const char *object = g.float_object != nullptr && g.float_object[0] != '\0' ? g.float_object : "lua";
  emit(sink, g.float_emergency, code("gate.floatEmergency"), object);
  if (g.alarm)
  {
    eval_alarm(g, sink);
  }
}

} // namespace

// See fault_eval.h.
void evaluate_gate(const TfbusInputs &t, const GateInputs &g, Sink &sink)
{
  if (t.present)
  {
    eval_tfbus(t, sink);
  }
  if (g.present)
  {
    eval_gate(g, sink);
  }
}

} // namespace faults

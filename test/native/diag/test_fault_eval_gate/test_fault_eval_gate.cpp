// Native tests of the areas tfbus and gate of the fault evaluation (lib/diag/diag_faults fault_eval_gate.cpp,
// evaluate_gate): every TF-Bus anomaly bit maps to exactly one catalogue code named like its API name, the unions
// with the 1.21.0 /health/ready kind, the not-started and status-memory flags, every gate code on and off with its
// source, the GATE ALARM "not running" exclusivity and the State 0 reasons.
// Run: bash .claude/skills/openclu-coding/test.sh test_fault_eval_gate
#include <unity.h>

#include <cctype>
#include <functional>
#include <string>
#include <vector>

#include "fault_catalog.h"
#include "fault_eval.h"
#include "tfbus_snapshot.h"

using faults::GateAlarmReason;
using faults::GateInputs;
using faults::TfbusFault;
using faults::TfbusInputs;

namespace
{

// Sink that records "code|source" of every instance and "code+n" of every rest count.
class Collect final : public faults::Sink
{
public:
  std::vector<std::string> got;
  // Records one instance.
  void add(uint8_t code, const char *source) override
  {
    got.push_back(std::string(faults::kFull[code].code) + "|" + source);
  }
  // Records a rest count.
  void more(uint8_t code, uint16_t n) override
  {
    got.push_back(std::string(faults::kFull[code].code) + "+" + std::to_string(n));
  }
};

// A running TF-Bus module without anomalies.
TfbusInputs running_tfbus()
{
  TfbusInputs t;
  t.present = true;
  return t;
}

// A healthy GATE ALARM image (identity gate-alarm, State 1).
GateInputs alarm()
{
  GateInputs g;
  g.present = true;
  g.alarm = true;
  return g;
}

// The instances of `t` and `g`.
std::vector<std::string> run(const TfbusInputs &t, const GateInputs &g)
{
  Collect s;
  faults::evaluate_gate(t, g, s);
  return s.got;
}

// The instances of `t` alone.
std::vector<std::string> run_t(const TfbusInputs &t)
{
  return run(t, GateInputs{});
}

// The instances of `g` alone.
std::vector<std::string> run_g(const GateInputs &g)
{
  return run(TfbusInputs{}, g);
}

// "tfbus." + the API name in camel case ("uart_failed" -> "tfbus.uartFailed").
std::string camel(const char *api)
{
  std::string out = "tfbus.";
  bool up = false;
  for (const char *p = api; *p != '\0'; ++p)
  {
    if (*p == '_')
    {
      up = true;
      continue;
    }
    out += up ? static_cast<char>(std::toupper(static_cast<unsigned char>(*p))) : *p;
    up = false;
  }
  return out;
}

} // namespace

// Resets nothing: every test builds its own inputs.
void setUp()
{
}

// Nothing to clean.
void tearDown()
{
}

// Every anomaly bit of the module status gives exactly one code, the one named like its API name, source "tfbus".
void test_tfbus_every_anomaly_bit_one_code()
{
  for (uint8_t n = 0; n < 16; ++n)
  {
    const uint16_t bit = static_cast<uint16_t>(1u << n);
    TfbusInputs t = running_tfbus();
    t.anomalies = bit;
    const std::vector<std::string> got = run_t(t);
    TEST_ASSERT_EQUAL_UINT32(1, got.size());
    const std::string want = camel(tfbus::status::anomaly_name(bit)) + "|tfbus";
    TEST_ASSERT_EQUAL_STRING(want.c_str(), got[0].c_str());
  }
}

// The IO8 output anomaly (bit 16, above the first sixteen) gives tfbus.outputsFailed alone.
void test_tfbus_outputs_failed_bit()
{
  TfbusInputs t = running_tfbus();
  t.anomalies = tfbus::status::kAnomalyOutputsFailed;
  const std::vector<std::string> got = run_t(t);
  TEST_ASSERT_EQUAL_UINT32(1, got.size());
  TEST_ASSERT_EQUAL_STRING("tfbus.outputsFailed|tfbus", got[0].c_str());
}

// No input gives nothing; an absent module gives nothing even with bits.
void test_tfbus_off()
{
  TEST_ASSERT_EQUAL_UINT32(0, run_t(running_tfbus()).size());
  TfbusInputs t;
  t.anomalies = 0xFFFF;
  t.not_started = true;
  TEST_ASSERT_EQUAL_UINT32(0, run_t(t).size());
}

// The health kinds give their code alone, and once together with the same anomaly bit.
void test_tfbus_health_union()
{
  struct Row
  {
    TfbusFault kind;
    uint16_t bit;
    const char *want;
  };
  const Row rows[] = {
    { TfbusFault::UartFailed, 1u << 0, "tfbus.uartFailed|tfbus" },
    { TfbusFault::GuardTripped, 1u << 4, "tfbus.guardTripped|tfbus" },
    { TfbusFault::NoMemory, 1u << 6, "tfbus.noMemory|tfbus" },
    { TfbusFault::ScreenNoSnapshot, 1u << 10, "tfbus.screenNoSnapshot|tfbus" },
  };
  for (const Row &r : rows)
  {
    TfbusInputs t = running_tfbus();
    t.kind = r.kind;
    std::vector<std::string> got = run_t(t);
    TEST_ASSERT_EQUAL_UINT32(1, got.size());
    TEST_ASSERT_EQUAL_STRING(r.want, got[0].c_str());
    t.anomalies = r.bit;
    got = run_t(t);
    TEST_ASSERT_EQUAL_UINT32(1, got.size());
    TEST_ASSERT_EQUAL_STRING(r.want, got[0].c_str());
  }
}

// Not started: the flag or the health kind; the status memory gives only its own code (not tfbus.notStarted).
void test_tfbus_not_started_and_status_memory()
{
  TfbusInputs t = running_tfbus();
  t.not_started = true;
  std::vector<std::string> got = run_t(t);
  TEST_ASSERT_EQUAL_UINT32(1, got.size());
  TEST_ASSERT_EQUAL_STRING("tfbus.notStarted|tfbus", got[0].c_str());
  t = running_tfbus();
  t.kind = TfbusFault::NotStarted;
  got = run_t(t);
  TEST_ASSERT_EQUAL_UINT32(1, got.size());
  TEST_ASSERT_EQUAL_STRING("tfbus.notStarted|tfbus", got[0].c_str());
  t.status_no_memory = true;
  got = run_t(t);
  TEST_ASSERT_EQUAL_UINT32(1, got.size());
  TEST_ASSERT_EQUAL_STRING("tfbus.statusNoMemory|tfbus", got[0].c_str());
}

// All bits come in catalogue order (the order of the tfbus group).
void test_tfbus_catalogue_order()
{
  TfbusInputs t = running_tfbus();
  t.anomalies = 0xFFFF;
  t.not_started = true;
  t.status_no_memory = true;
  const std::vector<std::string> got = run_t(t);
  TEST_ASSERT_EQUAL_UINT32(18, got.size());
  for (size_t i = 1; i < got.size(); ++i)
  {
    const std::string a = got[i - 1].substr(0, got[i - 1].find('|'));
    const std::string b = got[i].substr(0, got[i].find('|'));
    TEST_ASSERT_TRUE(faults::find_index(a) < faults::find_index(b));
  }
}

// GATE MODBUS without its bus rs485-1 (absent or failed), only on that identity with the rs485 feature.
void test_gate_modbus_no_rs485()
{
  GateInputs g;
  g.present = true;
  g.modbus_identity = true;
  g.rs485 = true;
  TEST_ASSERT_EQUAL_UINT32(0, run_g(g).size());
  g.bus_dead = true;
  std::vector<std::string> got = run_g(g);
  TEST_ASSERT_EQUAL_UINT32(1, got.size());
  TEST_ASSERT_EQUAL_STRING("gate.modbusNoRs485|rs485-1", got[0].c_str());
  g.bus_dead = false;
  g.bus_present = false;
  TEST_ASSERT_EQUAL_UINT32(1, run_g(g).size());
  g.modbus_identity = false;
  TEST_ASSERT_EQUAL_UINT32(0, run_g(g).size());
  g.modbus_identity = true;
  g.rs485 = false;
  TEST_ASSERT_EQUAL_UINT32(0, run_g(g).size());
}

// ModbusServer map without memory and the float emergency with the object's name (or "lua" without one).
void test_gate_server_and_float()
{
  GateInputs g;
  g.present = true;
  g.tcp_map_failed = true;
  std::vector<std::string> got = run_g(g);
  TEST_ASSERT_EQUAL_UINT32(1, got.size());
  TEST_ASSERT_EQUAL_STRING("gate.modbusServerNoMemory|clu", got[0].c_str());
  g.tcp_map_failed = false;
  g.float_emergency = true;
  g.float_object = "MOD_TEMP";
  got = run_g(g);
  TEST_ASSERT_EQUAL_UINT32(1, got.size());
  TEST_ASSERT_EQUAL_STRING("gate.floatEmergency|MOD_TEMP", got[0].c_str());
  g.float_object = "";
  got = run_g(g);
  TEST_ASSERT_EQUAL_STRING("gate.floatEmergency|lua", got[0].c_str());
  g.present = false;
  TEST_ASSERT_EQUAL_UINT32(0, run_g(g).size());
}

// Not running gives only gate.alarmNotRunning, whatever the other fields say.
void test_gate_alarm_not_running_alone()
{
  GateInputs g = alarm();
  TEST_ASSERT_EQUAL_UINT32(0, run_g(g).size());
  g.alarm_running = false;
  g.alarm_state = 0;
  g.reason = GateAlarmReason::Broker;
  g.map_damaged = true;
  g.refused = 3;
  const std::vector<std::string> got = run_g(g);
  TEST_ASSERT_EQUAL_UINT32(1, got.size());
  TEST_ASSERT_EQUAL_STRING("gate.alarmNotRunning|gate_alarm", got[0].c_str());
}

// Each State 0 reason gives its code; State 1 with a reason or State 0 without one gives nothing.
void test_gate_alarm_reasons()
{
  struct Row
  {
    GateAlarmReason r;
    const char *want;
  };
  const Row rows[] = {
    { GateAlarmReason::MqttOff, "gate.alarmMqttOff|gate_alarm" },
    { GateAlarmReason::NoPrefix, "gate.alarmNoPrefix|gate_alarm" },
    { GateAlarmReason::Broker, "gate.alarmNoBroker|gate_alarm" },
    { GateAlarmReason::NoLiveMessage, "gate.alarmPanelSilent|gate_alarm" },
    { GateAlarmReason::OtherHub, "gate.alarmOtherHub|gate_alarm" },
  };
  for (const Row &row : rows)
  {
    GateInputs g = alarm();
    g.alarm_state = 0;
    g.reason = row.r;
    const std::vector<std::string> got = run_g(g);
    TEST_ASSERT_EQUAL_UINT32(1, got.size());
    TEST_ASSERT_EQUAL_STRING(row.want, got[0].c_str());
    g.alarm_state = 1;
    TEST_ASSERT_EQUAL_UINT32(0, run_g(g).size());
  }
  GateInputs g = alarm();
  g.alarm_state = 0;
  TEST_ASSERT_EQUAL_UINT32(0, run_g(g).size());
}

// Map flags, the six counters (zero off, one on) and the Jablotron stubs, each its own code.
void test_gate_alarm_flags_and_counters()
{
  const std::vector<std::pair<const char *, std::function<void(GateInputs &)>>> cases = {
    { "gate.alarmMapDamaged|gate_alarm", [](GateInputs &g) { g.map_damaged = true; } },
    { "gate.alarmMapSaveFailed|gate_alarm", [](GateInputs &g) { g.map_save_failed = true; } },
    { "gate.alarmUnknownValues|gate_alarm", [](GateInputs &g) { g.unknown_values = 1; } },
    { "gate.alarmCmdRefused|gate_alarm", [](GateInputs &g) { g.refused = 1; } },
    { "gate.alarmCmdDropped|gate_alarm", [](GateInputs &g) { g.dropped = 1; } },
    { "gate.alarmCmdUnconfirmed|gate_alarm", [](GateInputs &g) { g.unconfirmed = 1; } },
    { "gate.alarmMsgOversize|gate_alarm", [](GateInputs &g) { g.oversize = 1; } },
    { "gate.alarmMapFull|gate_alarm", [](GateInputs &g) { g.over_capacity = 1; } },
    { "gate.alarmJablotron|gate_alarm", [](GateInputs &g) { g.jablotron = true; } },
  };
  for (const auto &c : cases)
  {
    GateInputs g = alarm();
    c.second(g);
    const std::vector<std::string> got = run_g(g);
    TEST_ASSERT_EQUAL_UINT32(1, got.size());
    TEST_ASSERT_EQUAL_STRING(c.first, got[0].c_str());
    g.alarm = false;
    TEST_ASSERT_EQUAL_UINT32(0, run_g(g).size());
  }
}

// evaluate() hands the tfbus and gate areas over.
void test_evaluate_calls_gate_areas()
{
  faults::Inputs in;
  in.tfbus = running_tfbus();
  in.tfbus.anomalies = 1u << 1;
  in.gate = alarm();
  in.gate.jablotron = true;
  Collect s;
  faults::evaluate(in, s);
  std::vector<std::string> want = { "tfbus.noClu|tfbus", "gate.alarmJablotron|gate_alarm" };
  std::vector<std::string> got;
  for (const std::string &g : s.got)
  {
    if (g.rfind("tfbus.", 0) == 0 || g.rfind("gate.", 0) == 0)
    {
      got.push_back(g);
    }
  }
  TEST_ASSERT_TRUE(want == got);
}

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_tfbus_every_anomaly_bit_one_code);
  RUN_TEST(test_tfbus_outputs_failed_bit);
  RUN_TEST(test_tfbus_off);
  RUN_TEST(test_tfbus_health_union);
  RUN_TEST(test_tfbus_not_started_and_status_memory);
  RUN_TEST(test_tfbus_catalogue_order);
  RUN_TEST(test_gate_modbus_no_rs485);
  RUN_TEST(test_gate_server_and_float);
  RUN_TEST(test_gate_alarm_not_running_alone);
  RUN_TEST(test_gate_alarm_reasons);
  RUN_TEST(test_gate_alarm_flags_and_counters);
  RUN_TEST(test_evaluate_calls_gate_areas);
  return UNITY_END();
}

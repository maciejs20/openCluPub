// value_io plugin on the Lua side: objects of ANALOG_DIN (AnalogIN class 12, AnalogOUT class 13),
// DIGITAL_INPUT_MINI_FM (DIN class 3, PowerSupplyVoltage class 12) and a 1-Wire sensor (ONEW_SENSOR
// class 23) built by an om.lua in the format of the production project (diagnostics om.lua lines
// 122-141 and 517-742: module objects with hwType 0x19, 0x37, 0xff).  Covers the class 12 variant,
// the CLU start values ("no data" states), setters, events with their number argument, the AnalogOUT
// timer methods on the plugin tick, the module output ramp, the AnalogOUT value callback, the PowerSupplyVoltage
// AnalogIN objects with their fixed report (also of one module), the hidden features, the 1-Wire hub records and the
// module side of a port 24 reset of ANALOG_DIN and IO_MODULE_DIN_8.
// Run: bash .claude/skills/openclu-coding/test.sh test_value_io

#include "class_catalog.h"
#include "clu_registry.h"
#include "../../support/registry.h"
#include "io_din8/io_din8.h"
#include "req_eval.h"
#include "../../support/main_lua.h"
#include "object_table.h"
#include "value_io/value_io.h"

#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{

// Last AnalogOUT value reported through the injected callback.
struct AoutReport
{
  int calls = 0;
  std::uint32_t sn = 0;
  std::uint8_t number = 0;
  double volts = -1;
};

AoutReport s_aout;

// Host clock of the VM in the tests (ms).
std::uint32_t s_now = 0;

// Host clock hook for Vm::set_host.
std::uint32_t test_now()
{
  return s_now;
}

// Callback injected into value_io; records the last report.
void record_aout(std::uint32_t sn, std::uint8_t number, double volts)
{
  s_aout.calls += 1;
  s_aout.sn = sn;
  s_aout.number = number;
  s_aout.volts = volts;
}

// Script with one object of every new type and an event log `log` (letter + argument).
const char *kScript =
    "mm_100000005 = OBJECT:new(2, 0x05f5e105, 0x19, \"05f5e105\")\n"
    "mm_100000006 = OBJECT:new(2, 0x05f5e106, 0x37, \"05f5e106\")\n"
    "mm_56591441 = OBJECT:new(2, 0x035f8451, 0xff, \"035f8451\")\n"
    "mm_10030001 = OBJECT:new(2, 0x10030001, 0x1e, \"10030001\")\n"
    "AIN = OBJECT:new(12, mm_100000005, 3, \"ANA0660\")\n"
    "AOUT = OBJECT:new(13, mm_100000005, 1, \"ANA0807\")\n"
    "POW = OBJECT:new(12, mm_100000006, 0, \"POW6532\")\n"
    "DIN = OBJECT:new(3, mm_100000006, 1, \"DIN4125\")\n"
    "ONE = OBJECT:new(23, mm_56591441, 0, \"ONE2270\")\n"
    "POW8 = OBJECT:new(12, mm_10030001, 0, \"POW7118\")\n"
    "log = \"\"\n"
    "function L(t) return function(s, a) log = log .. t .. (a and tostring(a[1]) or \"\") .. \";\" end end\n"
    "AIN:add_event(0, L(\"C\"))\nAIN:add_event(2, L(\"R\"))\nAIN:add_event(4, L(\"N\"))\n"
    "AOUT:add_event(0, L(\"c\"))\nAOUT:add_event(3, L(\"o\"))\n"
    "ONE:add_event(0, L(\"V\"))\nONE:add_event(1, L(\"U\"))\nONE:add_event(4, L(\"K\"))\n"
    "ONE:add_event(5, L(\"D\"))\nDIN:add_event(1, L(\"I\"))\n";

// Loads `kScript` into a fresh VM with the test host clock.
void load(grenton::runtime::Vm &vm)
{
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  vm.set_host(&test_now, nullptr, 0);
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kScript, std::strlen(kScript), nullptr, 0, nullptr));
}

// Asserts that the Lua expression `expr` evaluates to the text `expected`.
void expect(grenton::runtime::Vm &vm, const char *expr, const char *expected)
{
  char out[96] = {};
  const grenton::runtime::ReqReply reply = vm.eval(expr, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING(expected, out);
}

// Runs a Lua statement (wrapped so `eval` can return a value).
void run(grenton::runtime::Vm &vm, const char *statement)
{
  char expr[160] = {};
  std::snprintf(expr, sizeof expr, "(function() %s return 0 end)()", statement);
  expect(vm, expr, "0");
}

} // namespace

// Clears the recorded AnalogOUT report and the clock before every test.
void setUp()
{
  s_aout = AoutReport{};
  s_now = 0;
}
// Nothing to clean up after a test.
void tearDown() {}

// Class 12 takes its table from the module type: AnalogIN on ANALOG_DIN (7 features with RawValue and the hidden
// 7/8 cells), the PowerSupplyVoltage of DIGITAL_INPUT_MINI_FM and IO_MODULE_DIN_8 are AnalogIN objects too (hidden
// Scale and RawValue readable); Value reads 0 until the fixed supply report.
void test_class12_variant_by_module_type()
{
  grenton::runtime::Vm vm;
  load(vm);
  expect(vm, "AIN:get(4)", "0");
  expect(vm, "AIN:get(6)", "24");
  expect(vm, "AIN:get(7)", "0");
  expect(vm, "AIN:get(8)", "0");
  expect(vm, "POW:get(0)", "0");
  expect(vm, "POW:get(2)", "1");
  expect(vm, "POW:get(4)", "0");
  expect(vm, "POW:get(7)", "0");
  expect(vm, "POW8:get(0)", "0");
  expect(vm, "POW8:get(8)", "0");
}

// The fixed supply report (A-4, 2400 after a load) on the MINI and the IO8 voltage: Value 24.0, Value% 100,
// OnValueChange(24.0), OnValueRise; a second identical report raises nothing; ANALOG_DIN AnalogIN is not a supply.
void test_supply_voltage_report()
{
  grenton::runtime::Vm vm;
  load(vm);
  run(vm, "POW:add_event(0, L(\"P\")) POW:add_event(2, L(\"Q\")) POW8:add_event(0, L(\"E\"))");
  modules_objects::value_io::report_supply_voltages(vm.state(), 2400);
  vm.run_events();
  expect(vm, "POW:get(0)", "24");
  expect(vm, "POW:get(1)", "100");
  expect(vm, "POW8:get(0)", "24");
  expect(vm, "AIN:get(0)", "0");
  expect(vm, "log", "P24.0;Q;E24.0;");
  modules_objects::value_io::report_supply_voltages(vm.state(), 2400);
  vm.run_events();
  expect(vm, "log", "P24.0;Q;E24.0;");
}

// The PowerSupplyVoltage setters are those of AnalogIN: Sensitivity, MinValue (only below max), MaxValue.
void test_supply_voltage_setters()
{
  grenton::runtime::Vm vm;
  load(vm);
  run(vm, "POW:set(3, 0.5) POW:set(5, 30) POW:set(6, 20) POW:set(5, 10)");
  expect(vm, "POW:get(3)", "0.50");
  expect(vm, "POW:get(5)", "10");
  expect(vm, "POW:get(6)", "20");
}

// Start values before any data: AnalogIN Value 0 (lAnalogINClass_Init), ONEW_SENSOR Value -255.0,
// Status 0, serial numbers 0 (l1WireClass_Init), AnalogOUT Value 0.0 and Ramp 500.
void test_start_values_without_data()
{
  grenton::runtime::Vm vm;
  load(vm);
  expect(vm, "AIN:get(0)", "0");
  expect(vm, "ONE:get(0)", "-255");
  expect(vm, "ONE:get(4)", "0");
  expect(vm, "ONE:get(5)", "0");
  expect(vm, "ONE:get(1)", "1");
  expect(vm, "AOUT:get(0)", "0");
  expect(vm, "AOUT:get(3)", "500");
}

// A module report of 3.00 V on AnalogIN 3 of module 100000005: OnValueChange with the scaled value
// (Scale 2 -> 6.0), OnValueRise, OnSwitchOn; Value% against max 24 / scale 2.
void test_analog_input_report_raises_events()
{
  grenton::runtime::Vm vm;
  load(vm);
  run(vm, "AIN:set(2, 2)");
  modules_objects::value_io::apply_analog_input(vm.state(), 100000005u, 3, 300);
  vm.run_events();
  expect(vm, "log", "C6.0;R;N;");
  expect(vm, "AIN:get(0)", "6");
  expect(vm, "AIN:get(1)", "25");
  // Another number on the same module is not this object.
  modules_objects::value_io::apply_analog_input(vm.state(), 100000005u, 2, 900);
  vm.run_events();
  expect(vm, "AIN:get(4)", "3");
}

// AnalogOUT: set(0, 12) raises OnOutOfRange then OnValueChange, clamps to 10 V and reports the value
// to the value channel with module SN and number; execute(0, 2.5) is SetValue.
void test_analog_output_set_reports_value()
{
  grenton::runtime::Vm vm;
  load(vm);
  modules_objects::value_io::set_analog_out_cb(&record_aout);
  run(vm, "AOUT:set(0, 12)");
  expect(vm, "log", "o;c;");
  expect(vm, "AOUT:get(0)", "10");
  TEST_ASSERT_EQUAL_INT(1, s_aout.calls);
  TEST_ASSERT_EQUAL_UINT32(100000005u, s_aout.sn);
  TEST_ASSERT_EQUAL_UINT8(1, s_aout.number);
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 10.0f, static_cast<float>(s_aout.volts));
  run(vm, "AOUT:execute(0, 2.5)");
  expect(vm, "AOUT:get(0)", "2.50");
  TEST_ASSERT_EQUAL_INT(2, s_aout.calls);
  run(vm, "AOUT:set(0, 2.5)"); // unchanged: no report
  TEST_ASSERT_EQUAL_INT(2, s_aout.calls);
  modules_objects::value_io::set_analog_out_cb(nullptr);
}

// AnalogOUT SwitchOn(250, 1000) through execute(8, ...): Value 10 V and OnValueChange at once; the module ramp
// R 1000 makes its first step (40 units, 0.1 V) at once and reaches 10 V at 1089 ms; after 250 ms (third tick)
// Value goes back to 0 with OnValueChange and the output turns down from where it is.
void test_analog_output_switch_on_timer_and_ramp()
{
  grenton::runtime::Vm vm;
  load(vm);
  modules_objects::value_io::set_analog_out_cb(&record_aout);
  run(vm, "AOUT:execute(8, 250, 1000)");
  expect(vm, "log", "c;");
  expect(vm, "AOUT:get(0)", "10");
  TEST_ASSERT_EQUAL_INT(1, s_aout.calls);
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.1f, static_cast<float>(s_aout.volts));
  s_now = 500;
  TEST_ASSERT_TRUE(modules_objects::value_io::poll_analog_outputs(vm.state(), s_now)); // still ramping
  vm.run_events();
  s_now = 1089;
  TEST_ASSERT_FALSE(modules_objects::value_io::poll_analog_outputs(vm.state(), s_now)); // at 10 V
  vm.run_events();
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 10.0f, static_cast<float>(s_aout.volts));
  grenton::runtime::run_ticks(vm.state());
  vm.run_events();
  grenton::runtime::run_ticks(vm.state());
  vm.run_events();
  expect(vm, "log", "c;");
  grenton::runtime::run_ticks(vm.state());
  vm.run_events();
  expect(vm, "log", "c;c;");
  expect(vm, "AOUT:get(0)", "0");
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 9.9f, static_cast<float>(s_aout.volts));
  s_now = 3000;
  modules_objects::value_io::poll_analog_outputs(vm.state(), s_now);
  vm.run_events();
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.0f, static_cast<float>(s_aout.volts));
  modules_objects::value_io::set_analog_out_cb(nullptr);
}

// Hidden AnalogOUT cells 6 StatisticState and 7 Load: stored and read back (A-6).
void test_analog_output_hidden_cells()
{
  grenton::runtime::Vm vm;
  load(vm);
  expect(vm, "AOUT:get(6)", "0");
  expect(vm, "math.type(AOUT:get(7))", "float");
  run(vm, "AOUT:set(7, 15)");
  expect(vm, "AOUT:get(7)", "15");
  expect(vm, "math.type(AOUT:get(7))", "float");
  run(vm, "AOUT:set(6, 3)");
  expect(vm, "math.type(AOUT:get(6))", "integer");
  expect(vm, "(pcall(AOUT.set, AOUT, 6, 1.5))", "false");
}

// AnalogIN / PowerSupplyVoltage Load (8) is a float cell, StatisticState (7) an integer one (Z-844).
void test_analog_input_typed_cells()
{
  grenton::runtime::Vm vm;
  load(vm);
  expect(vm, "math.type(POW:get(8))", "float");
  run(vm, "POW:set(8, 3)");
  expect(vm, "math.type(POW:get(8))", "float");
  run(vm, "AIN:set(7, 2)");
  expect(vm, "math.type(AIN:get(7))", "integer");
  expect(vm, "(pcall(AIN.set, AIN, 7, 1.5))", "false");
}

// IO_MODULE_DIN_8 typed cells (Z-844): VoltageType keeps the low byte before the 0/1 test, HoldDelay is the int32 of
// luaL_checknumber, DistributedLogicGroup the uint32 of luaL_checkinteger, Load a float, StatisticState an integer.
void test_io8_typed_cells()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  vm.set_host(&test_now, nullptr, 0);
  const char *script = "M = OBJECT:new(2, 0x10030001, 0x1e, \"10030001\")\n"
                       "Q = OBJECT:new(4, M, 2, \"DOU1\")\n"
                       "I = OBJECT:new(3, M, 1, \"DIN1\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, script, std::strlen(script), nullptr, 0, nullptr));
  run(vm, "Q:set(3, 256)");
  expect(vm, "Q:get(3)", "0");
  run(vm, "Q:set(3, 257)");
  expect(vm, "Q:get(3)", "1");
  run(vm, "Q:set(3, -1)");
  expect(vm, "Q:get(3)", "2");
  run(vm, "Q:set(3, 258)");
  expect(vm, "Q:get(3)", "2");
  run(vm, "I:set(2, 1500.7)");
  expect(vm, "I:get(2)", "1500");
  expect(vm, "math.type(I:get(2))", "integer");
  run(vm, "I:set(3, \"1500\")");
  expect(vm, "I:get(3)", "1500");
  expect(vm, "(pcall(I.set, I, 2, \"abc\"))", "false");
  expect(vm, "I:get(2)", "1500");
  expect(vm, "select(2, pcall(Q.set, Q, 6, 1.5)):find(\"no integer representation\") ~= nil", "true");
  run(vm, "Q:set(6, -1)");
  expect(vm, "Q:get(6)", "4294967295");
  run(vm, "I:set(6, -1)");
  expect(vm, "I:get(6)", "4294967295");
  expect(vm, "math.type(Q:get(2))", "float");
  expect(vm, "math.type(I:get(5))", "float");
  run(vm, "Q:set(2, 3)");
  expect(vm, "Q:get(2) == 3 and math.type(Q:get(2))", "float");
  run(vm, "I:set(5, 0.1)");
  expect(vm, "I:get(5) == 0.1", "false");
  run(vm, "Q:set(1, 4)");
  expect(vm, "math.type(Q:get(1))", "integer");
  expect(vm, "(pcall(I.set, I, 4, 1.5))", "false");
}

// DOUT execute: the method number is a uint8 and numbers past the five methods read no argument (lBaseClass_Execute):
// 256 is Switch (a missing time is a Lua error), 5 and 255 answer nil without an argument.
void test_io8_dout_method_index()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  vm.set_host(&test_now, nullptr, 0);
  const char *script = "M = OBJECT:new(2, 0x10030001, 0x1e, \"10030001\")\n"
                       "Q = OBJECT:new(4, M, 2, \"DOU1\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, script, std::strlen(script), nullptr, 0, nullptr));
  expect(vm, "(pcall(Q.execute, Q, 256))", "false");
  expect(vm, "Q:execute(5)", "nil");
  expect(vm, "Q:execute(255)", "nil");
  expect(vm, "Q:execute(-1)", "nil");
  run(vm, "Q:execute(256, 0)");
  grenton::runtime::run_ticks(vm.state());
  vm.run_events();
  expect(vm, "Q:get(0)", "1");
}

// HoldValue (execute(6)) and Switch (execute(7, 0)): HoldValue with the Ramp field 500 steps 2 V and
// raises nothing until the hold ends three ticks later; Switch from 2 V (above min) goes to 0 V.
void test_analog_output_hold_and_switch()
{
  grenton::runtime::Vm vm;
  load(vm);
  expect(vm, "AOUT:execute(6)", "nil");
  expect(vm, "AOUT:get(0)", "2");
  expect(vm, "log", "");
  grenton::runtime::run_ticks(vm.state());
  vm.run_events();
  grenton::runtime::run_ticks(vm.state());
  vm.run_events();
  expect(vm, "log", "");
  grenton::runtime::run_ticks(vm.state());
  vm.run_events();
  expect(vm, "log", "c;");
  run(vm, "AOUT:execute(7, 0)");
  expect(vm, "AOUT:get(0)", "0");
  expect(vm, "log", "c;c;");
}

namespace vio = modules_objects::value_io;
namespace ve = grenton::value_events;

// Report of a 1-Wire data source with a reading in hundredths on a hub of `kind`.
vio::OneWireReport reading(std::int32_t hundredths, ve::HubKind kind = ve::HubKind::DigitalInFm)
{
  vio::OneWireReport r;
  r.has_value = true;
  r.hundredths = hundredths;
  r.hub_kind = kind;
  return r;
}

// Report of a 1-Wire data source that lost the sensor.
vio::OneWireReport lost_report(ve::HubKind kind = ve::HubKind::DigitalInFm)
{
  vio::OneWireReport r;
  r.lost = true;
  r.hub_kind = kind;
  return r;
}

// ONEW_SENSOR: the first reading 21.50 raises OnValueChange(21.5), OnValueRise and OnConnect (the value record);
// the identity report fills the serial numbers; a read-only Value set changes nothing.
void test_one_wire_reading_connect_and_ident()
{
  grenton::runtime::Vm vm;
  load(vm);
  vio::apply_one_wire_report(vm.state(), 56591441u, reading(2150));
  vm.run_events();
  expect(vm, "log", "V21.5;U;K;");
  expect(vm, "ONE:get(0)", "21.50");
  expect(vm, "ONE:get(4)", "1");
  vio::OneWireReport ident;
  ident.has_ident = true;
  ident.hub_sn = 100000006u;
  ident.sensor_sn = 1234u;
  vio::apply_one_wire_report(vm.state(), 56591441u, ident);
  vm.run_events();
  expect(vm, "ONE:get(5)", "100000006");
  expect(vm, "ONE:get(6)", "1234");
  // A serial above 32 bits reads unsigned and whole, as a real CLU shows it in OM (Z-1004).
  ident.sensor_sn = 0x0722b2317c2aull; // a real CLU serial above 32 bits (Z-1004)
  vio::apply_one_wire_report(vm.state(), 56591441u, ident);
  vm.run_events();
  expect(vm, "ONE:get(6)", "7845599869994");
  run(vm, "ONE:set(0, 5)"); // read-only
  expect(vm, "ONE:get(0)", "21.50");
}

// Loss of a heard sensor: the state 0 record raises OnDisconnect once, Status 0, Value unchanged.
void test_one_wire_report_loss_keeps_value()
{
  grenton::runtime::Vm vm;
  load(vm);
  vio::apply_one_wire_report(vm.state(), 56591441u, reading(2150));
  vm.run_events();
  expect(vm, "log", "V21.5;U;K;");
  vio::apply_one_wire_report(vm.state(), 56591441u, lost_report());
  vm.run_events();
  expect(vm, "log", "V21.5;U;K;D;");
  expect(vm, "ONE:get(4)", "0");
  expect(vm, "ONE:get(0)", "21.50");
  vio::apply_one_wire_report(vm.state(), 56591441u, lost_report());
  vm.run_events();
  expect(vm, "log", "V21.5;U;K;D;");
}

// The sensor comes back with the value it had: no value record (the hub keeps its last value), the state 1
// record raises OnConnect exactly once; a repeated reading raises nothing more.
void test_one_wire_report_same_value_return_connects()
{
  grenton::runtime::Vm vm;
  load(vm);
  vio::apply_one_wire_report(vm.state(), 56591441u, reading(2150));
  vm.run_events();
  vio::apply_one_wire_report(vm.state(), 56591441u, lost_report());
  vm.run_events();
  run(vm, "log = \"\"");
  vio::apply_one_wire_report(vm.state(), 56591441u, reading(2150));
  vm.run_events();
  expect(vm, "log", "K;");
  expect(vm, "ONE:get(4)", "1");
  vio::apply_one_wire_report(vm.state(), 56591441u, reading(2150));
  vm.run_events();
  expect(vm, "log", "K;");
}

// A sensor never heard from: the loss changes nothing (Status stays 0, Value -255).
void test_one_wire_report_never_heard_no_disconnect()
{
  grenton::runtime::Vm vm;
  load(vm);
  vio::apply_one_wire_report(vm.state(), 56591441u, lost_report());
  vm.run_events();
  expect(vm, "log", "");
  expect(vm, "ONE:get(4)", "0");
  expect(vm, "ONE:get(0)", "-255");
}

// Order of one report: identity before the value events (OnConnect comes with the value record).
void test_one_wire_report_order_ident_value_connect()
{
  grenton::runtime::Vm vm;
  load(vm);
  run(vm, "ONE:add_event(4, function() log = log .. \"K\" .. tostring(ONE:get(5)) .. \";\" end)");
  vio::OneWireReport r = reading(2300);
  r.has_ident = true;
  r.hub_sn = 100000006u;
  r.sensor_sn = 56591441u;
  vio::apply_one_wire_report(vm.state(), 56591441u, r);
  vm.run_events();
  expect(vm, "log", "V23.0;U;K;K100000006;");
  expect(vm, "ONE:get(6)", "56591441");
}

// DFM hub: 85.00 → state 2 without a value (OnDisconnect when connected, Status 2); the return with a new value
// raises the value events with OnConnect once; values below the hub step (0.09) are not reported.
void test_one_wire_dfm_power_on_value_and_step()
{
  grenton::runtime::Vm vm;
  load(vm);
  vio::apply_one_wire_report(vm.state(), 56591441u, reading(2150));
  vm.run_events();
  run(vm, "log = \"\"");
  vio::apply_one_wire_report(vm.state(), 56591441u, reading(8500));
  vm.run_events();
  expect(vm, "log", "D;");
  expect(vm, "ONE:get(4)", "2");
  expect(vm, "ONE:get(0)", "21.50");
  vio::apply_one_wire_report(vm.state(), 56591441u, reading(2337));
  vm.run_events();
  expect(vm, "log", "D;V23.3;U;K;");
  expect(vm, "ONE:get(4)", "1");
  vio::apply_one_wire_report(vm.state(), 56591441u, reading(2345));
  vm.run_events();
  expect(vm, "ONE:get(0)", "23.30");
}

// ANA hub: any change is a value record (23.37 → 23.3, then 23.43 → 23.4), 85.0 is sent as 850 (not a
// temperature for the CLU, Value stays) with state 2.
void test_one_wire_analog_din_hub()
{
  grenton::runtime::Vm vm;
  load(vm);
  run(vm, "ONE:set(1, 0.1)");
  vio::apply_one_wire_report(vm.state(), 56591441u, reading(2337, ve::HubKind::AnalogDin));
  vm.run_events();
  expect(vm, "ONE:get(0)", "23.30");
  vio::apply_one_wire_report(vm.state(), 56591441u, reading(2343, ve::HubKind::AnalogDin));
  vm.run_events();
  expect(vm, "ONE:get(0)", "23.40");
  vio::apply_one_wire_report(vm.state(), 56591441u, reading(8500, ve::HubKind::AnalogDin));
  vm.run_events();
  expect(vm, "ONE:get(0)", "23.40");
  expect(vm, "ONE:get(4)", "2");
}

// The DIN of the mini is the lDinClass of io_din8: an input report switches it on (OnSwitchOn).
void test_mini_din_uses_din_class()
{
  grenton::runtime::Vm vm;
  load(vm);
  modules_objects::io_din8::apply_din_input(vm.state(), 100000006u, 1, true, 1);
  vm.run_events();
  expect(vm, "DIN:get(0)", "1");
  expect(vm, "log", "I;");
}

// A second script forgets the kinds of the old slots: a report for the old SN finds nothing.
void test_reload_forgets_old_objects()
{
  grenton::runtime::Vm vm;
  load(vm);
  const char *other = "X = OBJECT:new(2, 0x1, 0x1e, \"00000001\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, other, std::strlen(other), nullptr, 0, nullptr));
  vio::apply_one_wire_report(vm.state(), 56591441u, reading(2150));
  vm.run_events();
  modules_objects::value_io::apply_analog_input(vm.state(), 100000005u, 3, 300);
  vm.run_events();
  expect(vm, "type(ONE)", "nil");
}

// The supply report of one module (port 24 force_ask / reset_tfbus) reaches only that module's PowerSupplyVoltage.
void test_supply_voltage_one_module()
{
  grenton::runtime::Vm vm;
  load(vm);
  run(vm, "POW:add_event(0, L(\"P\")) POW8:add_event(0, L(\"E\"))");
  modules_objects::value_io::report_supply_voltage(vm.state(), 0x10030001u, 2400);
  vm.run_events();
  expect(vm, "log", "E24.0;");
  expect(vm, "POW:get(0)", "0");
}

// RESET of ANALOG_DIN: the output drops to 0 V at once (callback) while Value stays; it does not follow the old
// value, also when the CLU sets the same value; a new value makes it jump there (module ramp 0 after the reset).
void test_analog_output_module_reset()
{
  grenton::runtime::Vm vm;
  load(vm);
  modules_objects::value_io::set_analog_out_cb(&record_aout);
  run(vm, "AOUT:set(0, 5)");
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 5.0f, static_cast<float>(s_aout.volts));
  const int calls = s_aout.calls;
  modules_objects::value_io::reset_module(vm.state(), 100000005u);
  TEST_ASSERT_EQUAL_INT(calls + 1, s_aout.calls);
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.0f, static_cast<float>(s_aout.volts));
  expect(vm, "AOUT:get(0)", "5");
  s_now = 5000;
  TEST_ASSERT_FALSE(modules_objects::value_io::poll_analog_outputs(vm.state(), s_now));
  run(vm, "AOUT:set(0, 5)");
  TEST_ASSERT_EQUAL_INT(calls + 1, s_aout.calls);
  modules_objects::value_io::reset_module(vm.state(), 100000005u);
  TEST_ASSERT_EQUAL_INT(calls + 1, s_aout.calls);
  run(vm, "AOUT:set(0, 7)");
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 7.0f, static_cast<float>(s_aout.volts));
  modules_objects::value_io::set_analog_out_cb(nullptr);
}

// Numbers of the AnalogOUT reports in call order (two-output ramp test).
std::uint8_t s_aout_order[16] = {};
int s_aout_order_n = 0;

// AnalogOUT callback of the two-output test: keeps the number of every report.
void record_aout_order(std::uint32_t, std::uint8_t number, double)
{
  if (s_aout_order_n < 16)
  {
    s_aout_order[s_aout_order_n] = number;
  }
  s_aout_order_n += 1;
}

// MD-6: two AnalogOUTs ramping at once; poll_analog_outputs follows both and reports them in slot order (the object
// created first, number 2, before the second, number 1) at every pass.
void test_two_analog_outputs_poll_in_slot_order()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  vm.set_host(&test_now, nullptr, 0);
  const char *script = "mm = OBJECT:new(2, 0x05f5e105, 0x19, \"05f5e105\")\n"
                       "A2 = OBJECT:new(13, mm, 2, \"ANA0808\")\n"
                       "A1 = OBJECT:new(13, mm, 1, \"ANA0807\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, script, std::strlen(script), nullptr, 0, nullptr));
  s_aout_order_n = 0;
  modules_objects::value_io::set_analog_out_cb(&record_aout_order);
  run(vm, "A2:execute(8, 0, 1000)");
  run(vm, "A1:execute(8, 0, 1000)");
  TEST_ASSERT_EQUAL_INT(2, s_aout_order_n);
  s_now = 500;
  TEST_ASSERT_TRUE(modules_objects::value_io::poll_analog_outputs(vm.state(), s_now));
  TEST_ASSERT_EQUAL_INT(4, s_aout_order_n);
  TEST_ASSERT_EQUAL_UINT8(2, s_aout_order[2]);
  TEST_ASSERT_EQUAL_UINT8(1, s_aout_order[3]);
  s_now = 2000;
  TEST_ASSERT_FALSE(modules_objects::value_io::poll_analog_outputs(vm.state(), s_now));
  TEST_ASSERT_EQUAL_INT(6, s_aout_order_n);
  TEST_ASSERT_EQUAL_UINT8(2, s_aout_order[4]);
  TEST_ASSERT_EQUAL_UINT8(1, s_aout_order[5]);
  modules_objects::value_io::set_analog_out_cb(nullptr);
}

// Test allocator that refuses the value_io slot blocks and serves every other table from calloc.
void *refuse_value_io(std::size_t bytes, const char *name)
{
  return name != nullptr && std::strcmp(name, "value_io") == 0 ? nullptr : std::calloc(1, bytes);
}

// Releases a block of refuse_value_io.
void release_test_block(void *ptr)
{
  std::free(ptr);
}

// alloc_failed(): false after a normal load, true when the slot states could not be allocated, false again after
// the next load with memory (per load, like the warning).
void test_alloc_failed_per_load()
{
  {
    grenton::runtime::Vm vm;
    load(vm);
    TEST_ASSERT_FALSE(modules_objects::value_io::alloc_failed());
  }
  object_table::set_allocator(&refuse_value_io, &release_test_block);
  {
    grenton::runtime::Vm vm;
    load(vm);
    TEST_ASSERT_TRUE(modules_objects::value_io::alloc_failed());
  }
  object_table::set_allocator(nullptr, nullptr);
  grenton::runtime::Vm vm;
  load(vm);
  TEST_ASSERT_FALSE(modules_objects::value_io::alloc_failed());
}

// Output values of the DOUT callback for the IO_MODULE_DIN_8 reset test.
int s_dout_calls = 0;
std::int32_t s_dout_value = -1;

// DOUT callback of the reset test: counts the calls and keeps the last value.
void record_dout(std::uint32_t, std::uint8_t, std::int32_t value)
{
  s_dout_calls += 1;
  s_dout_value = value;
}

// RESET of IO_MODULE_DIN_8: an output that is on drives 0 at once and the module report turns Value off on the next
// tick (OnSwitchOff); an active DIN reports 0 and then 1 again (OnSwitchOff, OnSwitchOn); another module is untouched.
void test_io8_module_reset()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  vm.set_host(&test_now, nullptr, 0);
  const char *script = "M = OBJECT:new(2, 0x10030001, 0x1e, \"10030001\")\n"
                       "Q = OBJECT:new(4, M, 2, \"DOU1\")\n"
                       "I = OBJECT:new(3, M, 1, \"DIN1\")\n"
                       "log = \"\"\n"
                       "Q:add_event(2, function() log = log .. \"q;\" end)\n"
                       "I:add_event(1, function() log = log .. \"on;\" end)\n"
                       "I:add_event(2, function() log = log .. \"off;\" end)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, script, std::strlen(script), nullptr, 0, nullptr));
  modules_objects::io_din8::set_dout_change_cb(&record_dout);
  run(vm, "Q:set(0, 1)");
  grenton::runtime::run_ticks(vm.state());
  vm.run_events();
  modules_objects::io_din8::apply_din_input(vm.state(), 0x10030001u, 1, true, 1);
  vm.run_events();
  expect(vm, "log", "on;");
  const int calls = s_dout_calls;
  modules_objects::io_din8::reset_module(vm.state(), 0x12345678u);
  TEST_ASSERT_EQUAL_INT(calls, s_dout_calls);
  modules_objects::io_din8::reset_module(vm.state(), 0x10030001u);
  TEST_ASSERT_EQUAL_INT(calls + 1, s_dout_calls);
  TEST_ASSERT_EQUAL_INT32(0, s_dout_value);
  vm.run_events();
  expect(vm, "log", "on;off;on;");
  expect(vm, "Q:get(0)", "1");
  grenton::runtime::run_ticks(vm.state());
  vm.run_events();
  expect(vm, "Q:get(0)", "0");
  expect(vm, "log", "on;off;on;q;");
  modules_objects::io_din8::set_dout_change_cb(nullptr);
}

// AnalogOUT field setters through set() and execute(1..5): Scale 2 (scale 2000), ScaledValue 10 -> 10 * 400 * 1000 /
// 2000 = 2000 units = 5 V with OnValueChange and the output report; Ramp, MinValue, MaxValue stored; a MinValue at or
// above MaxValue and a MaxValue above 10 V are ignored; with Scale 0 a ScaledValue changes nothing (the CLU returns
// nil).
void test_analog_output_field_setters()
{
  grenton::runtime::Vm vm;
  load(vm);
  modules_objects::value_io::set_analog_out_cb(&record_aout);
  run(vm, "AOUT:set(2, 2)");
  expect(vm, "AOUT:get(2)", "2");
  run(vm, "AOUT:set(1, 10)");
  expect(vm, "AOUT:get(0)", "5");
  expect(vm, "AOUT:get(1)", "10");
  expect(vm, "log", "c;");
  TEST_ASSERT_EQUAL_INT(1, s_aout.calls);
  run(vm, "AOUT:set(3, 1200) AOUT:set(4, 1) AOUT:set(5, 8)");
  expect(vm, "AOUT:get(3)", "1200");
  expect(vm, "AOUT:get(4)", "1");
  expect(vm, "AOUT:get(5)", "8");
  run(vm, "AOUT:set(4, 8) AOUT:set(5, 11)");
  expect(vm, "AOUT:get(4)", "1");
  expect(vm, "AOUT:get(5)", "8");
  // The same setters as methods 1-5 of execute.
  expect(vm, "AOUT:execute(2, 0.5)", "nil");
  expect(vm, "AOUT:get(2)", "0.50");
  run(vm, "AOUT:execute(3, 300) AOUT:execute(4, 2) AOUT:execute(5, 9)");
  expect(vm, "AOUT:get(3)", "300");
  expect(vm, "AOUT:get(4)", "2");
  expect(vm, "AOUT:get(5)", "9");
  run(vm, "AOUT:execute(1, 2)");
  expect(vm, "AOUT:get(0)", "4");
  run(vm, "AOUT:set(2, 0) AOUT:set(1, 7)");
  expect(vm, "AOUT:get(0)", "4");
  modules_objects::value_io::set_analog_out_cb(nullptr);
}

// AnalogOUT timer methods with their optional ramp argument and methods outside the table: HoldValue(1000) steps
// 400000 / 1000 = 400 units (1 V); SwitchOff(0, 200) goes to min with OnValueChange; Switch from min goes to max;
// methods 10 and -1 return nil and change nothing.
void test_analog_output_methods_with_ramp_argument()
{
  grenton::runtime::Vm vm;
  load(vm);
  expect(vm, "AOUT:execute(6, 1000)", "nil");
  expect(vm, "AOUT:get(0)", "1");
  run(vm, "AOUT:execute(9, 0, 200)");
  expect(vm, "AOUT:get(0)", "0");
  expect(vm, "log", "c;");
  run(vm, "AOUT:execute(7, 0)");
  expect(vm, "AOUT:get(0)", "10");
  expect(vm, "log", "c;c;");
  expect(vm, "AOUT:execute(10, 1)", "nil");
  expect(vm, "AOUT:execute(-1, 1)", "nil");
  expect(vm, "AOUT:get(0)", "10");
  expect(vm, "log", "c;c;");
}

// Control function of AnalogOUT (the output of a bound Thermostat): value 2.5 -> 1000 units, 2.5 V with OnValueChange
// and the output report; class 12 has no control function, so control_object refuses it.
void test_analog_output_control_function()
{
  grenton::runtime::Vm vm;
  load(vm);
  modules_objects::value_io::set_analog_out_cb(&record_aout);
  const int aout = grenton::runtime::find_module_element(vm.state(), 13, 100000005u, 1);
  TEST_ASSERT_TRUE(aout >= 0);
  TEST_ASSERT_TRUE(grenton::runtime::control_object(vm.state(), aout, 2.5f));
  vm.run_events();
  expect(vm, "AOUT:get(0)", "2.50");
  expect(vm, "log", "c;");
  TEST_ASSERT_EQUAL_INT(1, s_aout.calls);
  const int ain = grenton::runtime::find_module_element(vm.state(), 12, 100000005u, 3);
  TEST_ASSERT_TRUE(ain >= 0);
  TEST_ASSERT_FALSE(grenton::runtime::control_object(vm.state(), ain, 1.0f));
  expect(vm, "AIN:get(0)", "0");
  modules_objects::value_io::set_analog_out_cb(nullptr);
}

// AnalogIN methods 0-4 (SetScale, SetSensitivity, SetInertia without effect, SetMin, SetMax) return nil; a method
// outside the table and a set() of the read-only Value change nothing.
void test_analog_input_methods()
{
  grenton::runtime::Vm vm;
  load(vm);
  expect(vm, "AIN:execute(0, 3)", "nil");
  expect(vm, "AIN:get(2)", "3");
  run(vm, "AIN:execute(1, 0.2) AIN:execute(2, 5) AIN:execute(3, 1) AIN:execute(4, 20)");
  expect(vm, "AIN:get(3)", "0.20");
  expect(vm, "AIN:get(5)", "1");
  expect(vm, "AIN:get(6)", "20");
  expect(vm, "AIN:execute(7, 9)", "nil");
  expect(vm, "AIN:execute(-1, 9)", "nil");
  expect(vm, "AIN:get(2)", "3");
  run(vm, "AIN:set(0, 5) AIN:set(4, 5)");
  expect(vm, "AIN:get(0)", "0");
  expect(vm, "AIN:get(4)", "0");
}

// ONEW_SENSOR writable features Threshold, MinValue and MaxValue (degrees, kept in tenths) and the read-only Status.
void test_one_wire_setters()
{
  grenton::runtime::Vm vm;
  load(vm);
  run(vm, "ONE:set(1, 0.5) ONE:set(2, -10) ONE:set(3, 60) ONE:set(4, 7)");
  expect(vm, "ONE:get(1)", "0.50");
  expect(vm, "ONE:get(2)", "-10");
  expect(vm, "ONE:get(3)", "60");
  expect(vm, "ONE:get(4)", "0");
}

// Entry points without a Lua state, with SN 0 or with an SN/number of no object of their class do nothing.
void test_entry_points_ignore_missing_targets()
{
  vio::apply_analog_input(nullptr, 100000005u, 3, 300);
  vio::report_supply_voltage(nullptr, 0, 2400);
  vio::reset_module(nullptr, 100000005u);
  TEST_ASSERT_FALSE(vio::poll_analog_outputs(nullptr, 100));
  vio::apply_one_wire_report(nullptr, 56591441u, reading(2150));
  modules_objects::io_din8::apply_din_input(nullptr, 0x10030001u, 1, true, 1);
  modules_objects::io_din8::reset_module(nullptr, 0x10030001u);
  modules_objects::io_din8::poll_outputs(nullptr, 100);
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, modules_objects::io_din8::outputs_left_ms(nullptr, 100));

  grenton::runtime::Vm vm;
  load(vm);
  modules_objects::value_io::set_analog_out_cb(&record_aout);
  vio::apply_analog_input(vm.state(), 0x12345678u, 3, 300);
  vio::apply_analog_input(vm.state(), 100000005u, 1, 300); // number of the AnalogOUT, not an AnalogIN
  vio::apply_one_wire_report(vm.state(), 0x12345678u, reading(2150));
  vio::reset_module(vm.state(), 0);
  vm.run_events();
  expect(vm, "AIN:get(4)", "0");
  expect(vm, "ONE:get(0)", "-255");
  expect(vm, "log", "");
  TEST_ASSERT_EQUAL_INT(0, s_aout.calls);
  modules_objects::value_io::set_analog_out_cb(nullptr);
}

// Registers the plugins and runs every test.
int main()
{
  if (!test_support::register_all_classes())
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_class12_variant_by_module_type);
  RUN_TEST(test_supply_voltage_report);
  RUN_TEST(test_supply_voltage_setters);
  RUN_TEST(test_analog_output_hidden_cells);
  RUN_TEST(test_analog_input_typed_cells);
  RUN_TEST(test_io8_typed_cells);
  RUN_TEST(test_io8_dout_method_index);
  RUN_TEST(test_one_wire_dfm_power_on_value_and_step);
  RUN_TEST(test_one_wire_analog_din_hub);
  RUN_TEST(test_one_wire_report_loss_keeps_value);
  RUN_TEST(test_one_wire_report_same_value_return_connects);
  RUN_TEST(test_one_wire_report_never_heard_no_disconnect);
  RUN_TEST(test_one_wire_report_order_ident_value_connect);
  RUN_TEST(test_start_values_without_data);
  RUN_TEST(test_analog_input_report_raises_events);
  RUN_TEST(test_analog_output_set_reports_value);
  RUN_TEST(test_analog_output_switch_on_timer_and_ramp);
  RUN_TEST(test_analog_output_hold_and_switch);
  RUN_TEST(test_one_wire_reading_connect_and_ident);
  RUN_TEST(test_mini_din_uses_din_class);
  RUN_TEST(test_reload_forgets_old_objects);
  RUN_TEST(test_supply_voltage_one_module);
  RUN_TEST(test_analog_output_module_reset);
  RUN_TEST(test_io8_module_reset);
  RUN_TEST(test_alloc_failed_per_load);
  RUN_TEST(test_two_analog_outputs_poll_in_slot_order);
  RUN_TEST(test_analog_output_field_setters);
  RUN_TEST(test_analog_output_methods_with_ramp_argument);
  RUN_TEST(test_analog_output_control_function);
  RUN_TEST(test_analog_input_methods);
  RUN_TEST(test_one_wire_setters);
  RUN_TEST(test_entry_points_ignore_missing_targets);
  return UNITY_END();
}

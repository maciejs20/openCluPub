// Tests of the CLU_GATE_ALARM identity (lib/clu/clu_gate_alarm_objects and the GATE ALARM CLU object of
// lib/clu/gate_objects): registration (only the GATE ALARM classes), the fv578 ALARM indices and firmware text, the
// Satel setters and defaults, the alarm port and its absence, the Value and link events, SetNr, the effective code
// of commands, the Jablotron stubs and an om.lua load with every kind of object.
// Run: bash .claude/skills/openclu-coding/test.sh test_gate_alarm_objects

#include <unity.h>

#include <cstdint>
#include <cstring>

#include "alarm_logic.h"
#include "class_catalog.h"
#include "clu_registry.h"
#include "gate_alarm_objects.h"
#include "gate_alarm_tables.h"
#include "req_eval.h"
#include "../../support/alarm_port_fake.h"
#include "../../support/main_lua.h"
#include "../../support/vm_fixture.h"

using grenton::runtime::Vm;
using test_support::fake_alarm;

namespace
{

namespace alarm = grenton::gen::clu_GATE_ALARM_ft00000002_fv00000578_ht00000012_hv00000002;

// Loads `om` into `vm` (opened here) and runs OnInit; fails the test when the load fails.
void load(Vm &vm, const char *om)
{
  test_support::open_with(vm, om);
  test_support::run_on_init(vm);
}

// Checks the readable answer of `expr` (test_support::expect_eval of vm_fixture.h under this suite's name).
constexpr auto &expect = test_support::expect_eval;

// Time of the last tick of the running test; reset by setUp() to the OnInit step of load().
std::uint32_t s_now = 0;

// Runs one 100 ms tick of `vm` (the time grows by one step per call).
void tick(Vm &vm)
{
  s_now += grenton::runtime::kLuaTimerStepMs;
  vm.advance(s_now);
}

// om.lua with a Satel object and one object of each element class, every event counted in a global.
constexpr const char *kSatelOm =
    "SAT = OBJECT:new(103, \"SAT\")\n"
    "ZON = OBJECT:new(100, \"ZON\")\nINP = OBJECT:new(101, \"INP\")\nOUT = OBJECT:new(102, \"OUT\")\n"
    "ZON:set(1, 1)\nINP:set(1, 1)\nOUT:set(1, 1)\n"
    "ev = ''\n"
    "SAT:add_event(0, function() ev = ev .. 'C' end)\nSAT:add_event(1, function() ev = ev .. 'D' end)\n"
    "SAT:add_event(2, function() ev = ev .. 'E' end)\n"
    "ZON:add_event(0, function() ev = ev .. 'z' end)\nZON:add_event(1, function() ev = ev .. 'A' end)\n"
    "ZON:add_event(2, function() ev = ev .. 'R' end)\n"
    "INP:add_event(0, function() ev = ev .. 'i' end)\nINP:add_event(1, function() ev = ev .. '1' end)\n"
    "INP:add_event(2, function() ev = ev .. '0' end)\n";

} // namespace

// Unity hook: a fresh fake hub (State 0, LastError 0, values -1) installed as the port.
void setUp()
{
  test_support::fake_alarm_reset();
  test_support::install_fake_alarm_port();
  s_now = grenton::runtime::kLuaTimerStepMs;
}

// Unity hook: nothing to tear down (setUp resets the fake).
void tearDown()
{
}

// ---- registration -----------------------------------------------------------------------------------------------

// GATE ALARM registers exactly its 10 classes: GATE CLU, GATE Timer, Satel 100-103, Jablotron 150-153; no CLU, module,
// Calendar, Storage or Modbus class; no module.
void test_registration_has_only_alarm_classes()
{
  TEST_ASSERT_EQUAL_INT(10, grenton::runtime::class_count());
  const int present[] = {0, 6, 100, 101, 102, 103, 150, 151, 152, 153};
  for (const int cls : present)
  {
    TEST_ASSERT_NOT_NULL_MESSAGE(grenton::runtime::find_class(cls), "class missing");
  }
  const int absent[] = {1, 2, 3, 4, 31, 44, 203};
  for (const int cls : absent)
  {
    TEST_ASSERT_NULL_MESSAGE(grenton::runtime::find_class(cls), "class present");
  }
  TEST_ASSERT_EQUAL_INT(0, grenton::runtime::module_count());
  TEST_ASSERT_EQUAL_UINT(10, gate_alarm_objects::kAlarmRegistrationCount);
}

// The ALARM fv578 table lacks 24 TelnetBusLogLevel, its setter and 27 ModbusMasterFrameSpace; the GATE ALARM CLU object
// reports 1.4.2-2346 and reads nil for 24 and 27.
void test_alarm_indices_and_firmware()
{
  TEST_ASSERT_EQUAL_INT(17, static_cast<int>(alarm::kFeaturesCount));
  TEST_ASSERT_EQUAL_INT(5, static_cast<int>(alarm::kMethodsCount));
  for (std::size_t i = 0; i < alarm::kFeaturesCount; ++i)
  {
    TEST_ASSERT_NOT_EQUAL(24, alarm::kFeatures[i].index);
    TEST_ASSERT_NOT_EQUAL(27, alarm::kFeatures[i].index);
  }
  for (std::size_t i = 0; i < alarm::kMethodsCount; ++i)
  {
    TEST_ASSERT_NOT_EQUAL(24, alarm::kMethods[i].index);
  }
  TEST_ASSERT_EQUAL_STRING("1.4.2-2346", gate_objects::kAlarmFirmwareVersion);
  Vm vm;
  load(vm, "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\n");
  expect(vm, "CLU:get(17)", "1.4.2-2346");
  expect(vm, "CLU:get(24)", "nil");
  expect(vm, "CLU:get(27)", "nil");
  expect(vm, "CLU:get(1)", "1000");
}

// ---- Satel ------------------------------------------------------------------------------------------------------

// Satel defaults of the XML: IP 0.0.0.0, Port 7094, AdminPassword 1111, UpdateTime 1000, encryption 0, key satel.
void test_satel_defaults()
{
  Vm vm;
  load(vm, "SAT = OBJECT:new(103, \"SAT\")\n");
  expect(vm, "SAT:get(2)", "0.0.0.0");
  expect(vm, "SAT:get(3)", "7094");
  expect(vm, "SAT:get(4)", "1111");
  expect(vm, "SAT:get(5)", "1000");
  expect(vm, "SAT:get(6)", "0");
  expect(vm, "SAT:get(7)", "satel");
}

// Port 0 and 65536 change nothing, 1 and 65535 are taken.
void test_satel_port_boundaries()
{
  Vm vm;
  load(vm, "SAT = OBJECT:new(103, \"SAT\")\n");
  expect(vm, "SAT:set(3, 0)", "nil");
  expect(vm, "SAT:get(3)", "7094");
  expect(vm, "SAT:set(3, 1)", "nil");
  expect(vm, "SAT:get(3)", "1");
  expect(vm, "SAT:set(3, 65536)", "nil");
  expect(vm, "SAT:get(3)", "1");
  expect(vm, "SAT:set(3, 65535)", "nil");
  expect(vm, "SAT:get(3)", "65535");
}

// UpdateTime 999 and 20001 change nothing, 1000 and 20000 are taken.
void test_satel_update_time_boundaries()
{
  Vm vm;
  load(vm, "SAT = OBJECT:new(103, \"SAT\")\n");
  expect(vm, "SAT:set(5, 20000)", "nil");
  expect(vm, "SAT:get(5)", "20000");
  expect(vm, "SAT:set(5, 999)", "nil");
  expect(vm, "SAT:get(5)", "20000");
  expect(vm, "SAT:set(5, 1000)", "nil");
  expect(vm, "SAT:get(5)", "1000");
  expect(vm, "SAT:set(5, 20001)", "nil");
  expect(vm, "SAT:get(5)", "1000");
}

// EncryptionEnabled takes 0 and 1, 2 changes nothing; IP, AdminPassword and EncryptionKey are stored as given.
void test_satel_encryption_and_texts()
{
  Vm vm;
  load(vm, "SAT = OBJECT:new(103, \"SAT\")\n");
  expect(vm, "SAT:set(6, 1)", "nil");
  expect(vm, "SAT:get(6)", "1");
  expect(vm, "SAT:set(6, 2)", "nil");
  expect(vm, "SAT:get(6)", "1");
  expect(vm, "SAT:set(6, 0)", "nil");
  expect(vm, "SAT:get(6)", "0");
  expect(vm, "SAT:set(2, \"192.0.2.7\")", "nil");
  expect(vm, "SAT:get(2)", "192.0.2.7");
  expect(vm, "SAT:set(4, \"4321\")", "nil");
  expect(vm, "SAT:get(4)", "4321");
  expect(vm, "SAT:set(7, \"k\")", "nil");
  expect(vm, "SAT:get(7)", "k");
}

// A second Satel object is refused (maxInstances 1): OBJECT:new returns nil.
void test_satel_at_most_one()
{
  Vm vm;
  load(vm, "SAT = OBJECT:new(103, \"SAT\")\nSAT2 = OBJECT:new(103, \"SAT2\")\n");
  expect(vm, "SAT2 == nil", "true");
}

// State and LastError are read from the port at every get.
void test_satel_state_from_port()
{
  Vm vm;
  load(vm, "SAT = OBJECT:new(103, \"SAT\")\n");
  fake_alarm().state = 1;
  fake_alarm().last_error = 4;
  expect(vm, "SAT:get(0)", "1");
  expect(vm, "SAT:get(1)", "4");
}

// Without a port: State 0, LastError 2, every Value -1, a command is refused and reaches no port.
void test_no_port_defaults()
{
  gate_alarm_objects::set_alarm_port(gate_alarm_objects::AlarmPort{});
  Vm vm;
  load(vm, kSatelOm);
  tick(vm);
  expect(vm, "SAT:get(0)", "0");
  expect(vm, "SAT:get(1)", "2");
  expect(vm, "ZON:get(0)", "-1");
  expect(vm, "INP:get(0)", "-1");
  expect(vm, "OUT:get(0)", "-1");
  expect(vm, "ZON:execute(0)", "nil");
  expect(vm, "ev", "");
  TEST_ASSERT_EQUAL_INT(0, fake_alarm().commands);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(gate_alarm_objects::CommandResult::Refused),
                        static_cast<int>(gate_alarm_objects::port_command(gate_alarm_objects::Target::Zone, 1,
                                                                          gate_alarm_objects::Action::Arm, "1")));
}

// OnConnected on State 0 -> 1, OnDisconnected on 1 -> 0; OnError when LastError changes 2 -> 3, not on 3 -> 0.
void test_link_events()
{
  Vm vm;
  load(vm, kSatelOm);
  tick(vm);
  expect(vm, "ev", "");
  fake_alarm().state = 1;
  fake_alarm().state_seq = 1;
  tick(vm);
  expect(vm, "ev", "C");
  fake_alarm().last_error = 2;
  fake_alarm().error_seq = 1;
  tick(vm);
  expect(vm, "ev", "CE");
  fake_alarm().last_error = 3;
  fake_alarm().error_seq = 2;
  tick(vm);
  expect(vm, "ev", "CEE");
  fake_alarm().last_error = 0;
  fake_alarm().error_seq = 3;
  tick(vm);
  expect(vm, "ev", "CEE");
  fake_alarm().state = 0;
  fake_alarm().state_seq = 2;
  tick(vm);
  expect(vm, "ev", "CEED");
}

// ---- Value events -----------------------------------------------------------------------------------------------

// Zone 0 -> 1 raises OnChange and OnArm, 1 -> -1 only OnChange, -1 -> 1 only OnChange, 1 -> 0 OnChange and OnDisarm.
void test_zone_value_events()
{
  Vm vm;
  load(vm, kSatelOm);
  fake_alarm().zones[1] = 0;
  tick(vm);
  expect(vm, "ZON:get(0)", "0");
  expect(vm, "ev", "z");
  fake_alarm().zones[1] = 1;
  tick(vm);
  expect(vm, "ev", "zzA");
  fake_alarm().zones[1] = -1;
  tick(vm);
  expect(vm, "ev", "zzAz");
  fake_alarm().zones[1] = 1;
  tick(vm);
  expect(vm, "ev", "zzAzz");
  fake_alarm().zones[1] = 0;
  tick(vm);
  expect(vm, "ev", "zzAzzzR");
  tick(vm);
  expect(vm, "ev", "zzAzzzR");
}

// Input 0 -> 1 raises OnChange and OnSwitchOn, 1 -> 0 OnChange and OnSwitchOff.
void test_input_switch_events()
{
  Vm vm;
  load(vm, kSatelOm);
  fake_alarm().inputs[1] = 0;
  tick(vm);
  fake_alarm().inputs[1] = 1;
  tick(vm);
  fake_alarm().inputs[1] = 0;
  tick(vm);
  expect(vm, "ev", "ii1i0");
}

// SetNr takes the new source at once: OnChange only when its value differs; an Nr outside 1-32 changes nothing.
void test_set_nr_fires_on_change_only_on_difference()
{
  Vm vm;
  load(vm, kSatelOm);
  fake_alarm().zones[1] = 1;
  fake_alarm().zones[2] = 1;
  fake_alarm().zones[3] = 0;
  tick(vm);
  expect(vm, "ev", "z");
  expect(vm, "ZON:set(1, 2)", "nil");
  expect(vm, "ev", "z");
  expect(vm, "ZON:get(1)", "2");
  expect(vm, "ZON:set(1, 3)", "nil");
  expect(vm, "ev", "zz");
  expect(vm, "ZON:get(0)", "0");
  expect(vm, "ZON:set(1, 33)", "nil");
  expect(vm, "ZON:get(1)", "3");
  expect(vm, "ZON:set(1, 0)", "nil");
  expect(vm, "ZON:get(1)", "3");
}

// ---- commands ---------------------------------------------------------------------------------------------------

// UserPassword "_" sends the Satel AdminPassword; an explicit code goes as is; Arm / Disarm / SwitchOn / SwitchOff.
void test_effective_code()
{
  Vm vm;
  load(vm, kSatelOm);
  expect(vm, "SAT:set(4, \"9876\")", "nil");
  expect(vm, "ZON:execute(0)", "nil");
  TEST_ASSERT_EQUAL_INT(1, fake_alarm().commands);
  TEST_ASSERT_EQUAL_STRING("9876", fake_alarm().code);
  TEST_ASSERT_EQUAL_INT(1, fake_alarm().nr);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(gate_alarm_objects::Target::Zone), static_cast<int>(fake_alarm().target));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(gate_alarm_objects::Action::Arm), static_cast<int>(fake_alarm().action));
  expect(vm, "ZON:set(2, \"555\")", "nil");
  expect(vm, "ZON:execute(1)", "nil");
  TEST_ASSERT_EQUAL_STRING("555", fake_alarm().code);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(gate_alarm_objects::Action::Disarm), static_cast<int>(fake_alarm().action));
  expect(vm, "OUT:execute(1)", "nil");
  TEST_ASSERT_EQUAL_STRING("9876", fake_alarm().code);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(gate_alarm_objects::Target::Output), static_cast<int>(fake_alarm().target));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(gate_alarm_objects::Action::SwitchOff), static_cast<int>(fake_alarm().action));
  expect(vm, "OUT:execute(7)", "nil");
  TEST_ASSERT_EQUAL_INT(3, fake_alarm().commands);
}

// Without a Satel object "_" sends the XML default AdminPassword 1111.
void test_code_without_satel_object()
{
  Vm vm;
  load(vm, "ZON = OBJECT:new(100, \"ZON\")\nZON:set(1, 4)\n");
  expect(vm, "ZON:execute(0)", "nil");
  TEST_ASSERT_EQUAL_STRING("1111", fake_alarm().code);
  TEST_ASSERT_EQUAL_INT(4, fake_alarm().nr);
}

// SatelOutput UserPassword: "_", 0 and 99999 are taken; 100000, "12a" and "" change nothing.
void test_output_password_range()
{
  Vm vm;
  load(vm, "OUT = OBJECT:new(102, \"OUT\")\n");
  expect(vm, "OUT:get(2)", "_");
  expect(vm, "OUT:set(2, 99999)", "nil");
  expect(vm, "OUT:get(2)", "99999");
  expect(vm, "OUT:set(2, 100000)", "nil");
  expect(vm, "OUT:get(2)", "99999");
  expect(vm, "OUT:set(2, \"12a\")", "nil");
  expect(vm, "OUT:get(2)", "99999");
  expect(vm, "OUT:set(2, \"\")", "nil");
  expect(vm, "OUT:get(2)", "99999");
  expect(vm, "OUT:set(2, 0)", "nil");
  expect(vm, "OUT:get(2)", "0");
  expect(vm, "OUT:set(2, \"_\")", "nil");
  expect(vm, "OUT:get(2)", "_");
}

// Pure helpers at their boundaries: Nr ranges, effective code.
void test_logic_boundaries()
{
  using namespace gate_alarm_objects;
  TEST_ASSERT_FALSE(nr_accepts(0, kSatelIoNrMax));
  TEST_ASSERT_TRUE(nr_accepts(256, kSatelIoNrMax));
  TEST_ASSERT_FALSE(nr_accepts(257, kSatelIoNrMax));
  TEST_ASSERT_TRUE(jablotron_update_accepts(500));
  TEST_ASSERT_FALSE(jablotron_update_accepts(499));
  TEST_ASSERT_TRUE(jablotron_update_accepts(25000));
  TEST_ASSERT_FALSE(jablotron_update_accepts(25001));
  TEST_ASSERT_FALSE(output_password_accepts(nullptr));
  TEST_ASSERT_TRUE(output_password_accepts("00000"));
  TEST_ASSERT_FALSE(output_password_accepts("000000"));
  TEST_ASSERT_EQUAL_STRING("a", effective_code("_", "a"));
  TEST_ASSERT_EQUAL_STRING("__", effective_code("__", "a"));
  TEST_ASSERT_EQUAL_INT(0, value_change(-1, -1).count);
}

// ---- Jablotron stubs --------------------------------------------------------------------------------------------

// Stub features: defaults stored and read back, Nr ranges, State / Value -1, methods ignored, no event after ticks.
void test_jablotron_stubs()
{
  Vm vm;
  load(vm, "JAB = OBJECT:new(150, \"JAB\")\nSEC = OBJECT:new(151, \"SEC\")\nJOU = OBJECT:new(152, \"JOU\")\n"
           "JDE = OBJECT:new(153, \"JDE\")\nev = 0\n"
           "for _, o in ipairs({SEC, JOU, JDE}) do\n"
           "  for e = 0, 2 do o:add_event(e, function() ev = ev + 1 end) end\n"
           "end\n");
  TEST_ASSERT_TRUE(gate_alarm_objects::jablotron_in_use());
  expect(vm, "JAB:get(0)", "1*1234");
  expect(vm, "JAB:get(1)", "1000");
  expect(vm, "JAB:set(1, 499)", "nil");
  expect(vm, "JAB:get(1)", "1000");
  expect(vm, "JAB:set(1, 25000)", "nil");
  expect(vm, "JAB:get(1)", "25000");
  expect(vm, "SEC:get(0)", "-1");
  expect(vm, "SEC:get(2)", "*");
  expect(vm, "SEC:set(1, 16)", "nil");
  expect(vm, "SEC:get(1)", "0");
  expect(vm, "SEC:set(1, 15)", "nil");
  expect(vm, "SEC:get(1)", "15");
  expect(vm, "JOU:get(0)", "-1");
  expect(vm, "JOU:get(2)", "*");
  expect(vm, "JOU:set(1, 129)", "nil");
  expect(vm, "JOU:set(1, 128)", "nil");
  expect(vm, "JOU:get(1)", "128");
  expect(vm, "JDE:get(0)", "-1");
  expect(vm, "JDE:set(1, 231)", "nil");
  expect(vm, "JDE:set(1, 230)", "nil");
  expect(vm, "JDE:get(1)", "230");
  expect(vm, "SEC:execute(0)", "nil");
  expect(vm, "SEC:execute(2)", "nil");
  expect(vm, "JOU:execute(0)", "nil");
  fake_alarm().state = 1;
  fake_alarm().zones[1] = 1;
  tick(vm);
  tick(vm);
  expect(vm, "ev", "0");
  expect(vm, "SEC:get(0)", "-1");
  TEST_ASSERT_EQUAL_INT(0, fake_alarm().commands);
  const char *names[8] = {};
  TEST_ASSERT_EQUAL_UINT(4, gate_alarm_objects::jablotron_objects(vm.state(), names, 8));
  TEST_ASSERT_EQUAL_STRING("JAB", names[0]);
  TEST_ASSERT_EQUAL_STRING("JDE", names[3]);
}

// ---- om.lua -----------------------------------------------------------------------------------------------------

// An om.lua with a user feature, a GATE Timer, Satel objects and a Jablotron stub loads and runs; without Jablotron
// objects jablotron_in_use() is false.
void test_om_lua_load()
{
  Vm vm;
  load(vm, "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\nmyFeature = 5\n"
           "TIM = OBJECT:new(6, \"TIM\")\nTIM:set(0, 100)\n"
           "SAT = OBJECT:new(103, \"SAT\")\nZON = OBJECT:new(100, \"ZON\")\nZON:set(1, 1)\n"
           "JDE = OBJECT:new(153, \"JDE\")\nJDE:set(1, 3)\n");
  expect(vm, "myFeature", "5");
  expect(vm, "TIM:get(0)", "100");
  expect(vm, "ZON:get(1)", "1");
  expect(vm, "JDE:get(1)", "3");
  TEST_ASSERT_TRUE(gate_alarm_objects::jablotron_in_use());
  Vm other;
  load(other, "SAT = OBJECT:new(103, \"SAT\")\n");
  TEST_ASSERT_FALSE(gate_alarm_objects::jablotron_in_use());
}

// Registers the GATE ALARM identity, then runs the suite.
int main()
{
  if (!clu_registry::register_all(clu_registry::Identity::GateAlarm, gate_alarm_objects::kAlarmRegistrations,
                                  gate_alarm_objects::kAlarmRegistrationCount))
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_registration_has_only_alarm_classes);
  RUN_TEST(test_alarm_indices_and_firmware);
  RUN_TEST(test_satel_defaults);
  RUN_TEST(test_satel_port_boundaries);
  RUN_TEST(test_satel_update_time_boundaries);
  RUN_TEST(test_satel_encryption_and_texts);
  RUN_TEST(test_satel_at_most_one);
  RUN_TEST(test_satel_state_from_port);
  RUN_TEST(test_no_port_defaults);
  RUN_TEST(test_link_events);
  RUN_TEST(test_zone_value_events);
  RUN_TEST(test_input_switch_events);
  RUN_TEST(test_set_nr_fires_on_change_only_on_difference);
  RUN_TEST(test_effective_code);
  RUN_TEST(test_code_without_satel_object);
  RUN_TEST(test_output_password_range);
  RUN_TEST(test_logic_boundaries);
  RUN_TEST(test_jablotron_stubs);
  RUN_TEST(test_om_lua_load);
  return UNITY_END();
}

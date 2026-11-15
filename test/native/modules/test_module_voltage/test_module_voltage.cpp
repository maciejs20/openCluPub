// Native tests of the one module supply voltage (D-38): 24.0 V, reported for every TF-Bus module type in
// the diagnostic JSON (`voltage`) and as PowerSupplyVoltage->Value of the Lua objects.
// Run: bash .claude/skills/openclu-coding/test.sh test_module_voltage

#include <unity.h>

#include <ArduinoJson.h>

#include <cstring>

#include "class_catalog.h"
#include "grenton_descriptors.h"
#include "clu_registry.h"
#include "../../support/registry.h"
#include "module_voltage.h"
#include "req_eval.h"
#include "../../support/main_lua.h"
#include "value_io/value_io.h"

// Unity hooks (no shared state).
void setUp() {}
void tearDown() {}

// The constant is 24.0 V, never 0 (the CLU treats 0 V as a supply failure).
void test_constant_is_24_volts()
{
  TEST_ASSERT_TRUE(grenton::proto::kModuleSupplyVoltage == 24.0);
}

// Diagnostic JSON: IO_MODULE_DIN_8 (0x1e), ANALOG_DIN (0x19), DIGITAL_INPUT_MINI_FM (0x37) and another
// type (0x9e) all report 24.0.
void test_diagnostic_voltage_same_for_every_type()
{
  grenton::proto::CluIdentity id;
  id.sn = 0x01020304;
  id.ip = "10.1.0.20";
  id.fw_ver = "5.15.12-2607";
  const std::uint8_t types[] = {0x1e, 0x19, 0x37, 0x9e};
  grenton::proto::TfbusModule modules[4];
  for (int i = 0; i < 4; ++i)
  {
    modules[i].sn = static_cast<std::uint32_t>(0x10 + i);
    modules[i].hw_type = types[i];
    modules[i].hw_ver = 1;
    modules[i].fw_type = 2;
    modules[i].fw_api_ver = 2;
    modules[i].fw_ver = "2.0.2";
  }
  JsonDocument doc;
  TEST_ASSERT_TRUE(grenton::proto::write_diagnostic_json(id, modules, doc));
  JsonArray list = doc["tfbusDiagnostic"].as<JsonArray>();
  TEST_ASSERT_EQUAL_UINT32(4u, list.size());
  for (JsonObject item : list)
  {
    TEST_ASSERT_TRUE(item["voltage"].as<double>() == 24.0);
  }
}

// Evaluates `expr` in `vm` and compares the text of the value with `expected`.
static void expect(grenton::runtime::Vm &vm, const char *expr, const char *expected)
{
  char out[64] = {};
  const grenton::runtime::ReqReply reply = vm.eval(expr, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind), out);
  TEST_ASSERT_EQUAL_STRING(expected, out);
}

// PowerSupplyVoltage->Value on IO_MODULE_DIN_8 (0x1e) and DIGITAL_INPUT_MINI_FM (0x37) reads 0 until the fixed
// supply report after the load (0.2.22, A-4), then 24 V; a module type without its own class 12 table (0x9e, not
// in the panel catalogue) keeps the plain cell 0.
void test_lua_voltage_same_for_every_type()
{
  const char *om = "m1 = OBJECT:new(2, 0x11, 0x1e, \"00000011\")\n"
                   "P1 = OBJECT:new(12, m1, 0, \"P1\")\n"
                   "m2 = OBJECT:new(2, 0x12, 0x37, \"00000012\")\n"
                   "P2 = OBJECT:new(12, m2, 0, \"P2\")\n"
                   "m3 = OBJECT:new(2, 0x13, 0x9e, \"00000013\")\n"
                   "P3 = OBJECT:new(12, m3, 0, \"P3\")\n";
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  expect(vm, "P1:get(0)", "0");
  modules_objects::value_io::report_supply_voltages(vm.state(), 2400);
  expect(vm, "P1:get(0)", "24");
  expect(vm, "P2:get(0)", "24");
  expect(vm, "P3:get(0)", "0");
}

// Registers the plugins and runs the tests.
int main()
{
  if (!test_support::register_all_classes())
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_constant_is_24_volts);
  RUN_TEST(test_diagnostic_voltage_same_for_every_type);
  RUN_TEST(test_lua_voltage_same_for_every_type);
  return UNITY_END();
}

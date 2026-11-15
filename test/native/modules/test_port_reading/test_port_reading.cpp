// Tests of the port values of the output state (lib/modules/grenton_devices port_reading.h): the value of every port
// kind, the fixed supply reading, the "no value" cases (unreported value input, not finite, out of range, unknown
// type) and the exact JSON form of a module behind GET /api/grenton/ports.
// Run: bash .claude/skills/openclu-coding/test.sh test_port_reading
#include <unity.h>

#include <ArduinoJson.h>

#include <cmath>
#include <cstring>
#include <limits>
#include <string>

#include "bsp/boards/kc868_a2v3/board_spec.h"
#include "grenton_devices.h"
#include "port_reading.h"

using grenton::devices::List;
using grenton::devices::ModuleReadings;
using grenton::devices::Outputs;
using grenton::devices::PortReading;
using grenton::devices::ReadingKind;

namespace
{

// Supply value the tests pass (the firmware passes grenton::proto::kModuleSupplyVoltage).
constexpr double kSupply = 24.0;

// Output state of the tests, rebuilt by build().
Outputs s_outputs;

// Appends a module of `type` with `sn` (and `hub`) to `list`; the test fails without memory.
grenton::devices::Module &add(List &list, const char *type, uint32_t sn, uint32_t hub = 0)
{
  grenton::devices::Module *module = grenton::devices::append_module(list, type);
  TEST_ASSERT_NOT_NULL(module);
  module->sn = sn;
  module->hub = hub;
  return *module;
}

// Rebuilds s_outputs from `list` (every value 0, nothing reported).
void build(const List &list)
{
  s_outputs = Outputs{};
  TEST_ASSERT_TRUE(grenton::devices::refresh_outputs(list, s_outputs));
}

// Reading of port `position` of module `m` of s_outputs.
PortReading at(uint8_t m, uint8_t position)
{
  return grenton::devices::port_reading(s_outputs.modules[m], position, kSupply);
}

// Asserts kind and value of `r`.
void expect(ReadingKind kind, double value, const PortReading &r)
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(kind), static_cast<int>(r.kind));
  // Unity is built without double support here: an exact comparison of the stored value.
  TEST_ASSERT_TRUE(std::fabs(value - r.value) < 1e-12);
}

// JSON text of module `m` of s_outputs.
std::string json_of(uint8_t m)
{
  ModuleReadings readings;
  TEST_ASSERT_TRUE(grenton::devices::module_readings(s_outputs, m, kSupply, readings));
  JsonDocument doc;
  grenton::devices::readings_to_json(readings, doc.to<JsonObject>());
  std::string out;
  serializeJson(doc, out);
  return out;
}

} // namespace

// Resets the shared state before every test.
void setUp()
{
  s_outputs = Outputs{};
}

// Nothing to clean after a test.
void tearDown() {}

// DOUT and DIN are Binary from value[]: 0 stays 0 (a real "off"), any non-zero is 1.
void test_binary_ports_from_value()
{
  List list;
  add(list, "IO_MODULE_DIN_8", 10);
  build(list);
  s_outputs.modules[0].value[0] = 1;  // dout0
  s_outputs.modules[0].value[9] = 7;  // din1
  expect(ReadingKind::Binary, 1.0, at(0, 0));
  expect(ReadingKind::Binary, 0.0, at(0, 1));
  expect(ReadingKind::Binary, 0.0, at(0, 8));
  expect(ReadingKind::Binary, 1.0, at(0, 9));
}

// The supply voltage of IO_MODULE_DIN_8 and DIGITAL_INPUT_MINI_FM is the fixed reading, never "no data".
void test_supply_voltage_is_fixed_reading()
{
  List list;
  add(list, "IO_MODULE_DIN_8", 10);
  add(list, "DIGITAL_INPUT_MINI_FM", 11);
  build(list);
  expect(ReadingKind::Number, kSupply, at(0, 16));
  expect(ReadingKind::Number, kSupply, at(1, 2));
}

// Locked fixed module (KC868-A2v3 set, op. 2026-11-09, Z-936, D7): an input port the table leaves unbound has no
// source and reads 0, the bound input reads its value, the supply voltage port is the fixed 24.0 V.
void test_locked_fixed_module_unbound_input_reads_zero()
{
  grenton::devices::set_module_set(board_spec::kc868_a2v3::kSpec.module_set, grenton::devices::kFixedSetHooks);
  List list;
  TEST_ASSERT_TRUE(grenton::devices::default_list(1000, list).ok());
  grenton::devices::set_module_set(board_model::ModuleSet{ nullptr, 0, false, false, false });
  TEST_ASSERT_EQUAL_STRING("", list.modules[0].target[10]); // din2
  build(list);
  s_outputs.modules[0].value[8] = 1; // din0, bound to DI1
  expect(ReadingKind::Binary, 0.0, at(0, 10));
  expect(ReadingKind::Binary, 1.0, at(0, 8));
  expect(ReadingKind::Number, 24.0, at(0, 16));
}

// ANALOG_DIN: an unbound AnalogIN without a report has no value, the unbound supply AnalogIN (ain6) is the fixed
// reading, a bound ain6 waits for its source, a reported AnalogIN shows its level, an AnalogOUT its level (0 included).
void test_analog_din_ports()
{
  List list;
  grenton::devices::Module &mod = add(list, "ANALOG_DIN", 20);
  std::strcpy(mod.target[0], "mqtt/a0");
  build(list);
  expect(ReadingKind::None, 0.0, at(0, 0));
  expect(ReadingKind::None, 0.0, at(0, 1));
  expect(ReadingKind::Number, kSupply, at(0, 6));
  s_outputs.modules[0].level[0] = 3.5;
  s_outputs.modules[0].reported[0] = true;
  expect(ReadingKind::Number, 3.5, at(0, 0));
  expect(ReadingKind::Number, 0.0, at(0, 7));
  s_outputs.modules[0].level[8] = 7.25;
  expect(ReadingKind::Number, 7.25, at(0, 8));

  List bound;
  grenton::devices::Module &b = add(bound, "ANALOG_DIN", 21);
  std::strcpy(b.target[6], "esp32/v1");
  build(bound);
  expect(ReadingKind::None, 0.0, at(0, 6));
}

// A 1-Wire sensor: no value until reported, its level after, none again when the source timed out.
void test_one_wire_temperature()
{
  List list;
  add(list, "DIGITAL_INPUT_MINI_FM", 30);
  grenton::devices::Module &s = add(list, "ONE_WIRE", 31, 30);
  std::strcpy(s.target[0], "onewire/28aa");
  build(list);
  expect(ReadingKind::None, 0.0, at(1, 0));
  TEST_ASSERT_TRUE(grenton::devices::set_value_level(s_outputs, 31, 0, 21.5625));
  TEST_ASSERT_TRUE(grenton::devices::set_value_reported(s_outputs, 31, 0, true));
  expect(ReadingKind::Number, 21.5625, at(1, 0));
  TEST_ASSERT_TRUE(grenton::devices::set_value_reported(s_outputs, 31, 0, false));
  expect(ReadingKind::None, 0.0, at(1, 0));
}

// A value that is not finite and a position at or past the port count have no value.
void test_not_finite_and_out_of_range()
{
  List list;
  add(list, "ANALOG_DIN", 40);
  build(list);
  s_outputs.modules[0].level[7] = std::numeric_limits<double>::quiet_NaN();
  expect(ReadingKind::None, 0.0, at(0, 7));
  s_outputs.modules[0].level[8] = std::numeric_limits<double>::infinity();
  expect(ReadingKind::None, 0.0, at(0, 8));
  expect(ReadingKind::Number, 0.0, at(0, 10));
  expect(ReadingKind::None, 0.0, at(0, 11));
  expect(ReadingKind::None, 0.0, at(0, 255));
}

// An unknown type has no port values.
void test_unknown_type()
{
  List list;
  add(list, "IO_MODULE_DIN_8", 50);
  build(list);
  std::strcpy(s_outputs.modules[0].type, "NOPE");
  expect(ReadingKind::None, 0.0, at(0, 0));
}

// module_readings: one reading per port, false (and `out` untouched) past the last module.
void test_module_readings_index()
{
  List list;
  add(list, "IO_MODULE_DIN_8", 60);
  add(list, "DIGITAL_INPUT_MINI_FM", 61);
  build(list);
  ModuleReadings r;
  TEST_ASSERT_TRUE(grenton::devices::module_readings(s_outputs, 1, kSupply, r));
  TEST_ASSERT_EQUAL_UINT32(61, r.sn);
  TEST_ASSERT_EQUAL_UINT8(3, r.count);
  r.sn = 99;
  TEST_ASSERT_FALSE(grenton::devices::module_readings(s_outputs, 2, kSupply, r));
  TEST_ASSERT_EQUAL_UINT32(99, r.sn);
  const Outputs empty;
  TEST_ASSERT_FALSE(grenton::devices::module_readings(empty, 0, kSupply, r));
}

// Exact JSON of an IO_MODULE_DIN_8 (17 ports: 8 DOUT, 8 DIN, supply).
void test_json_io_module()
{
  List list;
  add(list, "IO_MODULE_DIN_8", 100000003);
  build(list);
  s_outputs.modules[0].value[2] = 1;
  s_outputs.modules[0].value[15] = 1;
  TEST_ASSERT_EQUAL_STRING("{\"sn\":100000003,\"v\":[0,0,1,0,0,0,0,0,0,0,0,0,0,0,0,1,24]}", json_of(0).c_str());
}

// Exact JSON of an ANALOG_DIN with null for the unreported inputs and numbers rounded to a thousandth.
void test_json_analog_rounding_and_null()
{
  List list;
  add(list, "ANALOG_DIN", 100000005);
  build(list);
  s_outputs.modules[0].level[1] = 0.1 + 0.2;
  s_outputs.modules[0].reported[1] = true;
  s_outputs.modules[0].level[2] = 9.8765;
  s_outputs.modules[0].reported[2] = true;
  s_outputs.modules[0].level[7] = 2.5;
  TEST_ASSERT_EQUAL_STRING("{\"sn\":100000005,\"v\":[null,0.3,9.877,null,null,null,24,2.5,0,0,0]}",
                           json_of(0).c_str());
}

// Exact JSON of a 1-Wire sensor with a negative temperature.
void test_json_negative_temperature()
{
  List list;
  add(list, "DIGITAL_INPUT_MINI_FM", 70);
  grenton::devices::Module &s = add(list, "ONE_WIRE", 71, 70);
  std::strcpy(s.target[0], "onewire/28bb");
  build(list);
  TEST_ASSERT_TRUE(grenton::devices::set_value_level(s_outputs, 71, 0, -10.0625));
  TEST_ASSERT_TRUE(grenton::devices::set_value_reported(s_outputs, 71, 0, true));
  TEST_ASSERT_EQUAL_STRING("{\"sn\":71,\"v\":[-10.063]}", json_of(1).c_str());
}

// readings_to_json cuts a count above the array to the array, and writes null for a kind byte it does not know.
void test_json_count_cut_and_unknown_kind()
{
  ModuleReadings readings;
  readings.sn = 5;
  readings.count = 200;
  for (PortReading &r : readings.port)
  {
    r.kind = ReadingKind::Binary;
    r.value = 1.0;
  }
  readings.port[1].kind = static_cast<ReadingKind>(9);
  JsonDocument doc;
  grenton::devices::readings_to_json(readings, doc.to<JsonObject>());
  std::string out;
  serializeJson(doc, out);
  TEST_ASSERT_EQUAL_STRING("{\"sn\":5,\"v\":[1,null,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1]}", out.c_str());
}

// Runs every test of the port values.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_binary_ports_from_value);
  RUN_TEST(test_supply_voltage_is_fixed_reading);
  RUN_TEST(test_analog_din_ports);
  RUN_TEST(test_one_wire_temperature);
  RUN_TEST(test_not_finite_and_out_of_range);
  RUN_TEST(test_unknown_type);
  RUN_TEST(test_module_readings_index);
  RUN_TEST(test_json_io_module);
  RUN_TEST(test_locked_fixed_module_unbound_input_reads_zero);
  RUN_TEST(test_json_analog_rounding_and_null);
  RUN_TEST(test_json_negative_temperature);
  RUN_TEST(test_json_count_cut_and_unknown_kind);
  return UNITY_END();
}

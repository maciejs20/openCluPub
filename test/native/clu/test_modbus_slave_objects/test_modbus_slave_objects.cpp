// Tests of the GATE slave objects ModbusSlaveConfigRTU (class 202) and ModbusSlaveRTU (class 204,
// lib/clu/gate_objects/src/modbus_slave): defaults and setters with the OM ranges, maxInstances 1 of class 202, the
// map published from the objects (unit, table, address, width, endianness, InitialValue), a master write that
// becomes Value with OnValueChange, SetValue read back by a master, data types and widths, the serial format of 202,
// the slave role that silences the ModbusRTU objects, and the emergency check of float 16/48.  The transport is a
// fake slave port holding a real modbus_rtu::SlaveMap, so the requests run through the same serve as on the board.
// Run: bash .claude/skills/openclu-coding/test.sh test_modbus_slave_objects

#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "class_catalog.h"
#include "clu_registry.h"
#include "gate_objects.h"
#include "modbus_slave.h"
#include "modbus_slave/slave_model.h"
#include "req_eval.h"
#include "../../support/main_lua.h"

using grenton::runtime::Vm;

namespace
{

// Fake slave port: the last published map in a SlaveMap, the serial format, and counters.
struct FakeSlave
{
  bool active = false;
  modbus_rtu::SerialParams serial;
  modbus_rtu::SlaveRegister entries[16];
  std::uint16_t queue[16] = {};
  modbus_rtu::SlaveMap map;
  int publishes = 0;
  bool refuse = false;
};

FakeSlave s_fake;

// SlavePort::publish of the fake: copies the map (refused on demand).
bool fake_publish(const modbus_rtu::SerialParams *serial, const modbus_rtu::SlaveRegister *entries,
                  std::uint16_t count)
{
  if (s_fake.refuse || count > 16)
  {
    return false;
  }
  s_fake.publishes += 1;
  s_fake.active = serial != nullptr;
  if (serial != nullptr)
  {
    s_fake.serial = *serial;
  }
  const std::uint16_t n = serial != nullptr ? count : 0;
  for (std::uint16_t i = 0; i < n; ++i)
  {
    s_fake.entries[i] = entries[i];
  }
  s_fake.map.init(s_fake.entries, s_fake.queue, n);
  return true;
}

// SlavePort::set of the fake.
bool fake_set(std::uint16_t index, const std::uint16_t *regs)
{
  return s_fake.map.set(index, regs);
}

// SlavePort::take of the fake.
bool fake_take(std::uint16_t &index, std::uint16_t *regs)
{
  return s_fake.map.take(index, regs);
}

// Fresh fake installed as the slave port.
void use_fake()
{
  s_fake.active = false;
  s_fake.serial = {};
  s_fake.publishes = 0;
  s_fake.refuse = false;
  s_fake.map.init(s_fake.entries, s_fake.queue, 0);
  gate_objects::SlavePort port;
  port.publish = &fake_publish;
  port.set = &fake_set;
  port.take = &fake_take;
  gate_objects::set_slave_port(port);
}

// Bytes of `v` with the CRC appended (low byte first).
std::vector<std::uint8_t> with_crc(std::vector<std::uint8_t> v)
{
  const std::uint16_t c = modbus_rtu::crc16(v.data(), v.size());
  v.push_back(static_cast<std::uint8_t>(c & 0xFF));
  v.push_back(static_cast<std::uint8_t>(c >> 8));
  return v;
}

// A master request served by the fake's map; the reply without its CRC.
std::vector<std::uint8_t> master(std::vector<std::uint8_t> req)
{
  const std::vector<std::uint8_t> f = with_crc(std::move(req));
  std::uint8_t out[modbus_rtu::kMaxAdu] = {};
  std::size_t len = 0;
  std::uint8_t ex = 0;
  if (s_fake.map.serve(f.data(), f.size(), out, sizeof out, len, ex) != modbus_rtu::ServeResult::Reply || len < 2)
  {
    return {};
  }
  return std::vector<std::uint8_t>(out, out + len - 2);
}

// Loads `om` into `vm` (opened here); fails the test when the load fails.
void load(Vm &vm, const char *om)
{
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
}

// Evaluates `expr` and checks the readable answer `expected`.
void expect(Vm &vm, const char *expr, const char *expected)
{
  char out[128] = {};
  const grenton::runtime::ReqReply reply = vm.eval(expr, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind),
                                expr);
  TEST_ASSERT_EQUAL_STRING_MESSAGE(expected, out, expr);
}

// One host step followed by the event queue.
void step(Vm &vm, std::uint32_t now)
{
  gate_objects::modbus_step(vm.state(), now);
  vm.poll_jobs(now);
}

// Loads a script with the GATE CLU object, a slave config CFG (when `with_config`), the slave object S configured
// by `setup`, and an OnValueChange handler counting into `n`; then one step publishes the map.
void load_slave(Vm &vm, const char *setup, bool with_config = true)
{
  use_fake();
  char om[1024];
  std::snprintf(om, sizeof om,
                "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\n%s"
                "S = OBJECT:new(204, \"S\")\nn = 0\n"
                "S:add_event(0, function() n = n + 1 end)\n%s",
                with_config ? "CFG = OBJECT:new(202, \"CFG\")\n" : "", setup);
  load(vm, om);
  step(vm, 0);
}

} // namespace

// Unity hooks: nothing to set up.
void setUp()
{
}

// Unity hooks: the fake is reset by each load.
void tearDown()
{
}

// Defaults of the csv: 202 19200 / 0 / 0; 204 unit 0, register 0, holding, unsigned, 16 bits, endianness 1, Value 0;
// InitialValue cannot be read (empty host answer, as ModbusRTU InitialValue).
void test_defaults()
{
  Vm vm;
  load_slave(vm, "");
  expect(vm, "CFG:get(1)", "19200");
  expect(vm, "CFG:get(2)", "0");
  expect(vm, "CFG:get(3)", "0");
  expect(vm, "S:get(2)", "0");
  expect(vm, "S:get(3)", "0");
  expect(vm, "S:get(4)", "2");
  expect(vm, "S:get(6)", "0");
  expect(vm, "S:get(7)", "16");
  expect(vm, "S:get(8)", "1");
  expect(vm, "S:get(10)", "0");
  expect(vm, "S:get(11)", "0");
  expect(vm, "S:get(9)", ""); // no get in the XML: the host answer of such a feature
}

// Setters take the XML ranges and lists, other values change nothing.
void test_setters_and_refusals()
{
  Vm vm;
  load_slave(vm, "");
  expect(vm, "(function() CFG:set(1, 9600) CFG:set(1, 9601) CFG:set(2, 2) CFG:set(2, 3) CFG:set(3, 2) "
             "CFG:set(3, -1) end)()",
         "nil");
  expect(vm, "CFG:get(1)", "9600");
  expect(vm, "CFG:get(2)", "2");
  expect(vm, "CFG:get(3)", "2");
  expect(vm, "(function() S:set(2, 247) S:set(2, 256) S:set(3, 65535) S:set(3, 65536) S:set(4, 3) S:set(4, 4) "
             "S:set(6, 2) S:set(6, 3) S:set(7, 64) S:set(7, 24) S:set(8, 0) S:set(8, 4) end)()",
         "nil");
  expect(vm, "S:get(2)", "247");
  expect(vm, "S:get(3)", "65535");
  expect(vm, "S:get(4)", "3");
  expect(vm, "S:get(6)", "2");
  expect(vm, "S:get(7)", "64");
  expect(vm, "S:get(8)", "0");
}

// maxInstances 1: a second ModbusSlaveConfigRTU is nil; a new script may create one again.
void test_config_max_instances()
{
  Vm vm;
  load_slave(vm, "CFG2 = OBJECT:new(202, \"CFG2\")\n");
  expect(vm, "CFG2", "nil");
  expect(vm, "CFG:get(1)", "19200");
  Vm vm2;
  load_slave(vm2, "");
  expect(vm2, "CFG:get(1)", "19200");
}

// The published map and serial format: unit, address, table, width; InitialValue as the first Value.
void test_map_from_objects()
{
  Vm vm;
  load_slave(vm, "CFG:set(1, 38400)\nCFG:set(2, 2)\nCFG:set(3, 2)\n"
                 "S:set(2, 5)\nS:set(3, 100)\nS:set(7, 32)\nS:set(8, 0)\nS:set(9, \"70000\")\n");
  TEST_ASSERT_TRUE(s_fake.active);
  TEST_ASSERT_EQUAL_UINT32(38400, s_fake.serial.baud);
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_rtu::Parity::Even), static_cast<int>(s_fake.serial.parity));
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_rtu::StopBits::Two), static_cast<int>(s_fake.serial.stop));
  TEST_ASSERT_EQUAL(1, s_fake.map.count());
  expect(vm, "S:get(10)", "70000");
  expect(vm, "S:get(11)", "70000");
  // 70000 = 0x00011170, big-endian words (Endianness 0).
  const std::vector<std::uint8_t> want = {5, 3, 4, 0x00, 0x01, 0x11, 0x70};
  TEST_ASSERT_TRUE(want == master({5, 3, 0, 100, 0, 2}));
  // A configuration change publishes again: Endianness 1 (low word first).
  expect(vm, "S:set(8, 1)", "nil");
  step(vm, 0);
  const std::vector<std::uint8_t> le = {5, 3, 4, 0x11, 0x70, 0x00, 0x01};
  TEST_ASSERT_TRUE(le == master({5, 3, 0, 100, 0, 2}));
}

// A master write becomes Value and fires OnValueChange once; the same value again fires nothing.
void test_master_write_fires_change()
{
  Vm vm;
  load_slave(vm, "S:set(2, 1)\nS:set(3, 10)\nS:set(6, 1)\n");
  TEST_ASSERT_FALSE(master({1, 6, 0, 10, 0xFF, 0xFE}).empty());
  step(vm, 20);
  expect(vm, "S:get(10)", "-2");
  expect(vm, "n", "1");
  master({1, 6, 0, 10, 0xFF, 0xFE});
  step(vm, 40);
  expect(vm, "n", "1");
}

// SetValue is read by a master and fires no OnValueChange; a value outside the type is ignored.
void test_set_value_read_by_master()
{
  Vm vm;
  load_slave(vm, "S:set(2, 1)\nS:set(3, 10)\n");
  expect(vm, "S:execute(0, \"1234\")", "nil");
  expect(vm, "S:get(10)", "1234");
  const std::vector<std::uint8_t> want = {1, 3, 2, 0x04, 0xD2};
  TEST_ASSERT_TRUE(want == master({1, 3, 0, 10, 0, 1}));
  step(vm, 20);
  expect(vm, "n", "0");
  expect(vm, "S:execute(0, \"70000\")", "nil");
  expect(vm, "S:execute(0, \"abc\")", "nil");
  expect(vm, "S:get(10)", "1234");
  expect(vm, "S:execute(0, 7)", "nil");
  expect(vm, "S:get(10)", "7");
}

// Float 32, signed 64 and a coil: encode, decode and a master write.
void test_types_and_widths()
{
  Vm vm;
  load_slave(vm, "S:set(2, 1)\nS:set(3, 0)\nS:set(6, 2)\nS:set(7, 32)\nS:set(8, 0)\nS:set(9, \"1.5\")\n"
                 "C = OBJECT:new(204, \"C\")\nC:set(2, 1)\nC:set(3, 4)\nC:set(4, 0)\n"
                 "C:add_event(0, function() n = n + 10 end)\n"
                 "L = OBJECT:new(204, \"L\")\nL:set(2, 1)\nL:set(3, 20)\nL:set(6, 1)\nL:set(7, 64)\nL:set(8, 0)\n");
  const std::vector<std::uint8_t> f = {1, 3, 4, 0x3F, 0xC0, 0x00, 0x00};
  TEST_ASSERT_TRUE(f == master({1, 3, 0, 0, 0, 2}));
  expect(vm, "S:get(10)", "1.50");
  master({1, 5, 0, 4, 0xFF, 0x00});
  master({1, 16, 0, 20, 0, 4, 8, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x9C});
  step(vm, 20);
  expect(vm, "C:get(10)", "1");
  expect(vm, "L:get(10)", "-100");
  expect(vm, "n", "10");
  expect(vm, "C:execute(0, 2)", "nil");
  expect(vm, "C:get(10)", "1");
  expect(vm, "C:execute(0, 0)", "nil");
  const std::vector<std::uint8_t> off = {1, 1, 1, 0};
  TEST_ASSERT_TRUE(off == master({1, 1, 0, 4, 0, 1}));
}

// Without a ModbusSlaveConfigRTU the port is no slave; a ModbusRTU object starts no transfer in the slave role.
void test_slave_role()
{
  Vm vm;
  load_slave(vm, "S:set(2, 1)\n", false);
  TEST_ASSERT_FALSE(s_fake.active);
  TEST_ASSERT_FALSE(gate_objects::modbus_slave_mode());
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, gate_objects::modbus_due_left_ms(0, 5, 20));
  Vm vm2;
  load_slave(vm2, "MB = OBJECT:new(203, \"MB\")\nMB:set(5, 2)\n");
  TEST_ASSERT_TRUE(gate_objects::modbus_slave_mode());
  expect(vm2, "MB:execute(0)", "nil");
  TEST_ASSERT_EQUAL_UINT32(20, gate_objects::modbus_due_left_ms(0, 5, 20));
}

// A refused publish is retried on the next step; a SetValue the port refused republishes the map.
void test_publish_retry()
{
  Vm vm;
  use_fake();
  s_fake.refuse = true;
  const char *om = "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\nCFG = OBJECT:new(202, \"CFG\")\n"
                   "S = OBJECT:new(204, \"S\")\nS:set(2, 1)\n";
  load(vm, om);
  step(vm, 0);
  TEST_ASSERT_FALSE(s_fake.active);
  TEST_ASSERT_EQUAL_UINT32(20, gate_objects::modbus_due_left_ms(0, 5, 20));
  s_fake.refuse = false;
  step(vm, 20);
  TEST_ASSERT_TRUE(s_fake.active);
  TEST_ASSERT_EQUAL(1, s_fake.publishes);
}

// Float with width 16 or 48 is the configuration that sends the GATE into emergency mode.
void test_emergency_float()
{
  Vm vm;
  load_slave(vm, "S:set(6, 2)\nS:set(7, 48)\n");
  TEST_ASSERT_TRUE(gate_objects::modbus_emergency_slot() >= 0);
  TEST_ASSERT_EQUAL(0, s_fake.map.count());
  Vm vm2;
  load_slave(vm2, "S:set(6, 2)\nS:set(7, 64)\n");
  TEST_ASSERT_EQUAL(-1, gate_objects::modbus_emergency_slot());
  gate_objects::slave::Config c;
  c.data_type = 2;
  c.data_width = 16;
  TEST_ASSERT_TRUE(gate_objects::slave::needs_emergency(c));
  c.data_width = 32;
  TEST_ASSERT_FALSE(gate_objects::slave::needs_emergency(c));
}

// Registers the GATE classes, then the tests.
int main()
{
  if (!clu_registry::register_all(clu_registry::Identity::GateModbus, gate_objects::kRegistrations,
                                  gate_objects::kRegistrationCount))
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_defaults);
  RUN_TEST(test_setters_and_refusals);
  RUN_TEST(test_config_max_instances);
  RUN_TEST(test_map_from_objects);
  RUN_TEST(test_master_write_fires_change);
  RUN_TEST(test_set_value_read_by_master);
  RUN_TEST(test_types_and_widths);
  RUN_TEST(test_slave_role);
  RUN_TEST(test_publish_retry);
  RUN_TEST(test_emergency_float);
  return UNITY_END();
}

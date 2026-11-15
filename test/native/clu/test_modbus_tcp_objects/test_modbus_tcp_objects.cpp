// Tests of the GATE Modbus TCP objects ModbusClient (class 205) and ModbusServer (class 206,
// lib/clu/gate_objects/src/modbus_tcp): defaults and setters with the OM ranges, the client transaction framed as a
// Modbus TCP ADU and answered by a fake server (a real SlaveMap served through modbus_tcp::serve, so the bytes run
// through the same code as on the board), unit 255, the SocketAddress, the errors (connection -7, no socket -7,
// timeout -2, exception, unusable address -6) with OnError, a busy connection retried, polls, WriteValue, waiting
// ReadValue, the reset, the server map grouped by port with master writes, OnValueChange and SetValue, and the
// emergency check of float 16/48.
// Run: bash .claude/skills/openclu-coding/test.sh test_modbus_tcp_objects

#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "class_catalog.h"
#include "clu_registry.h"
#include "gate_objects.h"
#include "modbus_slave.h"
#include "modbus_tcp.h"
#include "req_eval.h"
#include "../../support/main_lua.h"

using grenton::runtime::Vm;

namespace
{

// Fake TCP port of the client objects: a Modbus TCP server with one holding register (unit 255, address 2) and one
// coil (unit 255, address 4).  submit frames the job's request; take serves it unless the test holds or fails it.
struct FakeTcp
{
  gate_objects::TcpJob job;
  int submits = 0;
  std::uint32_t ticket = 0;
  modbus_rtu::SubmitResult submit_answer = modbus_rtu::SubmitResult::Ok;
  bool hold = false;
  bool full_while_busy = false;
  bool busy = false;
  modbus_rtu::TxError fail = modbus_rtu::TxError::None;
  int cancels = 0;
  modbus_rtu::SlaveRegister entries[2];
  std::uint16_t queue[2] = {};
  modbus_rtu::SlaveMap map;
  std::uint16_t tid = 0;
};

FakeTcp s_tcp;

// TcpPort::submit of the fake: Full while a transaction is out (when asked), else records the job.
modbus_rtu::SubmitResult fake_submit(const gate_objects::TcpJob &job, std::uint32_t &ticket)
{
  if (s_tcp.submit_answer != modbus_rtu::SubmitResult::Ok)
  {
    return s_tcp.submit_answer;
  }
  if (s_tcp.full_while_busy && s_tcp.busy)
  {
    return modbus_rtu::SubmitResult::Full;
  }
  s_tcp.job = job;
  s_tcp.submits += 1;
  s_tcp.ticket += 1;
  s_tcp.busy = true;
  ticket = s_tcp.ticket;
  return modbus_rtu::SubmitResult::Ok;
}

// TcpPort::take of the fake: the request framed, served by the map and parsed back (the board's byte path).
modbus_rtu::TakeResult fake_take(std::uint32_t ticket, modbus_rtu::Result &out)
{
  if (ticket != s_tcp.ticket || !s_tcp.busy)
  {
    return modbus_rtu::TakeResult::Unknown;
  }
  if (s_tcp.hold)
  {
    return modbus_rtu::TakeResult::Pending;
  }
  s_tcp.busy = false;
  out = {};
  if (s_tcp.fail != modbus_rtu::TxError::None)
  {
    out.error = s_tcp.fail;
    return modbus_rtu::TakeResult::Done;
  }
  std::uint8_t req[modbus_tcp::kBufferBytes] = {};
  std::uint8_t rep[modbus_tcp::kBufferBytes] = {};
  s_tcp.tid = static_cast<std::uint16_t>(s_tcp.tid + 1);
  const std::size_t n = modbus_tcp::build_request(s_tcp.job.request, s_tcp.tid, req, sizeof req);
  std::size_t rep_len = 0;
  std::uint8_t ex = 0;
  if (n == 0 || modbus_tcp::serve(s_tcp.map, req, n, rep, sizeof rep, rep_len, ex) != modbus_rtu::ServeResult::Reply)
  {
    out.error = modbus_rtu::TxError::Timeout;
    return modbus_rtu::TakeResult::Done;
  }
  out.error = modbus_tcp::parse_response(s_tcp.job.request, s_tcp.tid, rep, rep_len, out.response);
  return modbus_rtu::TakeResult::Done;
}

// TcpPort::cancel of the fake: counted, the transaction dropped.
void fake_cancel(std::uint32_t)
{
  s_tcp.cancels += 1;
  s_tcp.busy = false;
}

// Fresh fake server installed as the TCP port.
void use_fake()
{
  s_tcp = {};
  s_tcp.entries[0].unit = 255;
  s_tcp.entries[0].type = modbus_rtu::RegisterType::HoldingRegisters;
  s_tcp.entries[0].address = 2;
  s_tcp.entries[0].regs[0] = 1234;
  s_tcp.entries[1].unit = 255;
  s_tcp.entries[1].type = modbus_rtu::RegisterType::Coils;
  s_tcp.entries[1].address = 4;
  s_tcp.map.init(s_tcp.entries, s_tcp.queue, 2);
  gate_objects::TcpPort port;
  port.submit = &fake_submit;
  port.take = &fake_take;
  port.cancel = &fake_cancel;
  gate_objects::set_tcp_port(port);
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

// Evaluates `expr` and checks that it yielded (a waiting call).
void expect_pending(Vm &vm, const char *expr)
{
  char out[128] = {};
  const grenton::runtime::ReqReply reply = vm.eval(expr, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(grenton::runtime::ReqKind::Pending), static_cast<int>(reply.kind),
                                expr);
}

// One host step at `now` followed by the event queue and the parked coroutines.
void step(Vm &vm, std::uint32_t now)
{
  gate_objects::modbus_step(vm.state(), now);
  vm.poll_jobs(now);
}

// Fresh fake and a script with the GATE CLU object and client MC at 10.0.0.5, register 2, handlers logging into
// `log` (C, R, W, E); `setup` holds extra lines.
void load_client(Vm &vm, const char *setup, bool handlers = true)
{
  use_fake();
  char om[1024];
  std::snprintf(om, sizeof om,
                "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\nMC = OBJECT:new(205, \"MC\")\nlog = \"\"\n"
                "function clear() log = \"\" end\n"
                "function readwait() MC:execute(0); seen = MC:get(19) end\n"
                "MC:set(1, \"10.0.0.5\")\nMC:set(5, 2)\n%s%s",
                setup,
                handlers ? "MC:add_event(0, function() log = log .. \"C\" end)\n"
                           "MC:add_event(1, function() log = log .. \"R\" end)\n"
                           "MC:add_event(2, function() log = log .. \"W\" end)\n"
                           "MC:add_event(3, function() log = log .. \"E\" end)\n"
                         : "");
  load(vm, om);
}

// Server request: the ADU `v` arrived on `port`; the reply bytes (empty for none).
std::vector<std::uint8_t> request(Vm &vm, std::uint16_t port, const std::vector<std::uint8_t> &v)
{
  std::uint8_t buf[modbus_tcp::kBufferBytes] = {};
  std::uint8_t out[modbus_tcp::kBufferBytes] = {};
  std::memcpy(buf, v.data(), v.size());
  std::size_t out_len = 0;
  if (!gate_objects::modbus_server_serve(vm.state(), port, buf, v.size(), out, sizeof out, out_len))
  {
    return {};
  }
  vm.poll_jobs(0);
  return std::vector<std::uint8_t>(out, out + out_len);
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

// ---- ModbusClient (205) ---------------------------------------------------------------------------------------

// Defaults of the csv: SocketAddress empty, DeviceAddress 255, ResponseTimeout 1500, RefreshInterval 1000,
// RegisterAddress 0, holding, count 1, unsigned 16 bits, endianness 1, Divisor "1"; state 0; InitialValue unreadable.
void test_client_defaults()
{
  Vm vm;
  use_fake();
  load(vm, "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\nMC = OBJECT:new(205, \"MC\")\n");
  expect(vm, "MC:get(1)", "");
  expect(vm, "MC:get(2)", "255");
  expect(vm, "MC:get(3)", "1500");
  expect(vm, "MC:get(4)", "1000");
  expect(vm, "MC:get(5)", "0");
  expect(vm, "MC:get(7)", "2");
  expect(vm, "MC:get(8)", "0");
  expect(vm, "MC:get(9)", "1");
  expect(vm, "MC:get(11)", "0");
  expect(vm, "MC:get(12)", "16");
  expect(vm, "MC:get(13)", "1");
  expect(vm, "MC:get(14)", "16");
  expect(vm, "MC:get(16)", "1");
  expect(vm, "MC:get(17)", "0");
  expect(vm, "MC:get(18)", "");
  expect(vm, "MC:get(19)", "0");
  expect(vm, "MC:get(20)", "0");
  expect(vm, "MC:get(21)", "0");
  expect(vm, "MC:get(22)", "0");
}

// Setters take the XML ranges (ResponseTimeout 25-6400, DeviceAddress 0-255) and SocketAddress texts below 32
// characters; other values change nothing.
void test_client_setters()
{
  Vm vm;
  load_client(vm, "");
  expect(vm, "(function() MC:set(3, 24) MC:set(3, 25) MC:set(2, 256) MC:set(2, 0) MC:set(4, 300001) end)()", "nil");
  expect(vm, "MC:get(3)", "25");
  expect(vm, "MC:get(2)", "0");
  expect(vm, "MC:get(4)", "1000");
  expect(vm, "(function() MC:set(1, \"192.168.100.200:65535\") MC:set(1, string.rep(\"1\", 32)) end)()", "nil");
  expect(vm, "MC:get(1)", "192.168.100.200:65535");
}

// The initial read goes to 10.0.0.5:502 with unit 255 and the client's timeout; the fake server's register becomes
// Value with OnValueChange; ErrorCode 0, IsValueValid 1.
void test_client_initial_read()
{
  Vm vm;
  load_client(vm, "");
  step(vm, 0);
  TEST_ASSERT_EQUAL(1, s_tcp.submits);
  TEST_ASSERT_EQUAL_HEX32(0x0A000005, s_tcp.job.ip);
  TEST_ASSERT_EQUAL(502, s_tcp.job.port);
  TEST_ASSERT_EQUAL(1500, s_tcp.job.timeout_ms);
  TEST_ASSERT_EQUAL(255, s_tcp.job.request.unit);
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_rtu::Function::ReadHoldingRegisters),
                    static_cast<int>(s_tcp.job.request.fc));
  TEST_ASSERT_EQUAL(2, s_tcp.job.request.address);
  step(vm, 0);
  expect(vm, "MC:get(19)", "1234");
  expect(vm, "MC:get(21)", "1");
  expect(vm, "MC:get(22)", "0");
  expect(vm, "log", "C");
}

// Polls follow RefreshInterval; a port in SocketAddress reaches the job; a busy connection (Full) is retried on the
// next step without losing the poll.
void test_client_polls_and_busy_connection()
{
  Vm vm;
  load_client(vm, "MC:set(1, \"10.0.0.5:1502\")\nMC2 = OBJECT:new(205, \"MC2\")\nMC2:set(1, \"10.0.0.5:1502\")\n"
                  "MC2:set(5, 2)\n");
  s_tcp.full_while_busy = true;
  step(vm, 0);
  TEST_ASSERT_EQUAL(1, s_tcp.submits);
  TEST_ASSERT_EQUAL(1502, s_tcp.job.port);
  step(vm, 0); // MC's result taken; MC2 starts now
  TEST_ASSERT_EQUAL(2, s_tcp.submits);
  step(vm, 0);
  expect(vm, "MC2:get(19)", "1234");
  step(vm, 999);
  TEST_ASSERT_EQUAL(2, s_tcp.submits);
  step(vm, 1000);
  TEST_ASSERT_EQUAL(3, s_tcp.submits);
  // While a transaction is out the loop pass is the in-flight pace, never a busy loop.
  TEST_ASSERT_EQUAL(5u, gate_objects::modbus_due_left_ms(1000, 5, 20));
}

// Errors: a failed connection is -7 with OnError and IsValueValid 0; no socket at submit is -7; a timeout is -2;
// a server exception keeps its code; an unusable SocketAddress is -6.
void test_client_errors()
{
  Vm vm;
  load_client(vm, "");
  step(vm, 0);
  step(vm, 0);
  expect(vm, "clear()", "nil");
  s_tcp.fail = modbus_rtu::TxError::Aborted;
  step(vm, 1000);
  step(vm, 1000);
  expect(vm, "MC:get(22)", "-7");
  expect(vm, "MC:get(21)", "0");
  expect(vm, "log", "E");
  s_tcp.fail = modbus_rtu::TxError::Timeout;
  step(vm, 2000);
  step(vm, 2000);
  expect(vm, "MC:get(22)", "-2");
  s_tcp.fail = modbus_rtu::TxError::None;
  s_tcp.submit_answer = modbus_rtu::SubmitResult::NoBus;
  step(vm, 3000);
  expect(vm, "MC:get(22)", "-7");
  s_tcp.submit_answer = modbus_rtu::SubmitResult::Ok;
  expect(vm, "MC:set(5, 9)", "nil");
  step(vm, 4000);
  step(vm, 4000);
  expect(vm, "MC:get(22)", "2");
  expect(vm, "MC:set(1, \"server.local\")", "nil");
  const int before = s_tcp.submits;
  step(vm, 5000);
  TEST_ASSERT_EQUAL(before, s_tcp.submits);
  expect(vm, "MC:get(22)", "-6");
}

// WriteValue writes the holding register on the server (FC 6), OnValueWritten and OnValueChange follow; a coil write
// uses FC 5.
void test_client_write()
{
  Vm vm;
  load_client(vm, "MC:set(4, 0)\n");
  step(vm, 0);
  step(vm, 0);
  expect(vm, "clear()", "nil");
  expect(vm, "MC:execute(1, 77)", "nil");
  step(vm, 10);
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_rtu::Function::WriteSingleRegister),
                    static_cast<int>(s_tcp.job.request.fc));
  step(vm, 10);
  TEST_ASSERT_EQUAL(77, s_tcp.entries[0].regs[0]);
  expect(vm, "MC:get(19)", "77");
  expect(vm, "log", "CW");
  expect(vm, "(function() MC:set(7, 0) MC:set(5, 4) end)()", "nil");
  expect(vm, "MC:execute(1, 1)", "nil");
  step(vm, 20);
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_rtu::Function::WriteSingleCoil), static_cast<int>(s_tcp.job.request.fc));
  step(vm, 20);
  TEST_ASSERT_EQUAL(1, s_tcp.entries[1].regs[0]);
}

// Without an OnValueRead handler ReadValue waits until the read ended: the next line sees the new Value.
void test_client_read_value_waits()
{
  Vm vm;
  load_client(vm, "MC:set(4, 0)\n", false);
  step(vm, 0);
  step(vm, 0);
  s_tcp.entries[0].regs[0] = 4321;
  expect_pending(vm, "readwait()");
  step(vm, 5);
  step(vm, 10);
  expect(vm, "seen", "4321");
}

// A new script withdraws the transaction in flight and frees the objects.
void test_client_reset_cancels()
{
  Vm vm;
  load_client(vm, "");
  s_tcp.hold = true;
  step(vm, 0);
  TEST_ASSERT_TRUE(s_tcp.busy);
  Vm vm2;
  load(vm2, "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\n");
  TEST_ASSERT_EQUAL(1, s_tcp.cancels);
  step(vm2, 0);
  TEST_ASSERT_EQUAL(UINT32_MAX, gate_objects::modbus_due_left_ms(0, 5, 20));
}

// ---- ModbusServer (206) ---------------------------------------------------------------------------------------

// Defaults of the csv: Port 502, DeviceAddress 255, RegisterAddress 0, holding, unsigned 16 bits, endianness 1,
// Value 0; Port takes 1-65535 only.
void test_server_defaults_and_port()
{
  Vm vm;
  use_fake();
  load(vm, "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\nMS = OBJECT:new(206, \"MS\")\n");
  expect(vm, "MS:get(1)", "502");
  expect(vm, "MS:get(2)", "255");
  expect(vm, "MS:get(3)", "0");
  expect(vm, "MS:get(4)", "2");
  expect(vm, "MS:get(6)", "0");
  expect(vm, "MS:get(7)", "16");
  expect(vm, "MS:get(8)", "1");
  expect(vm, "MS:get(10)", "0");
  expect(vm, "MS:get(11)", "0");
  expect(vm, "MS:get(9)", "");
  expect(vm, "(function() MS:set(1, 0) MS:set(1, 65536) MS:set(1, 1.5) end)()", "nil");
  expect(vm, "MS:get(1)", "502");
  expect(vm, "MS:set(1, 65535)", "nil");
  expect(vm, "MS:get(1)", "65535");
}

// The map: InitialValue gives the first Value; objects are grouped by port (ports in creation order); a master read
// on one port sees only that port's objects (exception 2 for the other port's address); a write becomes Value with
// OnValueChange; SetValue is read back by the master and fires nothing.
void test_server_map_and_writes()
{
  Vm vm;
  use_fake();
  load(vm, "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\n"
           "A = OBJECT:new(206, \"A\")\nA:set(3, 10)\nA:set(9, \"42\")\n"
           "B = OBJECT:new(206, \"B\")\nB:set(1, 1502)\nB:set(3, 20)\n"
           "C = OBJECT:new(206, \"C\")\nC:set(3, 11)\nC:set(7, 32)\n"
           "n = 0\nA:add_event(0, function() n = n + 1 end)\n");
  step(vm, 0);
  expect(vm, "A:get(10)", "42");
  std::uint16_t ports[4] = {};
  TEST_ASSERT_EQUAL(2u, gate_objects::modbus_server_ports(ports, 4));
  TEST_ASSERT_EQUAL(502, ports[0]);
  TEST_ASSERT_EQUAL(1502, ports[1]);
  TEST_ASSERT_EQUAL(1u, gate_objects::modbus_server_ports(ports, 1));
  std::vector<std::uint8_t> r = request(vm, 502, {0, 1, 0, 0, 0, 6, 0xFF, 3, 0, 10, 0, 3});
  const std::vector<std::uint8_t> want = {0, 1, 0, 0, 0, 9, 0xFF, 3, 6, 0, 42, 0, 0, 0, 0};
  TEST_ASSERT_TRUE(want == r);
  r = request(vm, 502, {0, 2, 0, 0, 0, 6, 0xFF, 3, 0, 20, 0, 1});
  const std::vector<std::uint8_t> ex = {0, 2, 0, 0, 0, 3, 0xFF, 0x83, 2};
  TEST_ASSERT_TRUE(ex == r);
  r = request(vm, 1502, {0, 3, 0, 0, 0, 6, 0xFF, 3, 0, 20, 0, 1});
  TEST_ASSERT_EQUAL(11u, r.size());
  r = request(vm, 502, {0, 4, 0, 0, 0, 6, 0xFF, 6, 0, 10, 0, 7});
  const std::vector<std::uint8_t> echo = {0, 4, 0, 0, 0, 6, 0xFF, 6, 0, 10, 0, 7};
  TEST_ASSERT_TRUE(echo == r);
  expect(vm, "A:get(10)", "7");
  expect(vm, "n", "1");
  request(vm, 502, {0, 5, 0, 0, 0, 6, 0xFF, 6, 0, 10, 0, 7});
  expect(vm, "n", "1");
  expect(vm, "A:execute(0, 300)", "nil");
  r = request(vm, 502, {0, 6, 0, 0, 0, 6, 0xFF, 3, 0, 10, 0, 1});
  const std::vector<std::uint8_t> set = {0, 6, 0, 0, 0, 5, 0xFF, 3, 2, 0x01, 0x2C};
  TEST_ASSERT_TRUE(set == r);
  expect(vm, "n", "1");
  // Another unit id and a port without objects get no reply.
  TEST_ASSERT_TRUE(request(vm, 502, {0, 7, 0, 0, 0, 6, 0x01, 3, 0, 10, 0, 1}).empty());
  TEST_ASSERT_TRUE(request(vm, 503, {0, 8, 0, 0, 0, 6, 0xFF, 3, 0, 10, 0, 1}).empty());
  TEST_ASSERT_FALSE(gate_objects::modbus_server_map_failed());
  TEST_ASSERT_EQUAL(20u, gate_objects::modbus_due_left_ms(0, 5, 20));
}

// A Port change moves the object to the other listener's group.
void test_server_port_change()
{
  Vm vm;
  use_fake();
  load(vm, "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\nA = OBJECT:new(206, \"A\")\nA:set(3, 10)\n");
  step(vm, 0);
  TEST_ASSERT_EQUAL(11u, request(vm, 502, {0, 1, 0, 0, 0, 6, 0xFF, 3, 0, 10, 0, 1}).size());
  expect(vm, "A:set(1, 1502)", "nil");
  TEST_ASSERT_TRUE(request(vm, 502, {0, 2, 0, 0, 0, 6, 0xFF, 3, 0, 10, 0, 1}).empty());
  TEST_ASSERT_EQUAL(11u, request(vm, 1502, {0, 3, 0, 0, 0, 6, 0xFF, 3, 0, 10, 0, 1}).size());
}

// Float with DataWidth 16 on a client or a server object is the emergency configuration (as ModbusRTU, M:6304).
void test_tcp_emergency_float()
{
  Vm vm;
  use_fake();
  load(vm, "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\nMC = OBJECT:new(205, \"MC\")\nMC:set(11, 2)\n");
  TEST_ASSERT_TRUE(gate_objects::modbus_emergency_slot() >= 0);
  Vm vm2;
  load(vm2, "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\nMS = OBJECT:new(206, \"MS\")\nMS:set(6, 2)\n");
  TEST_ASSERT_TRUE(gate_objects::modbus_emergency_slot() >= 0);
  Vm vm3;
  load(vm3, "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\nMS = OBJECT:new(206, \"MS\")\nMS:set(6, 2)\nMS:set(7, 32)\n");
  TEST_ASSERT_EQUAL(-1, gate_objects::modbus_emergency_slot());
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
  RUN_TEST(test_client_defaults);
  RUN_TEST(test_client_setters);
  RUN_TEST(test_client_initial_read);
  RUN_TEST(test_client_polls_and_busy_connection);
  RUN_TEST(test_client_errors);
  RUN_TEST(test_client_write);
  RUN_TEST(test_client_read_value_waits);
  RUN_TEST(test_client_reset_cancels);
  RUN_TEST(test_server_defaults_and_port);
  RUN_TEST(test_server_map_and_writes);
  RUN_TEST(test_server_port_change);
  RUN_TEST(test_tcp_emergency_float);
  return UNITY_END();
}

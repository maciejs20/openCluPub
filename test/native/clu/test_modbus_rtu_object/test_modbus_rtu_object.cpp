// Tests of the GATE ModbusRTU object (class 203, lib/clu/gate_objects/src/modbus_rtu): setters with the OM ranges and
// refusals, the readback rules, refresh scheduling, the initial read / write, ReadValue with and without OnValueRead,
// WriteValue per register type and AlwaysWriteMultiple, Value / RawValue with divisor, data type and endianness,
// IsValueValid and ErrorCode for timeout / CRC / exception / abort / no bus, the event order and the frame space of
// the GATE CLU object.  The RS-485 line is a fake port: the test reads the submitted jobs and injects the results.
// Run: bash .claude/skills/openclu-coding/test.sh test_modbus_rtu_object

#include <unity.h>

#include <cstdint>
#include <cstring>

#include "class_catalog.h"
#include "clu_registry.h"
#include "gate_objects.h"
#include "modbus_rtu/rtu_model.h"
#include "req_eval.h"
#include "../../support/main_lua.h"

using grenton::runtime::Vm;

namespace
{

// Fake RS-485 port: remembers the last job and ticket, answers take() with the injected result.
struct FakePort
{
  modbus_rtu::Job job;
  int submits = 0;
  std::uint32_t ticket = 0;
  modbus_rtu::SubmitResult submit_answer = modbus_rtu::SubmitResult::Ok;
  modbus_rtu::TakeResult take_answer = modbus_rtu::TakeResult::Pending;
  modbus_rtu::Result result;
  int cancels = 0;
};

FakePort s_fake;

// ModbusPort::submit of the fake: records the job.
modbus_rtu::SubmitResult fake_submit(const modbus_rtu::Job &job, std::uint32_t &ticket)
{
  if (s_fake.submit_answer != modbus_rtu::SubmitResult::Ok)
  {
    return s_fake.submit_answer;
  }
  s_fake.job = job;
  s_fake.submits += 1;
  s_fake.ticket += 1;
  ticket = s_fake.ticket;
  s_fake.take_answer = modbus_rtu::TakeResult::Pending;
  return modbus_rtu::SubmitResult::Ok;
}

// ModbusPort::take of the fake: the injected answer for the last ticket.
modbus_rtu::TakeResult fake_take(std::uint32_t ticket, modbus_rtu::Result &out)
{
  if (ticket != s_fake.ticket)
  {
    return modbus_rtu::TakeResult::Unknown;
  }
  out = s_fake.result;
  return s_fake.take_answer;
}

// ModbusPort::cancel of the fake: counted.
void fake_cancel(std::uint32_t)
{
  s_fake.cancels += 1;
}

// Installs the fake port.
void use_fake()
{
  gate_objects::ModbusPort port;
  port.submit = &fake_submit;
  port.take = &fake_take;
  port.cancel = &fake_cancel;
  gate_objects::set_modbus_port(port);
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

// Sets the injected result: a register read answer of `n` registers.
void answer_registers(const std::uint16_t *regs, std::uint8_t n)
{
  s_fake.result = {};
  s_fake.result.response.fc = 3;
  s_fake.result.response.bytes = static_cast<std::uint8_t>(n * 2);
  for (std::uint8_t i = 0; i < n; ++i)
  {
    s_fake.result.response.data[i * 2] = static_cast<std::uint8_t>(regs[i] >> 8);
    s_fake.result.response.data[i * 2 + 1] = static_cast<std::uint8_t>(regs[i] & 0xFF);
  }
  s_fake.take_answer = modbus_rtu::TakeResult::Done;
}

// Sets the injected result: one register.
void answer_register(std::uint16_t reg)
{
  answer_registers(&reg, 1);
}

// Sets the injected result: a failure.
void answer_error(modbus_rtu::TxError e, std::uint8_t exception = 0)
{
  s_fake.result = {};
  s_fake.result.error = e;
  s_fake.result.response.raw_exception = exception;
  s_fake.take_answer = modbus_rtu::TakeResult::Done;
}

// Sets the injected result: a write echo.
void answer_write()
{
  s_fake.result = {};
  s_fake.take_answer = modbus_rtu::TakeResult::Done;
}

// One host step at `now` followed by the event queue and the parked coroutines.
void step(Vm &vm, std::uint32_t now)
{
  gate_objects::modbus_step(vm.state(), now);
  vm.poll_jobs(now);
}

// Fresh fake and a loaded script with handlers logging into `log` (OnValueChange C, OnValueRead R, OnValueWritten W,
// OnError E), clear() emptying it and readwait() / writewait(v) calling ReadValue / WriteValue followed by a read of
// Value / ErrorCode.  `setup` holds extra configuration lines.
void load_object(Vm &vm, const char *setup, bool handlers = true)
{
  s_fake = {};
  use_fake();
  char om[1024];
  std::snprintf(om, sizeof om,
                "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\nMB = OBJECT:new(203, \"MB\")\nlog = \"\"\n"
                "function clear() log = \"\" end\n"
                "function readwait() MB:execute(0); seen = MB:get(22) end\n"
                "function writewait(v) MB:execute(1, v); code = MB:get(25) end\n"
                "MB:set(5, 2)\n%s%s",
                setup,
                handlers ? "MB:add_event(0, function() log = log .. \"C\" end)\n"
                           "MB:add_event(1, function() log = log .. \"R\" end)\n"
                           "MB:add_event(2, function() log = log .. \"W\" end)\n"
                           "MB:add_event(3, function() log = log .. \"E\" end)\n"
                         : "");
  load(vm, om);
}

// Loads the object and completes the initial read with register `reg` at time 0.
void load_primed(Vm &vm, const char *setup, std::uint16_t reg, bool handlers = true)
{
  load_object(vm, setup, handlers);
  step(vm, 0);
  answer_register(reg);
  step(vm, 0);
  expect(vm, "clear()", "nil");
}

} // namespace

// Unity hooks: nothing to set up.
void setUp()
{
}

// Unity hooks: the fake is cleared by each load.
void tearDown()
{
}

// ---- features -------------------------------------------------------------------------------------------------

// Defaults of the csv: 19200, Parity 0, StopBits 0, timeout 300, refresh 1000, holding, count 1, width 16,
// endianness 1, Divisor "1"; Value 0, IsValueValid 0, ErrorCode 0 before the first read.
void test_defaults()
{
  Vm vm;
  load_object(vm, "", false);
  expect(vm, "MB:get(0)", "19200");
  expect(vm, "MB:get(1)", "0");
  expect(vm, "MB:get(2)", "0");
  expect(vm, "MB:get(6)", "300");
  expect(vm, "MB:get(7)", "1000");
  expect(vm, "MB:get(10)", "2");
  expect(vm, "MB:get(12)", "1");
  expect(vm, "MB:get(15)", "16");
  expect(vm, "MB:get(16)", "1");
  expect(vm, "MB:get(19)", "1");
  expect(vm, "MB:get(22)", "0");
  expect(vm, "MB:get(24)", "0");
  expect(vm, "MB:get(25)", "0");
}

// In-range values are stored; out-of-range and off-list values leave the old one (Z-531, Z-550); setters push nil.
void test_setters_and_refusals()
{
  Vm vm;
  load_object(vm, "", false);
  expect(vm, "MB:set(0, 9600)", "nil");
  expect(vm, "MB:get(0)", "9600");
  expect(vm, "MB:set(0, 9601)", "nil");
  expect(vm, "MB:get(0)", "9600");
  expect(vm, "MB:set(6, 24)", "nil");
  expect(vm, "MB:get(6)", "300");
  expect(vm, "MB:set(6, 6400)", "nil");
  expect(vm, "MB:get(6)", "6400");
  expect(vm, "MB:set(6, 6401)", "nil");
  expect(vm, "MB:get(6)", "6400");
  expect(vm, "MB:set(7, 300001)", "nil");
  expect(vm, "MB:get(7)", "1000");
  expect(vm, "MB:set(12, 65)", "nil");
  expect(vm, "MB:get(12)", "1");
  expect(vm, "MB:set(15, 24)", "nil");
  expect(vm, "MB:get(15)", "16");
  expect(vm, "MB:set(5, 256)", "nil");
  expect(vm, "MB:get(5)", "2");
  expect(vm, "MB:set(10, 4)", "nil");
  expect(vm, "MB:get(10)", "2");
  expect(vm, "MB:set(8, 65535)", "nil");
  expect(vm, "MB:get(8)", "65535");
  expect(vm, "MB:set(19, \"0.1\")", "nil");
  expect(vm, "MB:get(19)", "0.1");
  expect(vm, "MB:get(21)", ""); // InitialValue has no get in the XML: the host answer of such a feature
  expect(vm, "MB:get(3)", "nil");
}

// Readback (M:6120, M:6281, M:6459): BitFieldWidth 0 reads DataWidth; float reads the bit field and Divisor as 0;
// coils read DataType … Divisor as 0.
void test_readback_rules()
{
  Vm vm;
  load_object(vm, "MB:set(15, 32)\n", false);
  expect(vm, "MB:get(17)", "32");
  expect(vm, "MB:set(17, 4)", "nil");
  expect(vm, "MB:set(18, 3)", "nil");
  expect(vm, "MB:get(17)", "4");
  expect(vm, "MB:set(14, 2)", "nil");
  expect(vm, "MB:get(17)", "0");
  expect(vm, "MB:get(18)", "0");
  expect(vm, "MB:get(19)", "0");
  expect(vm, "MB:set(10, 0)", "nil");
  expect(vm, "MB:get(14)", "0");
  expect(vm, "MB:get(15)", "0");
}

// ---- start and scheduling -------------------------------------------------------------------------------------

// InitialValueAccess 0: the first step reads FC 3 from unit 2 with the object's serial format and timeout; the answer
// gives Value, IsValueValid 1 and OnValueChange (no OnValueRead: not a ReadValue).
void test_initial_read()
{
  Vm vm;
  load_object(vm, "MB:set(0, 9600)\nMB:set(1, 2)\nMB:set(6, 500)\nMB:set(8, 32)\n");
  step(vm, 0);
  TEST_ASSERT_EQUAL_INT(1, s_fake.submits);
  TEST_ASSERT_EQUAL_UINT8(2, s_fake.job.request.unit);
  TEST_ASSERT_EQUAL_UINT8(3, static_cast<std::uint8_t>(s_fake.job.request.fc));
  TEST_ASSERT_EQUAL_UINT16(32, s_fake.job.request.address);
  TEST_ASSERT_EQUAL_UINT16(1, s_fake.job.request.count);
  TEST_ASSERT_EQUAL_UINT32(9600, s_fake.job.serial.baud);
  TEST_ASSERT_EQUAL_UINT8(2, static_cast<std::uint8_t>(s_fake.job.serial.parity));
  TEST_ASSERT_EQUAL_UINT16(500, s_fake.job.timeout_ms);
  answer_register(1234);
  step(vm, 5);
  expect(vm, "MB:get(22)", "1234");
  expect(vm, "MB:get(24)", "1");
  expect(vm, "log", "C");
}

// InitialValueAccess 1: the first step writes InitialValue with FC 6; no OnValueWritten (not a WriteValue).
void test_initial_write()
{
  Vm vm;
  load_object(vm, "MB:set(20, 1)\nMB:set(21, \"77\")\nMB:set(7, 0)\n");
  step(vm, 0);
  TEST_ASSERT_EQUAL_UINT8(6, static_cast<std::uint8_t>(s_fake.job.request.fc));
  TEST_ASSERT_EQUAL_UINT8(0, s_fake.job.request.data[0]);
  TEST_ASSERT_EQUAL_UINT8(77, s_fake.job.request.data[1]);
  answer_write();
  step(vm, 5);
  expect(vm, "MB:get(22)", "77");
  expect(vm, "log", "C");
}

// RefreshInterval 1000: the next poll starts 1000 ms after the initial read, not earlier; 0 stops polling.
void test_refresh_scheduling()
{
  Vm vm;
  load_primed(vm, "", 5);
  step(vm, 999);
  TEST_ASSERT_EQUAL_INT(1, s_fake.submits);
  TEST_ASSERT_EQUAL_UINT32(1, gate_objects::modbus_due_left_ms(999, 5));
  step(vm, 1000);
  TEST_ASSERT_EQUAL_INT(2, s_fake.submits);
  TEST_ASSERT_EQUAL_UINT32(5, gate_objects::modbus_due_left_ms(1000, 5));
  answer_register(5);
  step(vm, 1010);
  expect(vm, "log", "");
  expect(vm, "MB:set(7, 0)", "nil");
  step(vm, 5000);
  TEST_ASSERT_EQUAL_INT(2, s_fake.submits);
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, gate_objects::modbus_due_left_ms(5000, 5));
}

// ---- ReadValue / WriteValue -----------------------------------------------------------------------------------

// With an OnValueRead handler ReadValue returns at once; OnValueChange then OnValueRead follow the answer.
void test_read_value_with_handler()
{
  Vm vm;
  load_primed(vm, "MB:set(7, 0)\n", 5);
  expect(vm, "MB:execute(0)", "nil");
  step(vm, 10);
  TEST_ASSERT_EQUAL_INT(2, s_fake.submits);
  answer_register(6);
  step(vm, 20);
  expect(vm, "log", "CR");
}

// Without an OnValueRead handler ReadValue waits until the read ended: the next line sees the new Value.
void test_read_value_waits_without_handler()
{
  Vm vm;
  load_primed(vm, "MB:set(7, 0)\n", 5, false);
  expect_pending(vm, "readwait()");
  step(vm, 10);
  expect(vm, "seen", "nil");
  answer_register(9);
  step(vm, 20);
  expect(vm, "seen", "9");
}

// WriteValue on a holding register: FC 6, FC 16 with AlwaysWriteMultiple; OnValueChange and OnValueWritten.
void test_write_value_holding()
{
  Vm vm;
  load_primed(vm, "MB:set(7, 0)\n", 5);
  expect(vm, "MB:execute(1, \"300\")", "nil");
  step(vm, 10);
  TEST_ASSERT_EQUAL_UINT8(6, static_cast<std::uint8_t>(s_fake.job.request.fc));
  answer_write();
  step(vm, 20);
  expect(vm, "log", "CW");
  expect(vm, "MB:get(22)", "300");
  expect(vm, "MB:set(11, 1)", "nil");
  expect(vm, "MB:execute(1, 301)", "nil");
  step(vm, 30);
  TEST_ASSERT_EQUAL_UINT8(16, static_cast<std::uint8_t>(s_fake.job.request.fc));
  TEST_ASSERT_EQUAL_UINT16(1, s_fake.job.request.count);
}

// Without OnValueChange and OnValueRead handlers WriteValue waits (M:6045-6046); ErrorCode is current afterwards.
void test_write_value_waits_without_handlers()
{
  Vm vm;
  load_primed(vm, "MB:set(7, 0)\n", 5, false);
  expect_pending(vm, "writewait(8)");
  step(vm, 10);
  answer_error(modbus_rtu::TxError::Exception, 2);
  step(vm, 20);
  expect(vm, "code", "2");
}

// Coils: FC 5 for one, FC 15 for three items (bit mask, first coil bit 0), FC 15 always with AlwaysWriteMultiple.
void test_write_value_coils()
{
  Vm vm;
  load_object(vm, "MB:set(10, 0)\nMB:set(7, 0)\n");
  step(vm, 0);
  TEST_ASSERT_EQUAL_UINT8(1, static_cast<std::uint8_t>(s_fake.job.request.fc));
  answer_write();
  step(vm, 1);
  expect(vm, "MB:execute(1, 1)", "nil");
  step(vm, 2);
  TEST_ASSERT_EQUAL_UINT8(5, static_cast<std::uint8_t>(s_fake.job.request.fc));
  answer_write();
  step(vm, 3);
  expect(vm, "MB:set(11, 1)", "nil");
  expect(vm, "MB:execute(1, 1)", "nil");
  step(vm, 4);
  TEST_ASSERT_EQUAL_UINT8(15, static_cast<std::uint8_t>(s_fake.job.request.fc));
  answer_write();
  step(vm, 5);
  expect(vm, "MB:set(11, 0)", "nil");
  expect(vm, "MB:set(12, 3)", "nil");
  expect(vm, "MB:execute(1, 5)", "nil");
  step(vm, 6);
  TEST_ASSERT_EQUAL_UINT8(15, static_cast<std::uint8_t>(s_fake.job.request.fc));
  TEST_ASSERT_EQUAL_UINT16(3, s_fake.job.request.count);
  TEST_ASSERT_EQUAL_UINT8(5, s_fake.job.request.data[0]);
}

// Read-only types (input registers, discrete inputs) and a non-numeric value: no frame, ErrorCode -6, OnError then
// OnValueWritten (Z-534).
void test_write_value_refused()
{
  Vm vm;
  load_primed(vm, "MB:set(7, 0)\nMB:set(10, 3)\n", 5);
  const int before = s_fake.submits;
  expect(vm, "MB:execute(1, 1)", "nil");
  step(vm, 10);
  TEST_ASSERT_EQUAL_INT(before, s_fake.submits);
  expect(vm, "MB:get(25)", "-6");
  expect(vm, "log", "EW");
  expect(vm, "MB:set(10, 2)", "nil");
  expect(vm, "MB:execute(1, \"abc\")", "nil");
  step(vm, 20);
  expect(vm, "MB:get(25)", "-6");
}

// ---- conversion -----------------------------------------------------------------------------------------------

// Signed 16 with Divisor "10": 0xFF9C = -100 raw, Value -10.
void test_value_signed_with_divisor()
{
  Vm vm;
  load_primed(vm, "MB:set(14, 1)\nMB:set(19, \"10\")\n", 0xFF9C);
  expect(vm, "MB:get(23)", "-100");
  expect(vm, "MB:get(22)", "-10");
}

// Float 32, endianness 1 (low word first): registers 0x0000 0x4148 = 12.5; endianness 0: 0x4148 0x0000.
void test_value_float_endianness()
{
  Vm vm;
  load_object(vm, "MB:set(14, 2)\nMB:set(15, 32)\n");
  step(vm, 0);
  TEST_ASSERT_EQUAL_UINT16(2, s_fake.job.request.count);
  const std::uint16_t low_first[] = {0x0000, 0x4148};
  answer_registers(low_first, 2);
  step(vm, 1);
  expect(vm, "MB:get(22)", "12.50");
  expect(vm, "MB:set(16, 0)", "nil");
  expect(vm, "MB:set(7, 0)", "nil");
  expect(vm, "MB:execute(0)", "nil");
  step(vm, 2);
  const std::uint16_t high_first[] = {0x4148, 0x0000};
  answer_registers(high_first, 2);
  step(vm, 3);
  expect(vm, "MB:get(22)", "12.50");
}

// Float with DataWidth 16 set after the load (from Lua): no frame, ErrorCode -6 (fallback of the emergency check).
void test_float_16_is_invalid()
{
  Vm vm;
  load_object(vm, "MB:set(14, 2)\n");
  step(vm, 0);
  TEST_ASSERT_EQUAL_INT(0, s_fake.submits);
  expect(vm, "MB:get(25)", "-6");
  expect(vm, "log", "E");
}

// After the load: float 16 or 48 names the first such object (emergency mode, M:6304); float 32 and integers none.
void test_emergency_check_after_load()
{
  Vm vm;
  load_object(vm, "MB2 = OBJECT:new(203, \"MB2\")\nMB2:set(14, 2)\nMB2:set(15, 48)\n", false);
  const int slot = gate_objects::modbus_emergency_slot();
  TEST_ASSERT_TRUE(slot >= 0);
  TEST_ASSERT_EQUAL_STRING("MB2", grenton::runtime::slot_name(vm.state(), slot));
  Vm ok;
  load_object(ok, "MB:set(14, 2)\nMB:set(15, 32)\n", false);
  TEST_ASSERT_EQUAL_INT(-1, gate_objects::modbus_emergency_slot());
  gate_objects::rtu::Config c;
  TEST_ASSERT_FALSE(gate_objects::rtu::needs_emergency(c));
  c.data_type = 2;
  TEST_ASSERT_TRUE(gate_objects::rtu::needs_emergency(c));
  c.data_width = 64;
  TEST_ASSERT_FALSE(gate_objects::rtu::needs_emergency(c));
  c.data_width = 48;
  TEST_ASSERT_TRUE(gate_objects::rtu::needs_emergency(c));
}

// ---- errors ---------------------------------------------------------------------------------------------------

// Timeout -2, CRC -3, exception 2: IsValueValid 0 and OnError each; a good read clears ErrorCode and fires
// OnValueChange (first valid value after the failure).
void test_error_codes()
{
  Vm vm;
  load_object(vm, "MB:set(7, 100)\n");
  step(vm, 0);
  answer_error(modbus_rtu::TxError::Timeout);
  step(vm, 1);
  expect(vm, "MB:get(25)", "-2");
  expect(vm, "MB:get(24)", "0");
  step(vm, 100);
  answer_error(modbus_rtu::TxError::Crc);
  step(vm, 101);
  expect(vm, "MB:get(25)", "-3");
  step(vm, 200);
  answer_error(modbus_rtu::TxError::Exception, 2);
  step(vm, 201);
  expect(vm, "MB:get(25)", "2");
  expect(vm, "log", "EEE");
  step(vm, 300);
  answer_register(0);
  step(vm, 301);
  expect(vm, "MB:get(25)", "0");
  expect(vm, "MB:get(24)", "1");
  expect(vm, "log", "EEEC");
}

// Failed ReadValue: OnError, then OnValueRead.
void test_event_order_on_failed_read()
{
  Vm vm;
  load_primed(vm, "MB:set(7, 0)\n", 5);
  expect(vm, "MB:execute(0)", "nil");
  step(vm, 10);
  answer_error(modbus_rtu::TxError::Frame);
  step(vm, 20);
  expect(vm, "log", "ER");
}

// A transaction the bus aborted (reconfigured) or dropped (switched off) ends with -7 and OnError (Z-551); without
// a bus no frame is sent and the code is -7 too.
void test_bus_abort_and_no_bus()
{
  Vm vm;
  load_primed(vm, "MB:set(7, 0)\n", 5);
  expect(vm, "MB:execute(0)", "nil");
  step(vm, 10);
  answer_error(modbus_rtu::TxError::Aborted);
  step(vm, 20);
  expect(vm, "MB:get(25)", "-7");
  expect(vm, "log", "ER");
  expect(vm, "clear()", "nil");
  expect(vm, "MB:execute(0)", "nil");
  step(vm, 30);
  s_fake.take_answer = modbus_rtu::TakeResult::Unknown;
  s_fake.ticket += 1;
  step(vm, 40);
  expect(vm, "MB:get(25)", "-7");
  s_fake.submit_answer = modbus_rtu::SubmitResult::NoBus;
  const int before = s_fake.submits;
  expect(vm, "MB:execute(0)", "nil");
  step(vm, 50);
  TEST_ASSERT_EQUAL_INT(before, s_fake.submits);
  expect(vm, "MB:get(25)", "-7");
}

// A full bus queue leaves the transfer pending; it goes out on a later step.
void test_full_queue_retries()
{
  Vm vm;
  load_object(vm, "");
  s_fake.submit_answer = modbus_rtu::SubmitResult::Full;
  step(vm, 0);
  TEST_ASSERT_EQUAL_INT(0, s_fake.submits);
  s_fake.submit_answer = modbus_rtu::SubmitResult::Ok;
  step(vm, 1);
  TEST_ASSERT_EQUAL_INT(1, s_fake.submits);
}

// ModbusMasterFrameSpace of the GATE CLU object rides on every job; a new script withdraws the job in flight.
void test_frame_space_and_reload()
{
  Vm vm;
  load_object(vm, "CLU:set(27, 10)\n");
  step(vm, 0);
  TEST_ASSERT_EQUAL_UINT8(10, s_fake.job.frame_space_chars);
  s_fake.cancels = 0;
  grenton::runtime::run_resets();
  TEST_ASSERT_EQUAL_INT(1, s_fake.cancels);
}

// ---- pure model -----------------------------------------------------------------------------------------------

// Bit field past DataWidth is cut (M:6129: 16/16/15 -> 1); position at the width is refused.
void test_model_bit_field_cut()
{
  gate_objects::rtu::Config c;
  c.field_width = 16;
  c.field_position = 15;
  modbus_rtu::ValueFormat f;
  TEST_ASSERT_TRUE(gate_objects::rtu::value_format(c, f));
  TEST_ASSERT_EQUAL_UINT8(1, f.field_width);
  c.field_position = 16;
  TEST_ASSERT_FALSE(gate_objects::rtu::set_number(c, gate_objects::rtu::kBitFieldPosition, 64));
  TEST_ASSERT_FALSE(gate_objects::rtu::value_format(c, f));
}

// Error code mapping and the wait rules.
void test_model_codes_and_waits()
{
  using gate_objects::rtu::error_code;
  TEST_ASSERT_EQUAL_INT16(0, error_code(modbus_rtu::TxError::None, 0));
  TEST_ASSERT_EQUAL_INT16(-2, error_code(modbus_rtu::TxError::Timeout, 0));
  TEST_ASSERT_EQUAL_INT16(-3, error_code(modbus_rtu::TxError::Crc, 0));
  TEST_ASSERT_EQUAL_INT16(-3, error_code(modbus_rtu::TxError::Frame, 0));
  TEST_ASSERT_EQUAL_INT16(-4, error_code(modbus_rtu::TxError::Length, 0));
  TEST_ASSERT_EQUAL_INT16(-5, error_code(modbus_rtu::TxError::Function, 0));
  TEST_ASSERT_EQUAL_INT16(11, error_code(modbus_rtu::TxError::Exception, 11));
  TEST_ASSERT_EQUAL_INT16(-7, error_code(modbus_rtu::TxError::Aborted, 0));
  TEST_ASSERT_TRUE(gate_objects::rtu::read_waits(false));
  TEST_ASSERT_FALSE(gate_objects::rtu::read_waits(true));
  TEST_ASSERT_TRUE(gate_objects::rtu::write_waits(false, false));
  TEST_ASSERT_FALSE(gate_objects::rtu::write_waits(true, false));
  TEST_ASSERT_FALSE(gate_objects::rtu::write_waits(false, true));
}

// Registers the GATE identity, then runs the suite.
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
  RUN_TEST(test_readback_rules);
  RUN_TEST(test_initial_read);
  RUN_TEST(test_initial_write);
  RUN_TEST(test_refresh_scheduling);
  RUN_TEST(test_read_value_with_handler);
  RUN_TEST(test_read_value_waits_without_handler);
  RUN_TEST(test_write_value_holding);
  RUN_TEST(test_write_value_waits_without_handlers);
  RUN_TEST(test_write_value_coils);
  RUN_TEST(test_write_value_refused);
  RUN_TEST(test_value_signed_with_divisor);
  RUN_TEST(test_value_float_endianness);
  RUN_TEST(test_float_16_is_invalid);
  RUN_TEST(test_emergency_check_after_load);
  RUN_TEST(test_error_codes);
  RUN_TEST(test_event_order_on_failed_read);
  RUN_TEST(test_bus_abort_and_no_bus);
  RUN_TEST(test_full_queue_retries);
  RUN_TEST(test_frame_space_and_reload);
  RUN_TEST(test_model_bit_field_cut);
  RUN_TEST(test_model_codes_and_waits);
  return UNITY_END();
}

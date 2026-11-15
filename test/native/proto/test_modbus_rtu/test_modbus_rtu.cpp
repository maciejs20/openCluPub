// Native tests of the Modbus RTU library (lib/proto/modbus_rtu): CRC-16/MODBUS vectors, request build and response
// parse of FC 1-6, 15, 16 on the example frames of the Modbus specification (MODBUS Application Protocol V1.1b3
// chapter 6 PDUs with unit 0x11), exception frames and names, t1.5/t3.5, the value codec (types, widths,
// endianness, bit field, divisor), the transaction state machine (timeout, CRC, frame, exception, echo), the
// bus queue, statistics and owner decisions, and the slave side (map serve of FC 1-6, 15, 16, exceptions, units,
// broadcast, write queue, frame receiver with t3.5, length and echo).
// Run: bash .claude/skills/openclu-coding/test.sh test_modbus_rtu

#include <unity.h>

#include <cstdio>
#include <cstring>
#include <vector>

#include "modbus_bus.h"
#include "modbus_codec.h"
#include "modbus_frame.h"
#include "modbus_slave.h"
#include "modbus_transaction.h"

using namespace modbus_rtu;

namespace
{

// Bytes of `v` with the CRC appended (low byte first).
std::vector<uint8_t> with_crc(std::vector<uint8_t> v)
{
  const uint16_t c = crc16(v.data(), v.size());
  v.push_back(static_cast<uint8_t>(c & 0xFF));
  v.push_back(static_cast<uint8_t>(c >> 8));
  return v;
}

// Request of unit 0x11.
Request req(Function fc, uint16_t address, uint16_t count)
{
  Request r;
  r.unit = 0x11;
  r.fc = fc;
  r.address = address;
  r.count = count;
  return r;
}

// Asserts the built frame of `r` equals `want`.
void expect_frame(const Request &r, const std::vector<uint8_t> &want)
{
  uint8_t out[kMaxAdu];
  const std::size_t n = build_request(r, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(want.size(), n);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(want.data(), out, n);
}

// Asserts `got` equals `want` exactly (Unity double support is off in this build).
void expect_exact(double want, double got)
{
  char msg[64];
  std::snprintf(msg, sizeof msg, "want %.17g got %.17g", want, got);
  TEST_ASSERT_TRUE_MESSAGE(want == got, msg);
}

} // namespace

void setUp() {}
void tearDown() {}

// CRC check value of "123456789" and two published RTU frames.
void test_crc_vectors()
{
  const uint8_t check[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  TEST_ASSERT_EQUAL_HEX16(0x4B37, crc16(check, sizeof check));
  const uint8_t a[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x01};
  TEST_ASSERT_EQUAL_HEX16(0x0A84, crc16(a, sizeof a));
  const uint8_t b[] = {0x11, 0x03, 0x00, 0x6B, 0x00, 0x03};
  TEST_ASSERT_EQUAL_HEX16(0x8776, crc16(b, sizeof b));
  TEST_ASSERT_EQUAL_HEX16(0xFFFF, crc16(a, 0));
}

// FC 1: read coils 20-38 (address 0x13, 19 coils); response 0xCD 0x6B 0x05.
void test_fc1_read_coils()
{
  const Request r = req(Function::ReadCoils, 0x13, 0x13);
  expect_frame(r, with_crc({0x11, 0x01, 0x00, 0x13, 0x00, 0x13}));
  const auto rsp = with_crc({0x11, 0x01, 0x03, 0xCD, 0x6B, 0x05});
  Response out;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parse_response(r, rsp.data(), rsp.size(), out));
  TEST_ASSERT_EQUAL_UINT8(3, out.bytes);
  TEST_ASSERT_TRUE(response_bit(out, 0));   // coil 20 = 1 (0xCD bit 0)
  TEST_ASSERT_FALSE(response_bit(out, 1));  // coil 21 = 0
  TEST_ASSERT_TRUE(response_bit(out, 16));  // coil 36 = 1 (0x05 bit 0)
  TEST_ASSERT_FALSE(response_bit(out, 24)); // past the data
}

// FC 2: read discrete inputs 197-218 (address 0xC4, 22 inputs); response 0xAC 0xDB 0x35.
void test_fc2_read_discrete()
{
  const Request r = req(Function::ReadDiscreteInputs, 0xC4, 0x16);
  expect_frame(r, with_crc({0x11, 0x02, 0x00, 0xC4, 0x00, 0x16}));
  const auto rsp = with_crc({0x11, 0x02, 0x03, 0xAC, 0xDB, 0x35});
  Response out;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parse_response(r, rsp.data(), rsp.size(), out));
  TEST_ASSERT_FALSE(response_bit(out, 0));
  TEST_ASSERT_TRUE(response_bit(out, 2));
}

// FC 3: read holding registers 108-110 (the published frame 11 03 00 6B 00 03 76 87).
void test_fc3_read_holding()
{
  const Request r = req(Function::ReadHoldingRegisters, 0x6B, 3);
  expect_frame(r, {0x11, 0x03, 0x00, 0x6B, 0x00, 0x03, 0x76, 0x87});
  const auto rsp = with_crc({0x11, 0x03, 0x06, 0x02, 0x2B, 0x00, 0x00, 0x00, 0x64});
  Response out;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parse_response(r, rsp.data(), rsp.size(), out));
  TEST_ASSERT_EQUAL_HEX16(0x022B, response_register(out, 0));
  TEST_ASSERT_EQUAL_HEX16(0x0000, response_register(out, 1));
  TEST_ASSERT_EQUAL_HEX16(0x0064, response_register(out, 2));
  TEST_ASSERT_EQUAL_UINT16(0x6B, out.address);
}

// FC 4: read input register 9 (address 8); response 0x000A.
void test_fc4_read_input()
{
  const Request r = req(Function::ReadInputRegisters, 0x08, 1);
  expect_frame(r, with_crc({0x11, 0x04, 0x00, 0x08, 0x00, 0x01}));
  const auto rsp = with_crc({0x11, 0x04, 0x02, 0x00, 0x0A});
  Response out;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parse_response(r, rsp.data(), rsp.size(), out));
  TEST_ASSERT_EQUAL_HEX16(0x000A, response_register(out, 0));
}

// FC 5: coil 173 ON (address 0xAC, FF 00); the response echoes the request.
void test_fc5_write_coil()
{
  Request r = req(Function::WriteSingleCoil, 0xAC, 1);
  set_coil(r, 0, true);
  const auto frame = with_crc({0x11, 0x05, 0x00, 0xAC, 0xFF, 0x00});
  expect_frame(r, frame);
  Response out;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parse_response(r, frame.data(), frame.size(), out));
  TEST_ASSERT_EQUAL_HEX16(0xFF00, out.value);
  set_coil(r, 0, false);
  expect_frame(r, with_crc({0x11, 0x05, 0x00, 0xAC, 0x00, 0x00}));
  // An echoed OFF for an ON request is a frame error.
  const auto off = with_crc({0x11, 0x05, 0x00, 0xAC, 0x00, 0x00});
  set_coil(r, 0, true);
  TEST_ASSERT_EQUAL(ParseResult::Frame, parse_response(r, off.data(), off.size(), out));
}

// FC 6: register 2 (address 1) = 3.
void test_fc6_write_register()
{
  Request r = req(Function::WriteSingleRegister, 0x01, 1);
  set_register(r, 0, 0x0003);
  const auto frame = with_crc({0x11, 0x06, 0x00, 0x01, 0x00, 0x03});
  expect_frame(r, frame);
  Response out;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parse_response(r, frame.data(), frame.size(), out));
  TEST_ASSERT_EQUAL_HEX16(3, out.value);
}

// FC 15: 10 coils from 20 (address 0x13) = CD 01.
void test_fc15_write_coils()
{
  Request r = req(Function::WriteMultipleCoils, 0x13, 10);
  const bool bits[10] = {true, false, true, true, false, false, true, true, true, false};
  for (uint16_t i = 0; i < 10; ++i)
  {
    set_coil(r, i, bits[i]);
  }
  expect_frame(r, with_crc({0x11, 0x0F, 0x00, 0x13, 0x00, 0x0A, 0x02, 0xCD, 0x01}));
  const auto rsp = with_crc({0x11, 0x0F, 0x00, 0x13, 0x00, 0x0A});
  Response out;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parse_response(r, rsp.data(), rsp.size(), out));
  TEST_ASSERT_EQUAL_UINT16(10, out.count);
  const auto wrong = with_crc({0x11, 0x0F, 0x00, 0x13, 0x00, 0x09});
  TEST_ASSERT_EQUAL(ParseResult::Frame, parse_response(r, wrong.data(), wrong.size(), out));
}

// FC 16: registers 2-3 (address 1) = 0x000A 0x0102.
void test_fc16_write_registers()
{
  Request r = req(Function::WriteMultipleRegisters, 0x01, 2);
  set_register(r, 0, 0x000A);
  set_register(r, 1, 0x0102);
  expect_frame(r, with_crc({0x11, 0x10, 0x00, 0x01, 0x00, 0x02, 0x04, 0x00, 0x0A, 0x01, 0x02}));
  const auto rsp = with_crc({0x11, 0x10, 0x00, 0x01, 0x00, 0x02});
  Response out;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parse_response(r, rsp.data(), rsp.size(), out));
  TEST_ASSERT_EQUAL_UINT16(2, out.count);
}

// Quantity limits at and above the boundary, broadcast reads, address overflow.
void test_request_limits()
{
  TEST_ASSERT_TRUE(request_valid(req(Function::ReadHoldingRegisters, 0, 125)));
  TEST_ASSERT_FALSE(request_valid(req(Function::ReadHoldingRegisters, 0, 126)));
  TEST_ASSERT_FALSE(request_valid(req(Function::ReadHoldingRegisters, 0, 0)));
  TEST_ASSERT_TRUE(request_valid(req(Function::ReadCoils, 0, 2000)));
  TEST_ASSERT_FALSE(request_valid(req(Function::ReadCoils, 0, 2001)));
  TEST_ASSERT_TRUE(request_valid(req(Function::WriteMultipleCoils, 0, 1968)));
  TEST_ASSERT_FALSE(request_valid(req(Function::WriteMultipleCoils, 0, 1969)));
  TEST_ASSERT_TRUE(request_valid(req(Function::WriteMultipleRegisters, 0, 123)));
  TEST_ASSERT_FALSE(request_valid(req(Function::WriteMultipleRegisters, 0, 124)));
  TEST_ASSERT_TRUE(request_valid(req(Function::ReadInputRegisters, 0xFFFF, 1)));
  TEST_ASSERT_FALSE(request_valid(req(Function::ReadInputRegisters, 0xFFFF, 2)));
  Request b = req(Function::ReadHoldingRegisters, 0, 1);
  b.unit = 0;
  TEST_ASSERT_FALSE(request_valid(b));
  b.fc = Function::WriteSingleRegister;
  TEST_ASSERT_TRUE(request_valid(b));
  b.unit = 248;
  TEST_ASSERT_FALSE(request_valid(b));
  b.unit = 247;
  TEST_ASSERT_TRUE(request_valid(b));
  uint8_t small[7];
  TEST_ASSERT_EQUAL_UINT32(0, build_request(req(Function::ReadCoils, 0, 1), small, sizeof small));
}

// Exception frame 11 83 02: parsed with its code and name; every listed code is known, 9 and 12 are not.
void test_exception_frames()
{
  const Request r = req(Function::ReadHoldingRegisters, 0x6B, 3);
  const auto rsp = with_crc({0x11, 0x83, 0x02});
  Response out;
  TEST_ASSERT_EQUAL_UINT32(5, expected_response_length(r, rsp.data(), 2));
  TEST_ASSERT_EQUAL(ParseResult::Exception, parse_response(r, rsp.data(), rsp.size(), out));
  TEST_ASSERT_EQUAL(Exception::IllegalDataAddress, out.exception);
  TEST_ASSERT_EQUAL_STRING("illegal data address", exception_name(2));
  TEST_ASSERT_EQUAL_STRING("illegal function", exception_name(1));
  TEST_ASSERT_EQUAL_STRING("illegal data value", exception_name(3));
  TEST_ASSERT_EQUAL_STRING("server device failure", exception_name(4));
  TEST_ASSERT_EQUAL_STRING("acknowledge", exception_name(5));
  TEST_ASSERT_EQUAL_STRING("server device busy", exception_name(6));
  TEST_ASSERT_EQUAL_STRING("negative acknowledge", exception_name(7));
  TEST_ASSERT_EQUAL_STRING("memory parity error", exception_name(8));
  TEST_ASSERT_EQUAL_STRING("gateway path unavailable", exception_name(10));
  TEST_ASSERT_EQUAL_STRING("gateway target failed to respond", exception_name(11));
  TEST_ASSERT_EQUAL_STRING("unknown", exception_name(9));
  TEST_ASSERT_FALSE(exception_known(9));
  TEST_ASSERT_FALSE(exception_known(12));
  TEST_ASSERT_FALSE(exception_known(0));
  const auto odd = with_crc({0x11, 0x83, 0x09});
  TEST_ASSERT_EQUAL(ParseResult::Exception, parse_response(r, odd.data(), odd.size(), out));
  TEST_ASSERT_EQUAL_UINT8(9, out.raw_exception);
}

// Incomplete, CRC, wrong unit (Frame), wrong function (Function), wrong byte count and trailing bytes (Length).
void test_parse_errors()
{
  const Request r = req(Function::ReadHoldingRegisters, 0x6B, 3);
  auto rsp = with_crc({0x11, 0x03, 0x06, 0x02, 0x2B, 0x00, 0x00, 0x00, 0x64});
  Response out;
  TEST_ASSERT_EQUAL(ParseResult::Incomplete, parse_response(r, rsp.data(), 2, out));
  TEST_ASSERT_EQUAL(ParseResult::Incomplete, parse_response(r, rsp.data(), rsp.size() - 1, out));
  rsp[4] ^= 0x01;
  TEST_ASSERT_EQUAL(ParseResult::Crc, parse_response(r, rsp.data(), rsp.size(), out));
  const auto unit = with_crc({0x12, 0x03, 0x06, 0x02, 0x2B, 0x00, 0x00, 0x00, 0x64});
  TEST_ASSERT_EQUAL(ParseResult::Frame, parse_response(r, unit.data(), unit.size(), out));
  const auto fc = with_crc({0x11, 0x04, 0x06, 0x02, 0x2B, 0x00, 0x00, 0x00, 0x64});
  TEST_ASSERT_EQUAL(ParseResult::Function, parse_response(r, fc.data(), fc.size(), out));
  const auto count = with_crc({0x11, 0x03, 0x04, 0x02, 0x2B, 0x00, 0x00});
  TEST_ASSERT_EQUAL(ParseResult::Length, parse_response(r, count.data(), count.size(), out));
  auto longer = with_crc({0x11, 0x03, 0x06, 0x02, 0x2B, 0x00, 0x00, 0x00, 0x64});
  longer.push_back(0x00);
  TEST_ASSERT_EQUAL(ParseResult::Length, parse_response(r, longer.data(), longer.size(), out));
}

// t1.5 / t3.5: 9600 8N1 (10 bits), 9600 8E1 (11 bits), 19200, 2 stop bits, fixed above 19200.
void test_timing()
{
  SerialParams s;
  s.baud = 9600;
  TEST_ASSERT_EQUAL_UINT8(10, bits_per_char(s));
  Timing t = timing(s);
  TEST_ASSERT_EQUAL_UINT32(1042, t.char_us);
  TEST_ASSERT_EQUAL_UINT32(1563, t.t15_us);
  TEST_ASSERT_EQUAL_UINT32(3646, t.t35_us);
  s.parity = Parity::Even;
  TEST_ASSERT_EQUAL_UINT8(11, bits_per_char(s));
  t = timing(s);
  TEST_ASSERT_EQUAL_UINT32(1719, t.t15_us);
  TEST_ASSERT_EQUAL_UINT32(4011, t.t35_us);
  s.parity = Parity::None;
  s.stop = StopBits::Two;
  TEST_ASSERT_EQUAL_UINT8(11, bits_per_char(s));
  s.stop = StopBits::OneHalf;
  TEST_ASSERT_EQUAL_UINT8(11, bits_per_char(s));
  s.stop = StopBits::One;
  s.baud = 19200;
  t = timing(s);
  TEST_ASSERT_EQUAL_UINT32(782, t.t15_us);
  TEST_ASSERT_EQUAL_UINT32(1823, t.t35_us);
  s.baud = 38400;
  t = timing(s);
  TEST_ASSERT_EQUAL_UINT32(750, t.t15_us);
  TEST_ASSERT_EQUAL_UINT32(1750, t.t35_us);
  s.baud = 115200;
  t = timing(s);
  TEST_ASSERT_EQUAL_UINT32(750, t.t15_us);
  TEST_ASSERT_EQUAL_UINT32(1750, t.t35_us);
  TEST_ASSERT_EQUAL_UINT32(87, t.char_us);
}

// Enum values equal the OM ModbusRTU feature indices.
void test_codec_enum_indices()
{
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(RegisterType::Coils));
  TEST_ASSERT_EQUAL_UINT8(1, static_cast<uint8_t>(RegisterType::DiscreteInputs));
  TEST_ASSERT_EQUAL_UINT8(2, static_cast<uint8_t>(RegisterType::HoldingRegisters));
  TEST_ASSERT_EQUAL_UINT8(3, static_cast<uint8_t>(RegisterType::InputRegisters));
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(DataType::Unsigned));
  TEST_ASSERT_EQUAL_UINT8(1, static_cast<uint8_t>(DataType::Signed));
  TEST_ASSERT_EQUAL_UINT8(2, static_cast<uint8_t>(DataType::Float));
  TEST_ASSERT_EQUAL_UINT8(1, static_cast<uint8_t>(Endianness::WordsLeBytesBe));
  TEST_ASSERT_EQUAL_UINT8(2, static_cast<uint8_t>(Endianness::WordsBeBytesLe));
  TEST_ASSERT_EQUAL_UINT8(1, static_cast<uint8_t>(Parity::Odd));
  TEST_ASSERT_EQUAL_UINT8(2, static_cast<uint8_t>(Parity::Even));
  TEST_ASSERT_EQUAL_UINT8(1, static_cast<uint8_t>(StopBits::OneHalf));
  const ValueFormat def;
  TEST_ASSERT_EQUAL(Endianness::WordsLeBytesBe, def.endian); // OM default 1
  TEST_ASSERT_EQUAL_UINT8(16, def.width_bits);
}

// The four orders of a 32-bit word 0x11223344 read as registers.
void test_codec_endianness_32()
{
  ValueFormat f;
  f.width_bits = 32;
  const uint16_t be[] = {0x1122, 0x3344};
  f.endian = Endianness::WordsBeBytesBe;
  TEST_ASSERT_EQUAL_HEX64(0x11223344ull, registers_to_raw(be, f));
  const uint16_t wle[] = {0x3344, 0x1122};
  f.endian = Endianness::WordsLeBytesBe;
  TEST_ASSERT_EQUAL_HEX64(0x11223344ull, registers_to_raw(wle, f));
  const uint16_t ble[] = {0x2211, 0x4433};
  f.endian = Endianness::WordsBeBytesLe;
  TEST_ASSERT_EQUAL_HEX64(0x11223344ull, registers_to_raw(ble, f));
  const uint16_t all[] = {0x4433, 0x2211};
  f.endian = Endianness::WordsLeBytesLe;
  TEST_ASSERT_EQUAL_HEX64(0x11223344ull, registers_to_raw(all, f));
  uint16_t back[2] = {};
  raw_to_registers(0x11223344ull, f, back);
  TEST_ASSERT_EQUAL_HEX16_ARRAY(all, back, 2);
}

// 48 and 64 bit widths in word little endian; register counts.
void test_codec_widths()
{
  TEST_ASSERT_EQUAL_UINT8(1, register_count(16));
  TEST_ASSERT_EQUAL_UINT8(3, register_count(48));
  TEST_ASSERT_EQUAL_UINT8(4, register_count(64));
  TEST_ASSERT_EQUAL_UINT8(0, register_count(24));
  ValueFormat f;
  f.width_bits = 48;
  const uint16_t r48[] = {0x5566, 0x3344, 0x1122};
  TEST_ASSERT_EQUAL_HEX64(0x112233445566ull, registers_to_raw(r48, f));
  f.width_bits = 64;
  const uint16_t r64[] = {0x7788, 0x5566, 0x3344, 0x1122};
  TEST_ASSERT_EQUAL_HEX64(0x1122334455667788ull, registers_to_raw(r64, f));
  double v = 0;
  const uint16_t max64[] = {0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF};
  TEST_ASSERT_TRUE(decode(max64, f, v));
  expect_exact(18446744073709551615.0, v);
}

// Unsigned and signed 16 / 32 bits.
void test_codec_types()
{
  ValueFormat f;
  double v = 0;
  const uint16_t neg[] = {0xFFFE};
  TEST_ASSERT_TRUE(decode(neg, f, v));
  expect_exact(65534.0, v);
  f.type = DataType::Signed;
  TEST_ASSERT_TRUE(decode(neg, f, v));
  expect_exact(-2.0, v);
  f.width_bits = 32;
  f.endian = Endianness::WordsBeBytesBe;
  const uint16_t n32[] = {0xFFFF, 0xFF85};
  TEST_ASSERT_TRUE(decode(n32, f, v));
  expect_exact(-123.0, v);
  uint16_t out[2] = {};
  TEST_ASSERT_TRUE(encode(-123.0, f, 0, out));
  TEST_ASSERT_EQUAL_HEX16_ARRAY(n32, out, 2);
  f.type = DataType::Unsigned;
  TEST_ASSERT_FALSE(encode(-1.0, f, 0, out));
  f.width_bits = 16;
  TEST_ASSERT_TRUE(encode(65535.0, f, 0, out));
  TEST_ASSERT_FALSE(encode(65536.0, f, 0, out));
  f.type = DataType::Signed;
  TEST_ASSERT_TRUE(encode(-32768.0, f, 0, out));
  TEST_ASSERT_EQUAL_HEX16(0x8000, out[0]);
  TEST_ASSERT_FALSE(encode(32768.0, f, 0, out));
}

// Float 32 (IEEE single 1.5 = 0x3FC00000) in the OM default order and float 64; float 16/48 and a float bit field
// are refused.
void test_codec_float()
{
  ValueFormat f;
  f.type = DataType::Float;
  f.width_bits = 32;
  const uint16_t one_half[] = {0x0000, 0x3FC0}; // words little endian
  double v = 0;
  TEST_ASSERT_TRUE(decode(one_half, f, v));
  expect_exact(1.5, v);
  uint16_t out[4] = {};
  TEST_ASSERT_TRUE(encode(1.5, f, 0, out));
  TEST_ASSERT_EQUAL_HEX16_ARRAY(one_half, out, 2);
  f.width_bits = 64;
  f.endian = Endianness::WordsBeBytesBe;
  const uint16_t d[] = {0x4009, 0x21FB, 0x5444, 0x2D18}; // pi
  TEST_ASSERT_TRUE(decode(d, f, v));
  expect_exact(3.141592653589793, v);
  f.width_bits = 16;
  TEST_ASSERT_FALSE(format_valid(f));
  f.width_bits = 48;
  TEST_ASSERT_FALSE(format_valid(f));
  f.width_bits = 32;
  f.field_width = 8;
  TEST_ASSERT_FALSE(format_valid(f));
}

// Bit field: width / position read, sign of a signed field, merge into the current word, limits.
void test_codec_bit_field()
{
  ValueFormat f;
  f.field_width = 4;
  f.field_pos = 4;
  const uint16_t w[] = {0x00A5};
  double v = 0;
  TEST_ASSERT_TRUE(decode(w, f, v));
  expect_exact(10.0, v); // 0xA
  f.type = DataType::Signed;
  TEST_ASSERT_TRUE(decode(w, f, v));
  expect_exact(-6.0, v);
  f.type = DataType::Unsigned;
  uint16_t out[1] = {};
  TEST_ASSERT_TRUE(encode(3.0, f, 0x00A5, out));
  TEST_ASSERT_EQUAL_HEX16(0x0035, out[0]); // other bits kept
  TEST_ASSERT_FALSE(encode(16.0, f, 0x00A5, out));
  f.field_width = 1;
  f.field_pos = 15;
  const uint16_t top[] = {0x8000};
  TEST_ASSERT_TRUE(decode(top, f, v));
  expect_exact(1.0, v);
  f.field_pos = 16;
  TEST_ASSERT_FALSE(format_valid(f)); // outside the 16-bit width
  f.width_bits = 64;
  f.field_pos = 63;
  TEST_ASSERT_TRUE(format_valid(f));
  f.field_width = 64;
  f.field_pos = 0;
  TEST_ASSERT_TRUE(format_valid(f));
}

// Divisor text: exact fractions, rejects; division exact for integers ("0.1" gives 1234 * 10 exactly, "3" gives 4).
void test_codec_divisor()
{
  Divisor d;
  TEST_ASSERT_TRUE(parse_divisor("1", d));
  TEST_ASSERT_EQUAL_INT64(1, d.num);
  TEST_ASSERT_EQUAL_UINT8(0, d.scale);
  TEST_ASSERT_TRUE(parse_divisor("0.1", d));
  TEST_ASSERT_EQUAL_INT64(1, d.num);
  TEST_ASSERT_EQUAL_UINT8(1, d.scale);
  TEST_ASSERT_TRUE(parse_divisor("-2.50", d));
  TEST_ASSERT_EQUAL_INT64(-250, d.num);
  TEST_ASSERT_EQUAL_UINT8(2, d.scale);
  TEST_ASSERT_TRUE(parse_divisor("10.", d));
  TEST_ASSERT_EQUAL_INT64(10, d.num);
  const Divisor kept = d;
  TEST_ASSERT_FALSE(parse_divisor("", d));
  TEST_ASSERT_FALSE(parse_divisor("0", d));
  TEST_ASSERT_FALSE(parse_divisor("0.000", d));
  TEST_ASSERT_FALSE(parse_divisor("1.2.3", d));
  TEST_ASSERT_FALSE(parse_divisor("1e3", d));
  TEST_ASSERT_FALSE(parse_divisor(".", d));
  TEST_ASSERT_FALSE(parse_divisor("0.0000000001", d)); // 10 decimals
  TEST_ASSERT_FALSE(parse_divisor(nullptr, d));
  TEST_ASSERT_EQUAL_INT64(kept.num, d.num);

  ValueFormat f;
  const uint16_t r[] = {1234};
  double v = 0;
  TEST_ASSERT_TRUE(parse_divisor("0.1", f.divisor));
  TEST_ASSERT_TRUE(decode(r, f, v));
  expect_exact(12340.0, v);
  TEST_ASSERT_TRUE(parse_divisor("10", f.divisor));
  TEST_ASSERT_TRUE(decode(r, f, v));
  expect_exact(123.4, v);
  const uint16_t twelve[] = {12};
  TEST_ASSERT_TRUE(parse_divisor("3", f.divisor));
  TEST_ASSERT_TRUE(decode(twelve, f, v));
  expect_exact(4.0, v);
  uint16_t out[1] = {};
  TEST_ASSERT_TRUE(parse_divisor("10", f.divisor));
  TEST_ASSERT_TRUE(encode(123.4, f, 0, out));
  TEST_ASSERT_EQUAL_UINT16(1234, out[0]);
}

namespace
{

// Transaction on a fresh request at 9600 8N1 with a 300 ms timeout, sent at t=1000 ms.
void start_sent(Transaction &t, const Request &r, bool echo_possible, EchoMode echo)
{
  SerialParams s;
  s.baud = 9600;
  TEST_ASSERT_TRUE(t.start(r, s, 300, echo_possible, echo));
  TEST_ASSERT_EQUAL(TxState::Tx, t.state());
  t.sent(1000);
  TEST_ASSERT_EQUAL(TxState::Wait, t.state());
}

} // namespace

// Response in two pieces -> Done; a second start while in flight is refused.
void test_tx_done_in_pieces()
{
  Transaction t;
  const Request r = req(Function::ReadHoldingRegisters, 0x6B, 3);
  start_sent(t, r, false, EchoMode::Absent);
  TEST_ASSERT_FALSE(t.start(r, SerialParams{}, 300, false, EchoMode::Absent));
  const auto rsp = with_crc({0x11, 0x03, 0x06, 0x02, 0x2B, 0x00, 0x00, 0x00, 0x64});
  t.receive(rsp.data(), 4, 1010);
  TEST_ASSERT_EQUAL(TxState::Wait, t.state());
  t.receive(rsp.data() + 4, rsp.size() - 4, 1020);
  TEST_ASSERT_EQUAL(TxState::Done, t.state());
  TEST_ASSERT_EQUAL_HEX16(0x0064, response_register(t.response(), 2));
  t.reset();
  TEST_ASSERT_EQUAL(TxState::Idle, t.state());
}

// Nothing arrives: timeout exactly at sent + 300 ms, not one ms earlier.
void test_tx_timeout()
{
  Transaction t;
  start_sent(t, req(Function::ReadInputRegisters, 8, 1), false, EchoMode::Absent);
  t.poll(1299);
  TEST_ASSERT_EQUAL(TxState::Wait, t.state());
  t.poll(1300);
  TEST_ASSERT_EQUAL(TxState::Error, t.state());
  TEST_ASSERT_EQUAL(TxError::Timeout, t.error());
  TEST_ASSERT_EQUAL_STRING("timeout", tx_error_name(t.error()));
}

// A partial response moves the deadline: remaining characters plus the timeout.
void test_tx_deadline_moves()
{
  Transaction t;
  start_sent(t, req(Function::ReadHoldingRegisters, 0x6B, 3), false, EchoMode::Absent);
  const auto rsp = with_crc({0x11, 0x03, 0x06, 0x02, 0x2B, 0x00, 0x00, 0x00, 0x64});
  t.receive(rsp.data(), 3, 1290);
  // 8 characters still due: 8 * 1042 us = 8.3 ms -> 9 ms, + 300 ms.
  t.poll(1598);
  TEST_ASSERT_EQUAL(TxState::Wait, t.state());
  t.poll(1599);
  TEST_ASSERT_EQUAL(TxError::Timeout, t.error());
}

// CRC, frame, function, length and exception paths of the state machine.
void test_tx_error_paths()
{
  Transaction t;
  const Request r = req(Function::ReadInputRegisters, 8, 1);
  start_sent(t, r, false, EchoMode::Absent);
  auto bad = with_crc({0x11, 0x04, 0x02, 0x00, 0x0A});
  bad[5] ^= 0xFF;
  t.receive(bad.data(), bad.size(), 1010);
  TEST_ASSERT_EQUAL(TxError::Crc, t.error());
  start_sent(t, r, false, EchoMode::Absent);
  const auto other = with_crc({0x12, 0x04, 0x02, 0x00, 0x0A});
  t.receive(other.data(), other.size(), 1010);
  TEST_ASSERT_EQUAL(TxError::Frame, t.error());
  start_sent(t, r, false, EchoMode::Absent);
  const auto fc = with_crc({0x11, 0x03, 0x02, 0x00, 0x0A});
  t.receive(fc.data(), fc.size(), 1010);
  TEST_ASSERT_EQUAL(TxError::Function, t.error());
  start_sent(t, r, false, EchoMode::Absent);
  const auto count = with_crc({0x11, 0x04, 0x04, 0x00, 0x0A, 0x00, 0x0B});
  t.receive(count.data(), count.size(), 1010);
  TEST_ASSERT_EQUAL(TxError::Length, t.error());
  start_sent(t, r, false, EchoMode::Absent);
  const auto exc = with_crc({0x11, 0x84, 0x06});
  t.receive(exc.data(), exc.size(), 1010);
  TEST_ASSERT_EQUAL(TxState::Error, t.state());
  TEST_ASSERT_EQUAL(TxError::Exception, t.error());
  TEST_ASSERT_EQUAL(Exception::ServerDeviceBusy, t.response().exception);
  start_sent(t, r, false, EchoMode::Absent);
  t.abort();
  TEST_ASSERT_EQUAL(TxError::Aborted, t.error());
}

// Echo possible: the own request comes back first and is discarded (the bus learns Present); without the echo the
// response parses directly (Absent).
void test_tx_echo_both_ways()
{
  Transaction t;
  const Request r = req(Function::ReadHoldingRegisters, 0x6B, 3);
  const auto rsp = with_crc({0x11, 0x03, 0x06, 0x02, 0x2B, 0x00, 0x00, 0x00, 0x64});
  start_sent(t, r, true, EchoMode::Unknown);
  std::vector<uint8_t> all(t.frame(), t.frame() + t.frame_length());
  all.insert(all.end(), rsp.begin(), rsp.end());
  t.receive(all.data(), 5, 1001); // part of the echo: held
  TEST_ASSERT_EQUAL(TxState::Wait, t.state());
  t.receive(all.data() + 5, all.size() - 5, 1020);
  TEST_ASSERT_EQUAL(TxState::Done, t.state());
  TEST_ASSERT_EQUAL(EchoMode::Present, t.echo_learnt());
  TEST_ASSERT_EQUAL_HEX16(0x022B, response_register(t.response(), 0));

  start_sent(t, r, true, EchoMode::Unknown);
  t.receive(rsp.data(), rsp.size(), 1020);
  TEST_ASSERT_EQUAL(TxState::Done, t.state());
  TEST_ASSERT_EQUAL(EchoMode::Absent, t.echo_learnt());

  // Without echo_possible (a DE line) an echo is a length error (the request bytes do not form the expected response).
  start_sent(t, r, false, EchoMode::Absent);
  t.receive(all.data(), all.size(), 1020);
  TEST_ASSERT_EQUAL(TxError::Length, t.error());
}

// FC 6 (response = request): unknown mode with two copies -> echo + response; one copy -> response at the deadline
// (Absent); Present mode discards the first copy and needs the second.
void test_tx_echo_single_write()
{
  Transaction t;
  Request r = req(Function::WriteSingleRegister, 1, 1);
  set_register(r, 0, 3);
  start_sent(t, r, true, EchoMode::Unknown);
  std::vector<uint8_t> two(t.frame(), t.frame() + t.frame_length());
  two.insert(two.end(), t.frame(), t.frame() + t.frame_length());
  t.receive(two.data(), two.size(), 1020);
  TEST_ASSERT_EQUAL(TxState::Done, t.state());
  TEST_ASSERT_EQUAL(EchoMode::Present, t.echo_learnt());

  start_sent(t, r, true, EchoMode::Unknown);
  t.receive(two.data(), two.size() / 2, 1020);
  TEST_ASSERT_EQUAL(TxState::Wait, t.state());
  t.poll(1300);
  TEST_ASSERT_EQUAL(TxState::Done, t.state());
  TEST_ASSERT_EQUAL(EchoMode::Absent, t.echo_learnt());

  start_sent(t, r, true, EchoMode::Present);
  t.receive(two.data(), two.size() / 2, 1010);
  TEST_ASSERT_EQUAL(TxState::Wait, t.state());
  t.poll(1300);
  TEST_ASSERT_EQUAL(TxError::Timeout, t.error());

  start_sent(t, r, true, EchoMode::Absent);
  t.receive(two.data(), two.size() / 2, 1010);
  TEST_ASSERT_EQUAL(TxState::Done, t.state());
}

// A broadcast write ends Done at the deadline (turnaround), ignoring what comes back.
void test_tx_broadcast()
{
  Transaction t;
  Request r = req(Function::WriteSingleRegister, 1, 1);
  r.unit = 0;
  start_sent(t, r, true, EchoMode::Unknown);
  t.receive(t.frame(), t.frame_length(), 1005);
  t.poll(1299);
  TEST_ASSERT_EQUAL(TxState::Wait, t.state());
  t.poll(1300);
  TEST_ASSERT_EQUAL(TxState::Done, t.state());
}

// Queue: FIFO, one active, take frees, full at capacity, unknown tickets, cancel, expire, abort.
void test_queue()
{
  Slot slots[3];
  BusQueue q;
  q.init(slots, 3);
  Job j;
  j.request = req(Function::ReadCoils, 0, 1);
  uint32_t a = 0, b = 0, c = 0, d = 0;
  TEST_ASSERT_EQUAL(SubmitResult::Ok, q.submit(j, a));
  TEST_ASSERT_EQUAL(SubmitResult::Ok, q.submit(j, b));
  TEST_ASSERT_EQUAL(SubmitResult::Ok, q.submit(j, c));
  TEST_ASSERT_EQUAL(SubmitResult::Full, q.submit(j, d));
  TEST_ASSERT_EQUAL_UINT32(1, a);
  TEST_ASSERT_EQUAL_UINT8(3, q.in_flight());
  Slot *s = q.next();
  TEST_ASSERT_EQUAL_UINT32(a, s->ticket);
  TEST_ASSERT_NULL(q.next()); // one in flight
  Result res;
  TEST_ASSERT_EQUAL(TakeResult::Pending, q.take(a, res));
  TEST_ASSERT_FALSE(q.cancel(a));
  Result done;
  done.error = TxError::Timeout;
  q.complete(a, done, 100);
  TEST_ASSERT_EQUAL(TakeResult::Done, q.take(a, res));
  TEST_ASSERT_EQUAL(TxError::Timeout, res.error);
  TEST_ASSERT_EQUAL(TakeResult::Unknown, q.take(a, res));
  TEST_ASSERT_TRUE(q.cancel(b));
  TEST_ASSERT_EQUAL_UINT32(c, q.next()->ticket);
  q.complete(c, Result{}, 100);
  q.expire(1099, 1000);
  TEST_ASSERT_EQUAL(TakeResult::Done, q.take(c, res));
  TEST_ASSERT_EQUAL(SubmitResult::Ok, q.submit(j, d));
  q.next();
  q.complete(d, Result{}, 100);
  q.expire(1100, 1000);
  TEST_ASSERT_EQUAL(TakeResult::Unknown, q.take(d, res));
  uint32_t e = 0, f = 0;
  q.submit(j, e);
  q.submit(j, f);
  q.next();
  q.abort_all(200);
  TEST_ASSERT_EQUAL_UINT8(0, q.in_flight());
  TEST_ASSERT_EQUAL(TakeResult::Done, q.take(e, res));
  TEST_ASSERT_EQUAL(TxError::Aborted, res.error);
  TEST_ASSERT_EQUAL(TakeResult::Done, q.take(f, res));
  TEST_ASSERT_EQUAL(TxError::Aborted, res.error);
  Job bad = j;
  bad.request.count = 0;
  TEST_ASSERT_EQUAL(SubmitResult::Invalid, q.submit(bad, e));
  BusQueue none;
  none.init(nullptr, 3);
  TEST_ASSERT_EQUAL(SubmitResult::NoBus, none.submit(j, e));
  TEST_ASSERT_EQUAL(TakeResult::Unknown, q.take(0, res));
}

// Re-init keeps counting tickets: an old ticket never names a new job.
void test_queue_tickets_survive_init()
{
  Slot slots[2];
  BusQueue q;
  q.init(slots, 2);
  Job j;
  uint32_t a = 0, b = 0;
  q.submit(j, a);
  q.init(slots, 2);
  q.submit(j, b);
  TEST_ASSERT_NOT_EQUAL(a, b);
  Result res;
  TEST_ASSERT_EQUAL(TakeResult::Unknown, q.take(a, res));
}

// Statistics: counters per result, last error with device and age; aborted not counted.
void test_stats()
{
  BusStats s;
  stats_sent(s);
  stats_result(s, TxError::None, 3, 1000);
  TEST_ASSERT_EQUAL_UINT32(1, s.tx_frames);
  TEST_ASSERT_EQUAL_UINT32(1, s.rx_frames);
  TEST_ASSERT_EQUAL(TxError::None, s.last_error);
  TEST_ASSERT_EQUAL_UINT32(0, stats_error_age_s(s, 5000));
  stats_result(s, TxError::Timeout, 7, 2000);
  stats_result(s, TxError::Crc, 7, 2000);
  stats_result(s, TxError::Frame, 7, 2000);
  stats_result(s, TxError::Exception, 9, 3000);
  stats_result(s, TxError::Aborted, 4, 4000);
  TEST_ASSERT_EQUAL_UINT32(1, s.timeouts);
  TEST_ASSERT_EQUAL_UINT32(1, s.crc_errors);
  TEST_ASSERT_EQUAL_UINT32(1, s.frame_errors);
  TEST_ASSERT_EQUAL_UINT32(1, s.exceptions);
  TEST_ASSERT_EQUAL_UINT32(2, s.rx_frames);
  TEST_ASSERT_EQUAL(TxError::Exception, s.last_error);
  TEST_ASSERT_EQUAL_UINT8(9, s.last_device);
  TEST_ASSERT_EQUAL_UINT32(1, stats_error_age_s(s, 4999));
  TEST_ASSERT_EQUAL_UINT32(2, stats_error_age_s(s, 5000));
}

// Owner decisions: port change on any field, echo without DE, serial parameters only when they differ, t3.5 gap.
void test_owner_decisions()
{
  PortConfig a;
  a.enabled = true;
  a.tx = 17;
  a.rx = 18;
  a.de = 16;
  PortConfig b = a;
  TEST_ASSERT_FALSE(port_changed(a, b));
  b.de = kNoPin;
  TEST_ASSERT_TRUE(port_changed(a, b));
  TEST_ASSERT_FALSE(echo_possible(a));
  TEST_ASSERT_TRUE(echo_possible(b));
  b = a;
  b.uart = 2;
  TEST_ASSERT_TRUE(port_changed(a, b));
  b = a;
  b.enabled = false;
  TEST_ASSERT_TRUE(port_changed(a, b));

  SerialParams last;
  last.baud = 9600;
  SerialParams next = last;
  TEST_ASSERT_EQUAL_UINT8(kSetBaud | kSetParity | kSetStop, serial_changes(last, false, next));
  TEST_ASSERT_EQUAL_UINT8(0, serial_changes(last, true, next));
  next.baud = 19200;
  next.stop = StopBits::Two;
  TEST_ASSERT_EQUAL_UINT8(kSetBaud | kSetStop, serial_changes(last, true, next));
  next = last;
  next.parity = Parity::Even;
  TEST_ASSERT_EQUAL_UINT8(kSetParity, serial_changes(last, true, next));

  TEST_ASSERT_FALSE(gap_elapsed(1000 + 3645, 1000, last));
  TEST_ASSERT_TRUE(gap_elapsed(1000 + 3646, 1000, last));
  TEST_ASSERT_TRUE(gap_elapsed(100, 0xFFFFF000u, last)); // wrap
}

// Frame space (GATE ModbusMasterFrameSpace): the extra characters of the format are added to t3.5; 0 keeps t3.5.
void test_gap_with_frame_space()
{
  SerialParams s;
  s.baud = 9600;
  const Timing t = timing(s);
  const uint32_t need = t.t35_us + 10u * t.char_us;
  TEST_ASSERT_FALSE(gap_elapsed(1000 + need - 1, 1000, s, 10));
  TEST_ASSERT_TRUE(gap_elapsed(1000 + need, 1000, s, 10));
  TEST_ASSERT_TRUE(gap_elapsed(1000 + t.t35_us, 1000, s, 0));
}

// Bus state: off before conflict before driver; API names.
void test_bus_state()
{
  TEST_ASSERT_EQUAL(BusState::Off, bus_state(false, true, false));
  TEST_ASSERT_EQUAL(BusState::PinConflict, bus_state(true, true, true));
  TEST_ASSERT_EQUAL(BusState::DriverError, bus_state(true, false, false));
  TEST_ASSERT_EQUAL(BusState::Ok, bus_state(true, false, true));
  TEST_ASSERT_EQUAL_STRING("off", bus_state_name(BusState::Off));
  TEST_ASSERT_EQUAL_STRING("ok", bus_state_name(BusState::Ok));
  TEST_ASSERT_EQUAL_STRING("driver_error", bus_state_name(BusState::DriverError));
  TEST_ASSERT_EQUAL_STRING("pin_conflict", bus_state_name(BusState::PinConflict));
  TEST_ASSERT_EQUAL_STRING("none", tx_error_name(TxError::None));
  TEST_ASSERT_EQUAL_STRING("crc", tx_error_name(TxError::Crc));
  TEST_ASSERT_EQUAL_STRING("frame", tx_error_name(TxError::Frame));
  TEST_ASSERT_EQUAL_STRING("frame", tx_error_name(TxError::Length));
  TEST_ASSERT_EQUAL_STRING("frame", tx_error_name(TxError::Function));
  TEST_ASSERT_EQUAL_STRING("exception", tx_error_name(TxError::Exception));
  TEST_ASSERT_EQUAL_STRING("aborted", tx_error_name(TxError::Aborted));
}

// Unity runner.
// ---- slave side ------------------------------------------------------------------------------------------------

// Map of the slave tests: unit 0x11 holding 0x6B (one register) and 0x6C-0x6D (32 bits), input 8, coil 0x13,
// discrete 0x20; unit 0x12 holding 0x6B.
struct SlaveFixture
{
  SlaveRegister entries[6];
  uint16_t queue[6] = {};
  SlaveMap map;
  uint8_t out[kMaxAdu] = {};
  std::size_t out_len = 0;
  uint8_t exception = 0;

  // Fills the entries and the map.
  SlaveFixture()
  {
    entries[0] = {0x11, RegisterType::HoldingRegisters, 0x6B, 1, {0x022B}, false};
    entries[1] = {0x11, RegisterType::HoldingRegisters, 0x6C, 2, {0x0001, 0x0002}, false};
    entries[2] = {0x11, RegisterType::InputRegisters, 0x08, 1, {0x000A}, false};
    entries[3] = {0x11, RegisterType::Coils, 0x13, 1, {1}, false};
    entries[4] = {0x11, RegisterType::DiscreteInputs, 0x20, 1, {0}, false};
    entries[5] = {0x12, RegisterType::HoldingRegisters, 0x6B, 1, {0x0005}, false};
    map.init(entries, queue, 6);
  }

  // Serves `req` (CRC appended here).
  ServeResult serve(std::vector<uint8_t> req)
  {
    const std::vector<uint8_t> f = with_crc(std::move(req));
    return map.serve(f.data(), f.size(), out, sizeof out, out_len, exception);
  }

  // The reply as a vector.
  std::vector<uint8_t> reply() const
  {
    return std::vector<uint8_t>(out, out + out_len);
  }
};

// FC 3 over a one-register and a two-register entry; FC 4, FC 1 and FC 2.
void test_slave_reads()
{
  SlaveFixture f;
  TEST_ASSERT_EQUAL(static_cast<int>(ServeResult::Reply), static_cast<int>(f.serve({0x11, 3, 0, 0x6B, 0, 3})));
  TEST_ASSERT_TRUE(with_crc({0x11, 3, 6, 0x02, 0x2B, 0, 1, 0, 2}) == f.reply());
  TEST_ASSERT_EQUAL(0, f.exception);
  f.serve({0x11, 4, 0, 8, 0, 1});
  TEST_ASSERT_TRUE(with_crc({0x11, 4, 2, 0, 0x0A}) == f.reply());
  f.serve({0x11, 1, 0, 0x13, 0, 1});
  TEST_ASSERT_TRUE(with_crc({0x11, 1, 1, 1}) == f.reply());
  f.serve({0x11, 2, 0, 0x20, 0, 1});
  TEST_ASSERT_TRUE(with_crc({0x11, 2, 1, 0}) == f.reply());
  // Unit 0x12 has its own register at the same address.
  f.serve({0x12, 3, 0, 0x6B, 0, 1});
  TEST_ASSERT_TRUE(with_crc({0x12, 3, 2, 0, 5}) == f.reply());
  // One register of the 32-bit entry is readable on its own (Z-538 choice).
  f.serve({0x11, 3, 0, 0x6D, 0, 1});
  TEST_ASSERT_TRUE(with_crc({0x11, 3, 2, 0, 2}) == f.reply());
}

// Exceptions: unknown function 1, unmapped address 2 (also the input table written by FC 6), quantity 3; an unknown
// unit and a bad CRC get no answer; a broadcast read is ignored.
void test_slave_exceptions()
{
  SlaveFixture f;
  f.serve({0x11, 7});
  TEST_ASSERT_TRUE(with_crc({0x11, 0x87, 1}) == f.reply());
  TEST_ASSERT_EQUAL(1, f.exception);
  f.serve({0x11, 3, 0, 0x6B, 0, 4});
  TEST_ASSERT_TRUE(with_crc({0x11, 0x83, 2}) == f.reply());
  f.serve({0x11, 6, 0, 8, 0, 1});
  TEST_ASSERT_TRUE(with_crc({0x11, 0x86, 2}) == f.reply());
  f.serve({0x11, 3, 0, 0x6B, 0, 0});
  TEST_ASSERT_TRUE(with_crc({0x11, 0x83, 3}) == f.reply());
  f.serve({0x11, 3, 0, 0x6B, 0, 126});
  TEST_ASSERT_TRUE(with_crc({0x11, 0x83, 3}) == f.reply());
  f.serve({0x11, 5, 0, 0x13, 0x12, 0x34});
  TEST_ASSERT_TRUE(with_crc({0x11, 0x85, 3}) == f.reply());
  TEST_ASSERT_EQUAL(static_cast<int>(ServeResult::Foreign), static_cast<int>(f.serve({0x13, 3, 0, 0x6B, 0, 1})));
  TEST_ASSERT_EQUAL(0u, f.out_len);
  TEST_ASSERT_EQUAL(static_cast<int>(ServeResult::Silent), static_cast<int>(f.serve({0x00, 3, 0, 0x6B, 0, 1})));
  std::vector<uint8_t> bad = with_crc({0x11, 3, 0, 0x6B, 0, 1});
  bad[7] ^= 1;
  TEST_ASSERT_EQUAL(static_cast<int>(ServeResult::Crc),
                    static_cast<int>(f.map.serve(bad.data(), bad.size(), f.out, sizeof f.out, f.out_len, f.exception)));
  TEST_ASSERT_EQUAL(static_cast<int>(ServeResult::Malformed), static_cast<int>(f.serve({0x11, 3, 0, 0x6B, 0})));
  uint16_t idx = 0;
  uint16_t regs[4] = {};
  TEST_ASSERT_FALSE(f.map.take(idx, regs));
}

// Writes: FC 6 queues a changed entry once, an equal value queues nothing; FC 16 over the 32-bit entry; FC 16 over
// half of it is exception 2 and changes nothing; FC 5 / FC 15 coils; a broadcast writes without a reply.
void test_slave_writes()
{
  SlaveFixture f;
  uint16_t idx = 99;
  uint16_t regs[4] = {};
  f.serve({0x11, 6, 0, 0x6B, 0x12, 0x34});
  TEST_ASSERT_TRUE(with_crc({0x11, 6, 0, 0x6B, 0x12, 0x34}) == f.reply());
  f.serve({0x11, 6, 0, 0x6B, 0x12, 0x35});
  TEST_ASSERT_TRUE(f.map.take(idx, regs));
  TEST_ASSERT_EQUAL(0, idx);
  TEST_ASSERT_EQUAL_HEX16(0x1235, regs[0]);
  TEST_ASSERT_FALSE(f.map.take(idx, regs));
  f.serve({0x11, 6, 0, 0x6B, 0x12, 0x35});
  TEST_ASSERT_FALSE(f.map.take(idx, regs));
  f.serve({0x11, 16, 0, 0x6C, 0, 2, 4, 0xAA, 0xBB, 0xCC, 0xDD});
  TEST_ASSERT_TRUE(with_crc({0x11, 16, 0, 0x6C, 0, 2}) == f.reply());
  TEST_ASSERT_TRUE(f.map.take(idx, regs));
  TEST_ASSERT_EQUAL(1, idx);
  TEST_ASSERT_EQUAL_HEX16(0xAABB, regs[0]);
  TEST_ASSERT_EQUAL_HEX16(0xCCDD, regs[1]);
  f.serve({0x11, 16, 0, 0x6B, 0, 2, 4, 0, 1, 0, 2});
  TEST_ASSERT_TRUE(with_crc({0x11, 0x90, 2}) == f.reply());
  TEST_ASSERT_EQUAL_HEX16(0x1235, f.entries[0].regs[0]);
  f.serve({0x11, 5, 0, 0x13, 0, 0});
  TEST_ASSERT_TRUE(with_crc({0x11, 5, 0, 0x13, 0, 0}) == f.reply());
  TEST_ASSERT_EQUAL(0, f.entries[3].regs[0]);
  f.serve({0x11, 15, 0, 0x13, 0, 1, 1, 1});
  TEST_ASSERT_TRUE(with_crc({0x11, 15, 0, 0x13, 0, 1}) == f.reply());
  TEST_ASSERT_EQUAL(1, f.entries[3].regs[0]);
  TEST_ASSERT_TRUE(f.map.take(idx, regs));
  TEST_ASSERT_EQUAL(3, idx);
  TEST_ASSERT_EQUAL(static_cast<int>(ServeResult::Silent), static_cast<int>(f.serve({0, 6, 0, 0x6B, 0, 9})));
  TEST_ASSERT_EQUAL(9, f.entries[0].regs[0]);
  TEST_ASSERT_EQUAL(9, f.entries[5].regs[0]);
  // set() (Lua SetValue) changes the registers without a queue entry.
  f.map.take(idx, regs);
  f.map.take(idx, regs);
  const uint16_t v[4] = {7, 0, 0, 0};
  TEST_ASSERT_TRUE(f.map.set(0, v));
  TEST_ASSERT_FALSE(f.map.set(6, v));
  TEST_ASSERT_FALSE(f.map.take(idx, regs));
  f.serve({0x11, 3, 0, 0x6B, 0, 1});
  TEST_ASSERT_TRUE(with_crc({0x11, 3, 2, 0, 7}) == f.reply());
}

// Request lengths; the receiver ends a frame by length at once, by t3.5 of silence otherwise, keeps the bytes after
// a frame, drops a matching echo and restores a partly matched one.
void test_slave_receiver()
{
  const uint8_t fixed[] = {1, 3};
  TEST_ASSERT_EQUAL(8u, expected_request_length(fixed, 2));
  const uint8_t multi[] = {1, 16, 0, 0, 0, 2, 4};
  TEST_ASSERT_EQUAL(0u, expected_request_length(multi, 6));
  TEST_ASSERT_EQUAL(13u, expected_request_length(multi, 7));
  const uint8_t other[] = {1, 7};
  TEST_ASSERT_EQUAL(0u, expected_request_length(other, 2));

  SerialParams s; // 19200: t3.5 = 2006 us
  SlaveReceiver r;
  const std::vector<uint8_t> req = with_crc({0x11, 3, 0, 0x6B, 0, 1});
  r.push(req.data(), 5, 1000);
  TEST_ASSERT_FALSE(r.ready(1000, s));
  TEST_ASSERT_TRUE(r.ready(100000, s));
  TEST_ASSERT_EQUAL(5u, r.length());
  r.reset();
  r.push(req.data(), 5, 1000);
  r.push(req.data() + 5, 3, 1500);
  TEST_ASSERT_TRUE(r.ready(1500, s));
  TEST_ASSERT_EQUAL(8u, r.length());
  r.consume();
  TEST_ASSERT_FALSE(r.ready(1500, s));
  // Unknown function: only silence ends it, exactly at t3.5.
  r.push(other, 2, 2000);
  TEST_ASSERT_FALSE(r.ready(2000 + timing(s).t35_us - 1, s));
  TEST_ASSERT_TRUE(r.ready(2000 + timing(s).t35_us, s));
  TEST_ASSERT_EQUAL(2u, r.length());
  r.consume();
  // Two requests in one read: the second stays.
  std::vector<uint8_t> two = req;
  two.insert(two.end(), req.begin(), req.end());
  r.push(two.data(), two.size(), 5000);
  TEST_ASSERT_TRUE(r.ready(5000, s));
  r.consume();
  TEST_ASSERT_TRUE(r.ready(5000, s));
  TEST_ASSERT_EQUAL_MEMORY(req.data(), r.frame(), 8);
  r.consume();
  // Echo of the reply dropped, then the next request.
  const std::vector<uint8_t> reply = with_crc({0x11, 3, 2, 0, 7});
  r.expect_echo(reply.data(), reply.size());
  std::vector<uint8_t> both = reply;
  both.insert(both.end(), req.begin(), req.end());
  r.push(both.data(), both.size(), 9000);
  TEST_ASSERT_TRUE(r.ready(9000, s));
  TEST_ASSERT_EQUAL_MEMORY(req.data(), r.frame(), 8);
  r.consume();
  // No echo (a transceiver that does not hear itself): the request shares "11 03" with the reply and is restored.
  r.expect_echo(reply.data(), reply.size());
  r.push(req.data(), req.size(), 12000);
  TEST_ASSERT_TRUE(r.ready(12000, s));
  TEST_ASSERT_EQUAL_MEMORY(req.data(), r.frame(), 8);
  r.consume();
  // Partly matched echo then silence: the bytes are a frame.
  r.expect_echo(reply.data(), reply.size());
  r.push(req.data(), 2, 20000);
  TEST_ASSERT_FALSE(r.ready(20000, s));
  TEST_ASSERT_TRUE(r.ready(30000, s));
  TEST_ASSERT_EQUAL(2u, r.length());
}

// Another slave's traffic on the line: a foreign reply that starts like a request is not ended by length; at
// silence it is one 9-byte frame served as Foreign; a request glued behind it in one read is recovered by the CRC
// search; a 5-byte frame with a bad CRC is served as Crc (no recovery); an overflow is dropped and the next request
// served.
void test_slave_receiver_foreign()
{
  SerialParams s;
  SlaveReceiver r;
  SlaveFixture f;
  const std::vector<uint8_t> foreign = with_crc({0x03, 3, 4, 0, 1, 0, 2});
  const std::vector<uint8_t> req = with_crc({0x11, 3, 0, 0x6B, 0, 1});
  r.push(foreign.data(), foreign.size(), 1000);
  TEST_ASSERT_FALSE(r.ready(1000, s));
  TEST_ASSERT_TRUE(r.ready(100000, s));
  TEST_ASSERT_EQUAL(9u, r.length());
  TEST_ASSERT_EQUAL(static_cast<int>(ServeResult::Foreign),
                    static_cast<int>(f.map.serve(r.frame(), r.length(), f.out, sizeof f.out, f.out_len, f.exception)));
  r.consume();
  std::vector<uint8_t> glued = foreign;
  glued.insert(glued.end(), req.begin(), req.end());
  r.push(glued.data(), glued.size(), 200000);
  TEST_ASSERT_FALSE(r.ready(200000, s));
  TEST_ASSERT_TRUE(r.ready(300000, s));
  TEST_ASSERT_EQUAL(8u, r.length());
  TEST_ASSERT_EQUAL_MEMORY(req.data(), r.frame(), 8);
  r.consume();
  std::vector<uint8_t> bad = with_crc({0x11, 7, 1});
  bad[4] ^= 1;
  r.push(bad.data(), bad.size(), 400000);
  TEST_ASSERT_TRUE(r.ready(500000, s));
  TEST_ASSERT_EQUAL(5u, r.length());
  TEST_ASSERT_EQUAL(static_cast<int>(ServeResult::Crc),
                    static_cast<int>(f.map.serve(r.frame(), r.length(), f.out, sizeof f.out, f.out_len, f.exception)));
  r.consume();
  const std::vector<uint8_t> noise(kMaxAdu + 10, 0x55);
  r.push(noise.data(), noise.size(), 600000);
  TEST_ASSERT_FALSE(r.ready(700000, s));
  r.push(req.data(), req.size(), 800000);
  TEST_ASSERT_TRUE(r.ready(800000, s));
  TEST_ASSERT_EQUAL_MEMORY(req.data(), r.frame(), 8);
}

// Slave counters: a request (and its exception reply), a CRC error, a broken frame; a foreign frame changes nothing.
void test_slave_stats()
{
  BusStats st;
  stats_served(st, ServeResult::Reply, 0, 0x11, 100);
  TEST_ASSERT_EQUAL(1u, st.rx_frames);
  TEST_ASSERT_EQUAL(static_cast<int>(TxError::None), static_cast<int>(st.last_error));
  stats_served(st, ServeResult::Reply, 2, 0x11, 200);
  TEST_ASSERT_EQUAL(2u, st.rx_frames);
  TEST_ASSERT_EQUAL(1u, st.exceptions);
  TEST_ASSERT_EQUAL(static_cast<int>(TxError::Exception), static_cast<int>(st.last_error));
  stats_served(st, ServeResult::Crc, 0, 0x11, 300);
  TEST_ASSERT_EQUAL(1u, st.crc_errors);
  stats_served(st, ServeResult::Malformed, 0, 0x12, 400);
  TEST_ASSERT_EQUAL(1u, st.frame_errors);
  TEST_ASSERT_EQUAL(0x12, st.last_device);
  TEST_ASSERT_EQUAL(400u, st.last_error_ms);
  stats_served(st, ServeResult::Foreign, 0, 0x03, 500);
  TEST_ASSERT_EQUAL(2u, st.rx_frames);
  TEST_ASSERT_EQUAL(0x12, st.last_device);
  TEST_ASSERT_EQUAL(400u, st.last_error_ms);
}

// Runs every test.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_crc_vectors);
  RUN_TEST(test_fc1_read_coils);
  RUN_TEST(test_fc2_read_discrete);
  RUN_TEST(test_fc3_read_holding);
  RUN_TEST(test_fc4_read_input);
  RUN_TEST(test_fc5_write_coil);
  RUN_TEST(test_fc6_write_register);
  RUN_TEST(test_fc15_write_coils);
  RUN_TEST(test_fc16_write_registers);
  RUN_TEST(test_request_limits);
  RUN_TEST(test_exception_frames);
  RUN_TEST(test_parse_errors);
  RUN_TEST(test_timing);
  RUN_TEST(test_codec_enum_indices);
  RUN_TEST(test_codec_endianness_32);
  RUN_TEST(test_codec_widths);
  RUN_TEST(test_codec_types);
  RUN_TEST(test_codec_float);
  RUN_TEST(test_codec_bit_field);
  RUN_TEST(test_codec_divisor);
  RUN_TEST(test_tx_done_in_pieces);
  RUN_TEST(test_tx_timeout);
  RUN_TEST(test_tx_deadline_moves);
  RUN_TEST(test_tx_error_paths);
  RUN_TEST(test_tx_echo_both_ways);
  RUN_TEST(test_tx_echo_single_write);
  RUN_TEST(test_tx_broadcast);
  RUN_TEST(test_queue);
  RUN_TEST(test_queue_tickets_survive_init);
  RUN_TEST(test_stats);
  RUN_TEST(test_owner_decisions);
  RUN_TEST(test_gap_with_frame_space);
  RUN_TEST(test_bus_state);
  RUN_TEST(test_slave_reads);
  RUN_TEST(test_slave_exceptions);
  RUN_TEST(test_slave_writes);
  RUN_TEST(test_slave_receiver);
  RUN_TEST(test_slave_receiver_foreign);
  RUN_TEST(test_slave_stats);
  return UNITY_END();
}

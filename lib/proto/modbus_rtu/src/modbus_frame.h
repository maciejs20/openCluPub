#pragma once

// Modbus RTU frames of the master side (Modbus Application Protocol V1.1b3, Modbus over Serial Line V1.02): the
// CRC-16/MODBUS, the request frames of function codes 1, 2, 3, 4, 5, 6, 15 and 16, the parse of their responses
// (normal and exception), the exception names and the t1.5/t3.5 character timing.  Pure logic, no hardware; any
// thread (no state).
//
// Invariants: a built frame is at most kMaxAdu bytes and ends with the CRC low byte first; a parse never reads past
// the given length; the serial enums keep the indices of the OM ModbusRTU object (object_modbus_rtu_v1.xml:
// Parity 0/1/2, StopBits 0 = 1, 1 = 1.5, 2 = 2).

#include <cstddef>
#include <cstdint>

namespace modbus_rtu
{

// Largest RTU frame (address + PDU of 253 bytes + CRC).
constexpr std::size_t kMaxAdu = 256;

// Quantity limits of the specification (MODBUS Application Protocol 6.1-6.12).
constexpr uint16_t kMaxReadBits = 2000;
constexpr uint16_t kMaxReadRegisters = 125;
constexpr uint16_t kMaxWriteBits = 1968;
constexpr uint16_t kMaxWriteRegisters = 123;
// Bytes of the largest data part of a request or a response (123 registers = 246 bytes; 2000 bits = 250 bytes).
constexpr std::size_t kMaxData = 250;

// Unit address 0 is the broadcast (writes only, no response); 1-247 are devices.
constexpr uint8_t kBroadcast = 0;
constexpr uint8_t kMaxUnit = 247;

enum class Function : uint8_t
{
  ReadCoils = 1,
  ReadDiscreteInputs = 2,
  ReadHoldingRegisters = 3,
  ReadInputRegisters = 4,
  WriteSingleCoil = 5,
  WriteSingleRegister = 6,
  WriteMultipleCoils = 15,
  WriteMultipleRegisters = 16,
};

// Exception codes (MODBUS Application Protocol 7); 9 is not defined.
enum class Exception : uint8_t
{
  None = 0,
  IllegalFunction = 1,
  IllegalDataAddress = 2,
  IllegalDataValue = 3,
  ServerDeviceFailure = 4,
  Acknowledge = 5,
  ServerDeviceBusy = 6,
  NegativeAcknowledge = 7, // legacy (Modbus Plus)
  MemoryParityError = 8,
  GatewayPathUnavailable = 10,
  GatewayTargetFailed = 11,
};

// Serial frame format; values = OM ModbusRTU Parity / StopBits indices.
enum class Parity : uint8_t
{
  None = 0,
  Odd = 1,
  Even = 2,
};

enum class StopBits : uint8_t
{
  One = 0,
  OneHalf = 1,
  Two = 2,
};

struct SerialParams
{
  uint32_t baud = 19200; // OM TransmissionSpeed default
  Parity parity = Parity::None;
  StopBits stop = StopBits::One;
};

// One request.  `count` is the quantity of FC 1-4, 15, 16; `data` the payload of the writes: FC 5 data[0] != 0 =
// ON, FC 6 the register in data[0..1] (big endian, as on the wire), FC 15 the packed coils (LSB = first coil), FC 16
// the registers big endian.  Fill the writes with set_register() / set_coil().
struct Request
{
  uint8_t unit = 1;
  Function fc = Function::ReadHoldingRegisters;
  uint16_t address = 0;
  uint16_t count = 1;
  uint8_t data[kMaxData] = {};
};

// Register `i` (0-based) of a register write: big endian in data.
void set_register(Request &r, uint16_t i, uint16_t value);
// Coil `i` (0-based) of a coil write: FC 15 packed bit, FC 5 the single coil (i ignored).
void set_coil(Request &r, uint16_t i, bool on);

// Response of a successful parse.  `exception` != None for an exception response (no data then).  Reads: `bytes`
// data bytes as on the wire (registers big endian, coils packed LSB first).  Writes: the echoed address and count
// (FC 5/6: the echoed value in `value`).
struct Response
{
  uint8_t unit = 0;
  uint8_t fc = 0;
  Exception exception = Exception::None;
  uint8_t raw_exception = 0; // the code as received (also undefined ones)
  uint16_t address = 0;
  uint16_t count = 0;
  uint16_t value = 0;
  uint8_t bytes = 0;
  uint8_t data[kMaxData] = {};
};

// Register `i` of a read response (big endian on the wire).
uint16_t response_register(const Response &r, uint16_t i);
// Bit `i` of a coil / discrete input read response.
bool response_bit(const Response &r, uint16_t i);

// CRC-16/MODBUS (poly 0xA001 reflected, init 0xFFFF) of `n` bytes.
uint16_t crc16(const uint8_t *data, std::size_t n);

// True for a request the specification allows: unit 1-247 (0 only for writes), quantity within its function's
// limit, address + quantity within 65536.
bool request_valid(const Request &r);

// Writes the RTU frame of `r` into `out`; returns its length, 0 when the request is invalid or `cap` too small.
std::size_t build_request(const Request &r, uint8_t *out, std::size_t cap);

// Writes the frame of `r` like build_request but takes every unit 0-255 for every function (the Modbus TCP unit
// identifier, Modbus Messaging on TCP/IP V1.0b 4.4.1.1, has no broadcast); 0 when the function, quantity or address
// is invalid or `cap` too small.
std::size_t build_frame_any_unit(const Request &r, uint8_t *out, std::size_t cap);

// Length of the complete response to `r` whose first `len` received bytes are `buf`: the exception length (5) when
// the function byte has bit 7 set, the read length from the byte count, the fixed write length (8); 0 when not yet
// known (fewer than 2 or 3 bytes).
std::size_t expected_response_length(const Request &r, const uint8_t *buf, std::size_t len);

enum class ParseResult : uint8_t
{
  Ok = 0,      // a normal response that matches the request
  Exception,   // an exception response (out.exception set)
  Incomplete,  // more bytes are needed
  Crc,         // the CRC does not match
  Frame,       // wrong unit or echoed field
  Length,      // more bytes than the response has, or a read byte count that does not match the request
  Function,    // a function code other than the request's (normal or exception)
};

// Parses the response to `r` in `buf` (exactly the bytes after the request's own echo, if any).
ParseResult parse_response(const Request &r, const uint8_t *buf, std::size_t len, Response &out);

// English name of exception code `code` ("illegal data address"); "unknown" for an undefined code.
const char *exception_name(uint8_t code);
// True for a code of the Exception list.
bool exception_known(uint8_t code);

// Character timing of a frame format: t1.5 and t3.5 in microseconds.
struct Timing
{
  uint32_t t15_us = 0;
  uint32_t t35_us = 0;
  uint32_t char_us = 0; // one character (10 or 11 bits)
};

// Bits per character: 11 with a parity bit or more than one stop bit, 10 otherwise (1 start, 8 data).
uint8_t bits_per_char(const SerialParams &s);

// t1.5 / t3.5 rounded up; above 19200 baud the fixed 750 / 1750 us of Modbus over Serial Line 2.5.1.1.
Timing timing(const SerialParams &s);

} // namespace modbus_rtu

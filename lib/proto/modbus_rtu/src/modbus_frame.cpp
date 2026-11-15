// Modbus RTU frames (see modbus_frame.h): CRC, request build, response length and parse, exception names, timing.

#include "modbus_frame.h"

namespace modbus_rtu
{
namespace
{

// Bytes of the fixed frames: address, function, two 16-bit fields, CRC.
constexpr std::size_t kFixedFrame = 8;
// Exception response: address, function | 0x80, code, CRC.
constexpr std::size_t kExceptionFrame = 5;
// Read response header (address, function, byte count) and the CRC.
constexpr std::size_t kReadHeader = 3;
constexpr std::size_t kCrcBytes = 2;
// Bit 7 of the function byte marks an exception response.
constexpr uint8_t kExceptionBit = 0x80;
// FC 5 values of ON and OFF (MODBUS Application Protocol 6.5).
constexpr uint16_t kCoilOn = 0xFF00;
constexpr uint16_t kCoilOff = 0x0000;
// Above this speed the timing is fixed (Modbus over Serial Line 2.5.1.1).
constexpr uint32_t kFixedTimingBaud = 19200;
constexpr uint32_t kFixedT15Us = 750;
constexpr uint32_t kFixedT35Us = 1750;

// Big-endian 16-bit field at `p`.
uint16_t be16(const uint8_t *p)
{
  return static_cast<uint16_t>((p[0] << 8) | p[1]);
}

// Writes `v` big endian at `p`.
void put_be16(uint8_t *p, uint16_t v)
{
  p[0] = static_cast<uint8_t>(v >> 8);
  p[1] = static_cast<uint8_t>(v & 0xFF);
}

// True for the read functions (FC 1-4).
bool is_read(Function fc)
{
  return fc == Function::ReadCoils || fc == Function::ReadDiscreteInputs || fc == Function::ReadHoldingRegisters ||
         fc == Function::ReadInputRegisters;
}

// True for the bit reads (FC 1, 2).
bool is_bit_read(Function fc)
{
  return fc == Function::ReadCoils || fc == Function::ReadDiscreteInputs;
}

// Data bytes a read of `r` returns: packed bits or two bytes per register.
std::size_t read_bytes(const Request &r)
{
  return is_bit_read(r.fc) ? (r.count + 7u) / 8u : r.count * 2u;
}

// Data bytes of a multiple write (FC 15 packed bits, FC 16 registers).
std::size_t write_bytes(const Request &r)
{
  return r.fc == Function::WriteMultipleCoils ? (r.count + 7u) / 8u : r.count * 2u;
}

// Largest quantity of the function; 1 for the single writes.
uint16_t max_count(Function fc)
{
  switch (fc)
  {
  case Function::ReadCoils:
  case Function::ReadDiscreteInputs:
    return kMaxReadBits;
  case Function::ReadHoldingRegisters:
  case Function::ReadInputRegisters:
    return kMaxReadRegisters;
  case Function::WriteMultipleCoils:
    return kMaxWriteBits;
  case Function::WriteMultipleRegisters:
    return kMaxWriteRegisters;
  case Function::WriteSingleCoil:
  case Function::WriteSingleRegister:
    return 1;
  }
  return 0;
}

// Appends the CRC (low byte first) after `n` bytes; returns the new length.
std::size_t append_crc(uint8_t *out, std::size_t n)
{
  const uint16_t crc = crc16(out, n);
  out[n] = static_cast<uint8_t>(crc & 0xFF);
  out[n + 1] = static_cast<uint8_t>(crc >> 8);
  return n + kCrcBytes;
}

// True when the last two bytes of the `len`-byte frame are its CRC.
bool crc_ok(const uint8_t *buf, std::size_t len)
{
  const uint16_t crc = crc16(buf, len - kCrcBytes);
  return buf[len - 2] == static_cast<uint8_t>(crc & 0xFF) && buf[len - 1] == static_cast<uint8_t>(crc >> 8);
}

// Data part of a read response: the byte count must be the one the request asks for.
ParseResult parse_read(const Request &r, const uint8_t *buf, Response &out)
{
  if (buf[2] != read_bytes(r))
  {
    return ParseResult::Length;
  }
  out.bytes = buf[2];
  for (uint8_t i = 0; i < out.bytes; ++i)
  {
    out.data[i] = buf[kReadHeader + i];
  }
  out.address = r.address;
  out.count = r.count;
  return ParseResult::Ok;
}

// A write response echoes address and value (FC 5/6) or address and quantity (FC 15/16); any difference is a frame
// error.
ParseResult parse_write(const Request &r, const uint8_t *buf, Response &out)
{
  out.address = be16(buf + 2);
  const uint16_t second = be16(buf + 4);
  if (out.address != r.address)
  {
    return ParseResult::Frame;
  }
  if (r.fc == Function::WriteSingleCoil)
  {
    out.value = second;
    out.count = 1;
    return second == (r.data[0] != 0 ? kCoilOn : kCoilOff) ? ParseResult::Ok : ParseResult::Frame;
  }
  if (r.fc == Function::WriteSingleRegister)
  {
    out.value = second;
    out.count = 1;
    return second == be16(r.data) ? ParseResult::Ok : ParseResult::Frame;
  }
  out.count = second;
  return second == r.count ? ParseResult::Ok : ParseResult::Frame;
}

// Function, quantity and address range of the specification (the unit is not checked).
bool fields_valid(const Request &r)
{
  const uint16_t max = max_count(r.fc);
  return max != 0 && r.count >= 1 && r.count <= max && static_cast<uint32_t>(r.address) + r.count <= 0x10000u;
}

} // namespace

// Big endian at 2*i; ignored past the data area.
void set_register(Request &r, uint16_t i, uint16_t value)
{
  if (2u * i + 1u < kMaxData)
  {
    put_be16(r.data + 2u * i, value);
  }
}

// FC 5 keeps the state in data[0]; FC 15 packs LSB first.
void set_coil(Request &r, uint16_t i, bool on)
{
  if (r.fc == Function::WriteSingleCoil)
  {
    r.data[0] = on ? 1 : 0;
    return;
  }
  if (i / 8u >= kMaxData)
  {
    return;
  }
  const uint8_t mask = static_cast<uint8_t>(1u << (i % 8u));
  r.data[i / 8u] = static_cast<uint8_t>(on ? (r.data[i / 8u] | mask) : (r.data[i / 8u] & ~mask));
}

// Big endian at 2*i; 0 past the received bytes.
uint16_t response_register(const Response &r, uint16_t i)
{
  return 2u * i + 1u < r.bytes ? be16(r.data + 2u * i) : 0;
}

// LSB first; false past the received bytes.
bool response_bit(const Response &r, uint16_t i)
{
  return i / 8u < r.bytes && (r.data[i / 8u] & (1u << (i % 8u))) != 0;
}

// Bitwise reflected CRC; a table would cost 512 bytes of flash for frames of at most 256 bytes.
uint16_t crc16(const uint8_t *data, std::size_t n)
{
  uint16_t crc = 0xFFFF;
  for (std::size_t i = 0; i < n; ++i)
  {
    crc = static_cast<uint16_t>(crc ^ data[i]);
    for (int b = 0; b < 8; ++b)
    {
      crc = (crc & 1u) != 0 ? static_cast<uint16_t>((crc >> 1) ^ 0xA001u) : static_cast<uint16_t>(crc >> 1);
    }
  }
  return crc;
}

// Unit, quantity and address range of the specification.
bool request_valid(const Request &r)
{
  if (r.unit > kMaxUnit || (r.unit == kBroadcast && is_read(r.fc)))
  {
    return false;
  }
  return fields_valid(r);
}

// The unit checks of request_valid, then the frame.
std::size_t build_request(const Request &r, uint8_t *out, std::size_t cap)
{
  return request_valid(r) ? build_frame_any_unit(r, out, cap) : 0;
}

// Address, function, the two 16-bit fields (FC 15/16: plus byte count and data), CRC; the unit byte as given.
std::size_t build_frame_any_unit(const Request &r, uint8_t *out, std::size_t cap)
{
  if (!fields_valid(r))
  {
    return 0;
  }
  const bool multiple = r.fc == Function::WriteMultipleCoils || r.fc == Function::WriteMultipleRegisters;
  const std::size_t data = multiple ? write_bytes(r) : 0;
  const std::size_t len = kFixedFrame + (multiple ? 1 + data : 0);
  if (len > cap)
  {
    return 0;
  }
  out[0] = r.unit;
  out[1] = static_cast<uint8_t>(r.fc);
  put_be16(out + 2, r.address);
  if (r.fc == Function::WriteSingleCoil)
  {
    put_be16(out + 4, r.data[0] != 0 ? kCoilOn : kCoilOff);
  }
  else if (r.fc == Function::WriteSingleRegister)
  {
    put_be16(out + 4, be16(r.data));
  }
  else
  {
    put_be16(out + 4, r.count);
  }
  std::size_t n = 6;
  if (multiple)
  {
    out[n++] = static_cast<uint8_t>(data);
    for (std::size_t i = 0; i < data; ++i)
    {
      out[n++] = r.data[i];
    }
  }
  return append_crc(out, n);
}

// Decided by the function byte (exception bit) and, for reads, the byte count.
std::size_t expected_response_length(const Request &r, const uint8_t *buf, std::size_t len)
{
  if (len < 2)
  {
    return 0;
  }
  if ((buf[1] & kExceptionBit) != 0)
  {
    return kExceptionFrame;
  }
  if (!is_read(r.fc))
  {
    return kFixedFrame;
  }
  return len < kReadHeader ? 0 : kReadHeader + buf[2] + kCrcBytes;
}

// Order of the checks: length, CRC, unit, function, then the function's own fields.
ParseResult parse_response(const Request &r, const uint8_t *buf, std::size_t len, Response &out)
{
  const std::size_t want = expected_response_length(r, buf, len);
  if (want == 0 || len < want)
  {
    return ParseResult::Incomplete;
  }
  if (len > want)
  {
    return ParseResult::Length;
  }
  if (!crc_ok(buf, len))
  {
    return ParseResult::Crc;
  }
  out = Response{};
  out.unit = buf[0];
  out.fc = static_cast<uint8_t>(buf[1] & ~kExceptionBit);
  if (out.unit != r.unit)
  {
    return ParseResult::Frame;
  }
  if (out.fc != static_cast<uint8_t>(r.fc))
  {
    return ParseResult::Function;
  }
  if ((buf[1] & kExceptionBit) != 0)
  {
    out.raw_exception = buf[2];
    out.exception = exception_known(buf[2]) ? static_cast<Exception>(buf[2]) : Exception::None;
    return ParseResult::Exception;
  }
  return is_read(r.fc) ? parse_read(r, buf, out) : parse_write(r, buf, out);
}

// Names of MODBUS Application Protocol 7.
const char *exception_name(uint8_t code)
{
  switch (code)
  {
  case 1: return "illegal function";
  case 2: return "illegal data address";
  case 3: return "illegal data value";
  case 4: return "server device failure";
  case 5: return "acknowledge";
  case 6: return "server device busy";
  case 7: return "negative acknowledge";
  case 8: return "memory parity error";
  case 10: return "gateway path unavailable";
  case 11: return "gateway target failed to respond";
  default: return "unknown";
  }
}

// 1-8, 10, 11.
bool exception_known(uint8_t code)
{
  return (code >= 1 && code <= 8) || code == 10 || code == 11;
}

// 1 start + 8 data + parity + stop bits; 1.5 stop bits count as two whole bit times like 2.
uint8_t bits_per_char(const SerialParams &s)
{
  return s.parity != Parity::None || s.stop != StopBits::One ? 11 : 10;
}

// Rounded up in microseconds: 1.5 and 3.5 character times; fixed above 19200 baud.
Timing timing(const SerialParams &s)
{
  Timing t;
  if (s.baud == 0)
  {
    return t;
  }
  const uint64_t bits = bits_per_char(s);
  t.char_us = static_cast<uint32_t>((bits * 1000000u + s.baud - 1) / s.baud);
  if (s.baud > kFixedTimingBaud)
  {
    t.t15_us = kFixedT15Us;
    t.t35_us = kFixedT35Us;
    return t;
  }
  const uint64_t den = 10ull * s.baud;
  t.t15_us = static_cast<uint32_t>((15ull * bits * 1000000u + den - 1) / den);
  t.t35_us = static_cast<uint32_t>((35ull * bits * 1000000u + den - 1) / den);
  return t;
}

} // namespace modbus_rtu

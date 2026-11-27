// Modbus TCP framing over the RTU code (see modbus_tcp.h): MBAP header, request ADU, response parse, request serve,
// the SocketAddress text and the socket budget decision.

#include "modbus_tcp.h"

namespace modbus_tcp
{
namespace
{

// Big-endian 16-bit field at `p`.
std::uint16_t be16(const std::uint8_t *p)
{
  return static_cast<std::uint16_t>((p[0] << 8) | p[1]);
}

// Writes `v` big-endian at `p`.
void put_be16(std::uint8_t *p, std::uint16_t v)
{
  p[0] = static_cast<std::uint8_t>(v >> 8);
  p[1] = static_cast<std::uint8_t>(v & 0xFFu);
}

// Appends the CRC of the `n` bytes at `p` right after them (the RTU form of an ADU body); returns n + 2.
std::size_t add_crc(std::uint8_t *p, std::size_t n)
{
  const std::uint16_t c = modbus_rtu::crc16(p, n);
  p[n] = static_cast<std::uint8_t>(c & 0xFFu);
  p[n + 1] = static_cast<std::uint8_t>(c >> 8);
  return n + 2;
}

// Reads a decimal number of at most `digits` digits at `p` into `out`; returns the position after it, nullptr when
// there is no digit or the number exceeds `max`.
const char *read_decimal(const char *p, unsigned digits, std::uint32_t max, std::uint32_t &out)
{
  out = 0;
  unsigned n = 0;
  while (*p >= '0' && *p <= '9' && n < digits)
  {
    out = out * 10u + static_cast<std::uint32_t>(*p - '0');
    ++p;
    ++n;
  }
  // More digits than allowed also lands here: the next character is a digit, not a separator.
  return n == 0 || out > max || (*p >= '0' && *p <= '9') ? nullptr : p;
}

} // namespace

// Header complete: protocol 0 and a length of the allowed range give the ADU end.
FrameState frame_state(const std::uint8_t *buf, std::size_t len, std::size_t &adu_len)
{
  adu_len = 0;
  if (len < kPrefixBytes)
  {
    return FrameState::Incomplete;
  }
  const std::uint16_t length = be16(buf + 4);
  if (be16(buf + 2) != 0 || length < kMinLength || length > kMaxLength)
  {
    return FrameState::Invalid;
  }
  if (len < kPrefixBytes + length)
  {
    return FrameState::Incomplete;
  }
  adu_len = kPrefixBytes + length;
  return FrameState::Complete;
}

// RTU frame of the request at out + 6 (any unit), its CRC dropped, the MBAP prefix in front.
std::size_t build_request(const modbus_rtu::Request &r, std::uint16_t tid, std::uint8_t *out, std::size_t cap)
{
  if (cap < kPrefixBytes + modbus_rtu::kMaxAdu)
  {
    return 0;
  }
  const std::size_t rtu = modbus_rtu::build_frame_any_unit(r, out + kPrefixBytes, cap - kPrefixBytes);
  if (rtu == 0)
  {
    return 0;
  }
  const std::size_t body = rtu - 2;
  put_be16(out, tid);
  put_be16(out + 2, 0);
  put_be16(out + 4, static_cast<std::uint16_t>(body));
  return kPrefixBytes + body;
}

// Header checks first, then the RTU parse of the body with its CRC added in place (the two bytes after the ADU are
// restored).
modbus_rtu::TxError parse_response(const modbus_rtu::Request &r, std::uint16_t tid, std::uint8_t *buf,
                                   std::size_t len, modbus_rtu::Response &out)
{
  std::size_t adu = 0;
  if (frame_state(buf, len, adu) != FrameState::Complete || adu != len || be16(buf) != tid ||
      buf[kPrefixBytes] != r.unit)
  {
    return modbus_rtu::TxError::Frame;
  }
  const std::uint8_t saved[kCrcRoom] = {buf[len], buf[len + 1]};
  const std::size_t rtu_len = add_crc(buf + kPrefixBytes, len - kPrefixBytes);
  const modbus_rtu::ParseResult p = modbus_rtu::parse_response(r, buf + kPrefixBytes, rtu_len, out);
  buf[len] = saved[0];
  buf[len + 1] = saved[1];
  switch (p)
  {
  case modbus_rtu::ParseResult::Ok: return modbus_rtu::TxError::None;
  case modbus_rtu::ParseResult::Exception: return modbus_rtu::TxError::Exception;
  case modbus_rtu::ParseResult::Function: return modbus_rtu::TxError::Function;
  // The ADU is complete, so a PDU shorter than its function needs has a wrong length too.
  case modbus_rtu::ParseResult::Incomplete:
  case modbus_rtu::ParseResult::Length: return modbus_rtu::TxError::Length;
  case modbus_rtu::ParseResult::Crc:
  case modbus_rtu::ParseResult::Frame:
  default: return modbus_rtu::TxError::Frame;
  }
}

// The body with its CRC goes to the RTU serve; its reply (at out + 6) loses the CRC and gets the request's MBAP
// prefix.
modbus_rtu::ServeResult serve(modbus_rtu::SlaveMap &map, std::uint8_t *buf, std::size_t len, std::uint8_t *out,
                              std::size_t cap, std::size_t &out_len, std::uint8_t &exception)
{
  out_len = 0;
  exception = 0;
  std::size_t adu = 0;
  if (frame_state(buf, len, adu) != FrameState::Complete || adu != len || cap < kPrefixBytes + modbus_rtu::kMaxAdu)
  {
    return modbus_rtu::ServeResult::Malformed;
  }
  const std::uint8_t saved[kCrcRoom] = {buf[len], buf[len + 1]};
  const std::size_t rtu_len = add_crc(buf + kPrefixBytes, len - kPrefixBytes);
  std::size_t reply = 0;
  const modbus_rtu::ServeResult r =
      map.serve(buf + kPrefixBytes, rtu_len, out + kPrefixBytes, cap - kPrefixBytes, reply, exception);
  buf[len] = saved[0];
  buf[len + 1] = saved[1];
  if (r != modbus_rtu::ServeResult::Reply || reply < 2)
  {
    return r == modbus_rtu::ServeResult::Reply ? modbus_rtu::ServeResult::Malformed : r;
  }
  const std::size_t body = reply - 2;
  put_be16(out, be16(buf));
  put_be16(out + 2, 0);
  put_be16(out + 4, static_cast<std::uint16_t>(body));
  out_len = kPrefixBytes + body;
  return r;
}

// a.b.c.d with each part 0-255, then the end or ':' and a port 1-65535.
bool parse_socket_address(const char *text, std::uint32_t &ip, std::uint16_t &port)
{
  if (text == nullptr)
  {
    return false;
  }
  constexpr unsigned kOctetDigits = 3;
  constexpr unsigned kPortDigits = 5;
  constexpr std::uint32_t kOctetMax = 255;
  constexpr std::uint32_t kPortMax = 65535;
  std::uint32_t addr = 0;
  const char *p = text;
  for (int part = 0; part < 4; ++part)
  {
    std::uint32_t v = 0;
    p = read_decimal(p, kOctetDigits, kOctetMax, v);
    if (p == nullptr || (part < 3 && *p != '.'))
    {
      return false;
    }
    addr = (addr << 8) | v;
    p += part < 3 ? 1 : 0;
  }
  std::uint32_t port_value = kDefaultPort;
  if (*p == ':')
  {
    p = read_decimal(p + 1, kPortDigits, kPortMax, port_value);
    if (p == nullptr || port_value == 0)
    {
      return false;
    }
  }
  if (*p != '\0')
  {
    return false;
  }
  ip = addr;
  port = static_cast<std::uint16_t>(port_value);
  return true;
}

// Free below the limit; at the limit an idle client connection makes room.
Room room_for_socket(std::uint8_t used, std::uint8_t max, bool idle_client)
{
  if (used < max)
  {
    return Room::Free;
  }
  return idle_client ? Room::CloseIdle : Room::Full;
}

// Accept decision: a free record and room_for_socket() not Full (R05-06).
bool accept_possible(bool record_free, std::uint8_t used, std::uint8_t max, bool idle_client)
{
  return record_free && room_for_socket(used, max, idle_client) != Room::Full;
}

// Linear search of the wanted port list.
bool port_listed(const std::uint16_t *ports, std::size_t n, std::uint16_t p)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    if (ports[i] == p)
    {
      return true;
    }
  }
  return false;
}

// Same port first, so a listener keeps its entry; otherwise the first unused entry.
std::int8_t listener_slot(const ListenerView *listeners, std::size_t n, std::uint16_t port)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    if (listeners[i].used && listeners[i].port == port)
    {
      return static_cast<std::int8_t>(i);
    }
  }
  for (std::size_t i = 0; i < n; ++i)
  {
    if (!listeners[i].used)
    {
      return static_cast<std::int8_t>(i);
    }
  }
  return -1;
}

// First idle client connection (the one a server accept may evict).
std::int8_t idle_slot(const ConnView *conns, std::size_t n)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    if (conns[i].present && conns[i].open && !conns[i].busy)
    {
      return static_cast<std::int8_t>(i);
    }
  }
  return -1;
}

// First free record.
std::int8_t free_slot(const bool *taken, std::size_t n)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    if (!taken[i])
    {
      return static_cast<std::int8_t>(i);
    }
  }
  return -1;
}

// Strictly above the budget: exactly `budget` ports all get a listener.
bool ports_over(std::size_t n, std::size_t budget)
{
  return n > budget;
}

} // namespace modbus_tcp

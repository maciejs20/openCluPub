#pragma once

// Modbus TCP framing (Modbus Messaging on TCP/IP Implementation Guide V1.0b) over the RTU code of this library: the
// MBAP header (transaction id, protocol 0, length, unit id), the request ADU of a master, the parse of its response
// and the serve of a request by a SlaveMap.  The PDU code is the RTU one: the ADU body (unit id + PDU) is the RTU frame
// without its CRC, so the conversions add or drop the CRC in place.  Also the IPv4 `ip[:port]` text of the GATE
// ModbusClient SocketAddress and the socket budget decision of openClu.  Pure logic, no hardware; no state, any
// thread.
//
// Invariants: an ADU is at most kMaxAdu bytes; buffers handed to parse_response() and serve() have kCrcRoom bytes
// past the ADU (the in-place CRC; the bytes there are restored).

#include <cstddef>
#include <cstdint>

#include "modbus_frame.h"
#include "modbus_slave.h"
#include "modbus_transaction.h"

namespace modbus_tcp
{

// Bytes of the MBAP header before the unit id: transaction id, protocol id, length.
constexpr std::size_t kPrefixBytes = 6;
// Largest ADU: MBAP header of 7 bytes (with the unit id) and a PDU of 253 bytes.
constexpr std::size_t kMaxAdu = 260;
// Room past an ADU for the CRC of the in-place conversion.
constexpr std::size_t kCrcRoom = 2;
// Buffer for one ADU with that room.
constexpr std::size_t kBufferBytes = kMaxAdu + kCrcRoom;
// Length field: unit id and function code at least, unit id and the largest PDU at most.
constexpr std::uint16_t kMinLength = 2;
constexpr std::uint16_t kMaxLength = 254;
// Port of a SocketAddress without one (M:5999-6001) and of the ModbusServer default (SRV:Port/1).
constexpr std::uint16_t kDefaultPort = 502;

// State of the bytes received so far on a connection.
enum class FrameState : std::uint8_t
{
  Incomplete = 0, // fewer bytes than the header announces
  Complete,       // the first adu_len bytes are one ADU
  Invalid,        // protocol id not 0 or a length outside kMinLength-kMaxLength: the stream cannot be cut
};

// Where the first ADU in `buf` (`len` bytes) ends; `adu_len` is set for Complete.
FrameState frame_state(const std::uint8_t *buf, std::size_t len, std::size_t &adu_len);

// Writes the request ADU of `r` with transaction id `tid` into `out`; any unit 0-255.  Its length, 0 when the
// request is invalid (function, quantity, address) or `cap` is below kBufferBytes.
std::size_t build_request(const modbus_rtu::Request &r, std::uint16_t tid, std::uint8_t *out, std::size_t cap);

// Parses the response ADU in `buf` (`len` bytes, exactly one ADU, kCrcRoom bytes of room after it) to request `r`
// with transaction id `tid`: None, Exception (out.raw_exception), Frame (another transaction id, protocol or unit id,
// or a PDU that does not decode), Length (the PDU length does not fit the function), Function (another function).
modbus_rtu::TxError parse_response(const modbus_rtu::Request &r, std::uint16_t tid, std::uint8_t *buf,
                                   std::size_t len, modbus_rtu::Response &out);

// Serves the request ADU in `buf` (`len` bytes, exactly one ADU, kCrcRoom bytes of room after it) with `map`: on
// Reply `out` (`cap` at least kBufferBytes) holds the response ADU (`out_len` bytes, same transaction id, protocol 0);
// Silent for a unit id no entry has and for unit 0 (the broadcast of the RTU map: writes applied, no reply, Z-538);
// Malformed for a PDU that does not fit its function.  `exception` as SlaveMap::serve.
modbus_rtu::ServeResult serve(modbus_rtu::SlaveMap &map, std::uint8_t *buf, std::size_t len, std::uint8_t *out,
                              std::size_t cap, std::size_t &out_len, std::uint8_t &exception);

// Parses a SocketAddress: four decimal parts 0-255 with dots, optionally `:port` 1-65535 (default kDefaultPort).
// `ip` in host order (first part in the top byte).  False for anything else (empty, a name, spaces, extra parts).
bool parse_socket_address(const char *text, std::uint32_t &ip, std::uint16_t &port);

// What a new socket of the Modbus TCP objects may do with `used` of `max` sockets in use.
enum class Room : std::uint8_t
{
  Free = 0,  // a socket is free
  CloseIdle, // all are used, an idle client connection is closed first
  Full,      // all are used and none can be closed: refused (counted)
};

// Room decision; `idle_client` is true when a client connection without a transaction in flight is open.
Room room_for_socket(std::uint8_t used, std::uint8_t max, bool idle_client);

// True when a server accept can succeed: a connection record is free (`record_free`) and room_for_socket() is not
// Full.  A listener goes into the wait set only then, so a client left in the backlog cannot wake select() in a
// loop (R05-06).
bool accept_possible(bool record_free, std::uint8_t used, std::uint8_t max, bool idle_client);

// What the pool decisions below need of a listener entry: in use and its port.
struct ListenerView
{
  bool used;
  std::uint16_t port;
};

// What the pool decisions below need of a client connection: record present, socket open, transaction in flight.
struct ConnView
{
  bool present;
  bool open;
  bool busy;
};

// True when port `p` is among the `n` ports at `ports`.
bool port_listed(const std::uint16_t *ports, std::size_t n, std::uint16_t p);

// Listener entry for `port`: the used entry with that port first, else the first unused one; -1 when neither exists.
std::int8_t listener_slot(const ListenerView *listeners, std::size_t n, std::uint16_t port);

// Index of the first present, open client connection without a transaction in flight, or -1 when there is none.
std::int8_t idle_slot(const ConnView *conns, std::size_t n);

// Index of the first entry not taken, or -1 when all `n` are taken.
std::int8_t free_slot(const bool *taken, std::size_t n);

// True when `n` wanted server ports exceed the socket `budget` (the ports past it are refused).
bool ports_over(std::size_t n, std::size_t budget);

} // namespace modbus_tcp

// Native tests of the Modbus TCP framing (lib/proto/modbus_rtu/src/modbus_tcp.h): MBAP header build and cut, the
// request ADU of every unit id (also 0 and 255, which RTU refuses), the response parse over the RTU PDU code
// (normal, exception, wrong transaction / unit / function, short PDU) with the bytes after the ADU restored, the
// serve of a request by a SlaveMap (reply, exception, unknown unit, unit 0), the SocketAddress text and the socket
// budget decision.
// Run: bash .claude/skills/openclu-coding/test.sh test_modbus_tcp

#include <unity.h>

#include <cstring>
#include <vector>

#include "modbus_frame.h"
#include "modbus_slave.h"
#include "modbus_tcp.h"

using namespace modbus_rtu;

namespace
{

// Buffer of kBufferBytes holding `v` followed by two guard bytes 0xAA, 0x55 (the in-place CRC room).
struct Adu
{
  uint8_t bytes[modbus_tcp::kBufferBytes] = {};
  std::size_t len = 0;

  // Copies `v` and writes the guards after it.
  explicit Adu(const std::vector<uint8_t> &v)
  {
    len = v.size();
    std::memcpy(bytes, v.data(), len);
    bytes[len] = 0xAA;
    bytes[len + 1] = 0x55;
  }

  // True when the guards are unchanged.
  bool guards_kept() const
  {
    return bytes[len] == 0xAA && bytes[len + 1] == 0x55;
  }
};

// Holding-register read of `count` registers at `address` for `unit`.
Request read_request(uint8_t unit, uint16_t address, uint16_t count)
{
  Request r;
  r.unit = unit;
  r.fc = Function::ReadHoldingRegisters;
  r.address = address;
  r.count = count;
  return r;
}

// Map of unit 255 with holding register 0x10 = 0x1234 and coil 3 = 1.
struct ServerFixture
{
  SlaveRegister entries[2];
  uint16_t queue[2] = {};
  SlaveMap map;
  uint8_t out[modbus_tcp::kBufferBytes] = {};
  std::size_t out_len = 0;
  uint8_t exception = 0;

  // Fills the two entries.
  ServerFixture()
  {
    entries[0].unit = 255;
    entries[0].type = RegisterType::HoldingRegisters;
    entries[0].address = 0x10;
    entries[0].regs[0] = 0x1234;
    entries[1].unit = 255;
    entries[1].type = RegisterType::Coils;
    entries[1].address = 3;
    entries[1].regs[0] = 1;
    map.init(entries, queue, 2);
  }

  // Serves `v`; the result.
  ServeResult serve(const std::vector<uint8_t> &v)
  {
    Adu a(v);
    const ServeResult r = modbus_tcp::serve(map, a.bytes, a.len, out, sizeof out, out_len, exception);
    TEST_ASSERT_TRUE(a.guards_kept());
    return r;
  }

  // The reply as a vector.
  std::vector<uint8_t> reply() const
  {
    return std::vector<uint8_t>(out, out + out_len);
  }
};

} // namespace

// Unity hooks: nothing to set up.
void setUp()
{
}

// Unity hooks: nothing to clean.
void tearDown()
{
}

// Request ADU: transaction id, protocol 0, length 6, unit, then the RTU PDU without CRC; unit 255 and unit 0 reads
// are framed (TCP), while the RTU builder refuses them; an invalid quantity and a small buffer give 0.
void test_build_request()
{
  uint8_t out[modbus_tcp::kBufferBytes] = {};
  std::size_t n = modbus_tcp::build_request(read_request(255, 0x6B, 3), 0x0102, out, sizeof out);
  const std::vector<uint8_t> want = {0x01, 0x02, 0, 0, 0, 6, 0xFF, 3, 0, 0x6B, 0, 3};
  TEST_ASSERT_TRUE(want == std::vector<uint8_t>(out, out + n));
  n = modbus_tcp::build_request(read_request(0, 1, 1), 7, out, sizeof out);
  TEST_ASSERT_EQUAL(12u, n);
  TEST_ASSERT_EQUAL(0, out[6]);
  uint8_t rtu[kMaxAdu] = {};
  TEST_ASSERT_EQUAL(0u, build_request(read_request(255, 0x6B, 3), rtu, sizeof rtu));
  TEST_ASSERT_EQUAL(0u, build_request(read_request(0, 1, 1), rtu, sizeof rtu));
  TEST_ASSERT_EQUAL(0u, modbus_tcp::build_request(read_request(1, 0, 126), 1, out, sizeof out));
  TEST_ASSERT_EQUAL(0u, modbus_tcp::build_request(read_request(1, 0, 1), 1, out, modbus_tcp::kBufferBytes - 1));
  // FC 16 with two registers: length 11 (unit, function, address, quantity, byte count, 4 data bytes).
  Request w;
  w.unit = 9;
  w.fc = Function::WriteMultipleRegisters;
  w.address = 1;
  w.count = 2;
  set_register(w, 0, 0x000A);
  set_register(w, 1, 0x0102);
  n = modbus_tcp::build_request(w, 0xFFFF, out, sizeof out);
  const std::vector<uint8_t> want16 = {0xFF, 0xFF, 0, 0, 0, 11, 9, 16, 0, 1, 0, 2, 4, 0, 0x0A, 1, 2};
  TEST_ASSERT_TRUE(want16 == std::vector<uint8_t>(out, out + n));
}

// Cutting the stream: fewer than 6 bytes or fewer than announced is Incomplete; protocol not 0 or a length of 1 or
// 255 is Invalid; length 2 and 254 are accepted; extra bytes after the ADU stay outside adu_len.
void test_frame_state()
{
  std::size_t adu = 99;
  const uint8_t five[] = {0, 1, 0, 0, 0};
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_tcp::FrameState::Incomplete),
                    static_cast<int>(modbus_tcp::frame_state(five, sizeof five, adu)));
  TEST_ASSERT_EQUAL(0u, adu);
  const uint8_t part[] = {0, 1, 0, 0, 0, 6, 1, 3};
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_tcp::FrameState::Incomplete),
                    static_cast<int>(modbus_tcp::frame_state(part, sizeof part, adu)));
  const uint8_t proto[] = {0, 1, 0, 1, 0, 2, 1, 3};
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_tcp::FrameState::Invalid),
                    static_cast<int>(modbus_tcp::frame_state(proto, sizeof proto, adu)));
  const uint8_t len1[] = {0, 1, 0, 0, 0, 1, 1};
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_tcp::FrameState::Invalid),
                    static_cast<int>(modbus_tcp::frame_state(len1, sizeof len1, adu)));
  const uint8_t len255[] = {0, 1, 0, 0, 0, 255};
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_tcp::FrameState::Invalid),
                    static_cast<int>(modbus_tcp::frame_state(len255, sizeof len255, adu)));
  const uint8_t two[] = {0, 1, 0, 0, 0, 2, 1, 3, 0xEE};
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_tcp::FrameState::Complete),
                    static_cast<int>(modbus_tcp::frame_state(two, sizeof two, adu)));
  TEST_ASSERT_EQUAL(8u, adu);
  uint8_t max[6 + 254] = {0, 1, 0, 0, 0, 254};
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_tcp::FrameState::Complete),
                    static_cast<int>(modbus_tcp::frame_state(max, sizeof max, adu)));
  TEST_ASSERT_EQUAL(260u, adu);
}

// Response parse: a read answer decodes through the RTU code; an exception keeps its raw code; another transaction
// id, protocol or unit is Frame; another function is Function; a byte count that does not fit is Length; the bytes
// after the ADU are restored in every case.
void test_parse_response()
{
  const Request r = read_request(255, 0x6B, 2);
  Response out;
  Adu ok({0x12, 0x34, 0, 0, 0, 7, 0xFF, 3, 4, 0, 1, 0, 2});
  TEST_ASSERT_EQUAL(static_cast<int>(TxError::None),
                    static_cast<int>(modbus_tcp::parse_response(r, 0x1234, ok.bytes, ok.len, out)));
  TEST_ASSERT_TRUE(ok.guards_kept());
  TEST_ASSERT_EQUAL(4, out.bytes);
  TEST_ASSERT_EQUAL_HEX16(0x0002, response_register(out, 1));
  TEST_ASSERT_EQUAL(static_cast<int>(TxError::Frame),
                    static_cast<int>(modbus_tcp::parse_response(r, 0x1235, ok.bytes, ok.len, out)));
  Adu unit({0x12, 0x34, 0, 0, 0, 7, 0x01, 3, 4, 0, 1, 0, 2});
  TEST_ASSERT_EQUAL(static_cast<int>(TxError::Frame),
                    static_cast<int>(modbus_tcp::parse_response(r, 0x1234, unit.bytes, unit.len, out)));
  Adu proto({0x12, 0x34, 0, 1, 0, 7, 0xFF, 3, 4, 0, 1, 0, 2});
  TEST_ASSERT_EQUAL(static_cast<int>(TxError::Frame),
                    static_cast<int>(modbus_tcp::parse_response(r, 0x1234, proto.bytes, proto.len, out)));
  Adu ex({0x12, 0x34, 0, 0, 0, 3, 0xFF, 0x83, 2});
  TEST_ASSERT_EQUAL(static_cast<int>(TxError::Exception),
                    static_cast<int>(modbus_tcp::parse_response(r, 0x1234, ex.bytes, ex.len, out)));
  TEST_ASSERT_EQUAL(2, out.raw_exception);
  TEST_ASSERT_TRUE(ex.guards_kept());
  Adu fn({0x12, 0x34, 0, 0, 0, 7, 0xFF, 4, 4, 0, 1, 0, 2});
  TEST_ASSERT_EQUAL(static_cast<int>(TxError::Function),
                    static_cast<int>(modbus_tcp::parse_response(r, 0x1234, fn.bytes, fn.len, out)));
  Adu shrt({0x12, 0x34, 0, 0, 0, 5, 0xFF, 3, 4, 0, 1});
  TEST_ASSERT_EQUAL(static_cast<int>(TxError::Length),
                    static_cast<int>(modbus_tcp::parse_response(r, 0x1234, shrt.bytes, shrt.len, out)));
  Adu count({0x12, 0x34, 0, 0, 0, 5, 0xFF, 3, 2, 0, 1});
  TEST_ASSERT_EQUAL(static_cast<int>(TxError::Length),
                    static_cast<int>(modbus_tcp::parse_response(r, 0x1234, count.bytes, count.len, out)));
}

// Serve: a read of unit 255 gets the reply with the request's transaction id; an unmapped address is exception 2;
// an unknown unit and a unit 0 read get no reply; a unit 0 write is applied without a reply; a write of unit 255
// is echoed and queued.
void test_serve()
{
  ServerFixture f;
  TEST_ASSERT_EQUAL(static_cast<int>(ServeResult::Reply),
                    static_cast<int>(f.serve({0xAB, 0xCD, 0, 0, 0, 6, 0xFF, 3, 0, 0x10, 0, 1})));
  const std::vector<uint8_t> want = {0xAB, 0xCD, 0, 0, 0, 5, 0xFF, 3, 2, 0x12, 0x34};
  TEST_ASSERT_TRUE(want == f.reply());
  f.serve({0, 9, 0, 0, 0, 6, 0xFF, 3, 0, 0x11, 0, 1});
  const std::vector<uint8_t> ex = {0, 9, 0, 0, 0, 3, 0xFF, 0x83, 2};
  TEST_ASSERT_TRUE(ex == f.reply());
  TEST_ASSERT_EQUAL(2, f.exception);
  TEST_ASSERT_EQUAL(static_cast<int>(ServeResult::Foreign),
                    static_cast<int>(f.serve({0, 1, 0, 0, 0, 6, 0x01, 3, 0, 0x10, 0, 1})));
  TEST_ASSERT_EQUAL(0u, f.out_len);
  TEST_ASSERT_EQUAL(static_cast<int>(ServeResult::Silent),
                    static_cast<int>(f.serve({0, 1, 0, 0, 0, 6, 0x00, 3, 0, 0x10, 0, 1})));
  TEST_ASSERT_EQUAL(static_cast<int>(ServeResult::Silent),
                    static_cast<int>(f.serve({0, 2, 0, 0, 0, 6, 0x00, 6, 0, 0x10, 0x00, 0x07})));
  TEST_ASSERT_EQUAL_HEX16(0x0007, f.entries[0].regs[0]);
  TEST_ASSERT_EQUAL(static_cast<int>(ServeResult::Reply),
                    static_cast<int>(f.serve({0, 3, 0, 0, 0, 6, 0xFF, 6, 0, 0x10, 0x00, 0x08})));
  const std::vector<uint8_t> echo = {0, 3, 0, 0, 0, 6, 0xFF, 6, 0, 0x10, 0x00, 0x08};
  TEST_ASSERT_TRUE(echo == f.reply());
  uint16_t idx = 9;
  uint16_t regs[4] = {};
  TEST_ASSERT_TRUE(f.map.take(idx, regs));
  TEST_ASSERT_EQUAL(0, idx);
  TEST_ASSERT_EQUAL_HEX16(0x0008, regs[0]);
  // A header that does not match the bytes is malformed.
  TEST_ASSERT_EQUAL(static_cast<int>(ServeResult::Malformed),
                    static_cast<int>(f.serve({0, 4, 0, 0, 0, 7, 0xFF, 3, 0, 0x10, 0, 1})));
}

// SocketAddress: four parts 0-255 and an optional port 1-65535 (502 without one); everything else is refused.
void test_socket_address()
{
  uint32_t ip = 0;
  uint16_t port = 0;
  TEST_ASSERT_TRUE(modbus_tcp::parse_socket_address("192.168.1.10", ip, port));
  TEST_ASSERT_EQUAL_HEX32(0xC0A8010A, ip);
  TEST_ASSERT_EQUAL(502, port);
  TEST_ASSERT_TRUE(modbus_tcp::parse_socket_address("10.0.0.255:1502", ip, port));
  TEST_ASSERT_EQUAL_HEX32(0x0A0000FF, ip);
  TEST_ASSERT_EQUAL(1502, port);
  TEST_ASSERT_TRUE(modbus_tcp::parse_socket_address("0.0.0.0:65535", ip, port));
  TEST_ASSERT_EQUAL(65535, port);
  TEST_ASSERT_TRUE(modbus_tcp::parse_socket_address("1.2.3.4:1", ip, port));
  TEST_ASSERT_EQUAL(1, port);
  const char *bad[] = {"",         "1.2.3",       "1.2.3.4.5",   "1.2.3.256",  "1.2.3.4:0",  "1.2.3.4:65536",
                       "1.2.3.4:", " 1.2.3.4",    "1.2.3.4 ",    "1234.1.1.1", "a.b.c.d",    "host:502",
                       "1..3.4",   "1.2.3.4:123456"};
  for (const char *text : bad)
  {
    TEST_ASSERT_FALSE_MESSAGE(modbus_tcp::parse_socket_address(text, ip, port), text);
  }
  TEST_ASSERT_FALSE(modbus_tcp::parse_socket_address(nullptr, ip, port));
}

// Budget: below the limit Free; at the limit an idle client connection is closed, otherwise the socket is refused.
void test_room_for_socket()
{
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_tcp::Room::Free),
                    static_cast<int>(modbus_tcp::room_for_socket(3, 4, false)));
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_tcp::Room::CloseIdle),
                    static_cast<int>(modbus_tcp::room_for_socket(4, 4, true)));
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_tcp::Room::Full),
                    static_cast<int>(modbus_tcp::room_for_socket(4, 4, false)));
  TEST_ASSERT_EQUAL(static_cast<int>(modbus_tcp::Room::Full),
                    static_cast<int>(modbus_tcp::room_for_socket(5, 4, false)));
}

// Accept: never without a free record; with one, below the limit always, at the limit only with an idle client.
void test_accept_possible()
{
  TEST_ASSERT_FALSE(modbus_tcp::accept_possible(false, 0, 4, true));
  TEST_ASSERT_FALSE(modbus_tcp::accept_possible(false, 3, 4, false));
  TEST_ASSERT_TRUE(modbus_tcp::accept_possible(true, 3, 4, false));
  TEST_ASSERT_TRUE(modbus_tcp::accept_possible(true, 3, 4, true));
  TEST_ASSERT_FALSE(modbus_tcp::accept_possible(true, 4, 4, false));
  TEST_ASSERT_TRUE(modbus_tcp::accept_possible(true, 4, 4, true));
  TEST_ASSERT_FALSE(modbus_tcp::accept_possible(true, 5, 4, false));
}

// A budget of zero sockets refuses every accept unless an idle client can be closed.
void test_accept_possible_max_zero()
{
  TEST_ASSERT_FALSE(modbus_tcp::accept_possible(true, 0, 0, false));
  TEST_ASSERT_TRUE(modbus_tcp::accept_possible(true, 0, 0, true));
}

// port_listed: a listed port is found, an absent one (and an empty list) is not.
void test_port_listed_found_and_absent()
{
  const std::uint16_t ports[] = {502, 503};
  TEST_ASSERT_TRUE(modbus_tcp::port_listed(ports, 2, 503));
  TEST_ASSERT_FALSE(modbus_tcp::port_listed(ports, 2, 504));
  TEST_ASSERT_FALSE(modbus_tcp::port_listed(ports, 0, 502));
}

// listener_slot: the used entry with the same port wins over an earlier unused one.
void test_listener_slot_prefers_same_port()
{
  const modbus_tcp::ListenerView l[] = {{false, 0}, {true, 502}, {true, 503}};
  TEST_ASSERT_EQUAL_INT8(2, modbus_tcp::listener_slot(l, 3, 503));
}

// listener_slot: without that port, the first unused entry.
void test_listener_slot_first_free()
{
  const modbus_tcp::ListenerView l[] = {{true, 502}, {false, 0}, {false, 0}};
  TEST_ASSERT_EQUAL_INT8(1, modbus_tcp::listener_slot(l, 3, 600));
}

// listener_slot: all used by other ports gives -1.
void test_listener_slot_none()
{
  const modbus_tcp::ListenerView l[] = {{true, 502}, {true, 503}};
  TEST_ASSERT_EQUAL_INT8(-1, modbus_tcp::listener_slot(l, 2, 600));
}

// idle_slot: absent, closed and busy connections are skipped.
void test_idle_slot_skips_busy_and_closed()
{
  const modbus_tcp::ConnView c[] = {
      {false, false, false}, {true, false, false}, {true, true, true}, {true, true, false}};
  TEST_ASSERT_EQUAL_INT8(3, modbus_tcp::idle_slot(c, 4));
}

// idle_slot: no idle connection gives -1.
void test_idle_slot_none()
{
  const modbus_tcp::ConnView c[] = {{true, true, true}, {false, false, false}};
  TEST_ASSERT_EQUAL_INT8(-1, modbus_tcp::idle_slot(c, 2));
}

// free_slot: the first free entry; -1 when all are taken.
void test_free_slot_first_and_none()
{
  const bool some[] = {true, false, false};
  const bool all[] = {true, true};
  TEST_ASSERT_EQUAL_INT8(1, modbus_tcp::free_slot(some, 3));
  TEST_ASSERT_EQUAL_INT8(-1, modbus_tcp::free_slot(all, 2));
}

// ports_over: at the budget not over, one above over.
void test_ports_over_at_and_above_budget()
{
  TEST_ASSERT_FALSE(modbus_tcp::ports_over(3, 4));
  TEST_ASSERT_FALSE(modbus_tcp::ports_over(4, 4));
  TEST_ASSERT_TRUE(modbus_tcp::ports_over(5, 4));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_build_request);
  RUN_TEST(test_frame_state);
  RUN_TEST(test_parse_response);
  RUN_TEST(test_serve);
  RUN_TEST(test_socket_address);
  RUN_TEST(test_room_for_socket);
  RUN_TEST(test_accept_possible);
  RUN_TEST(test_accept_possible_max_zero);
  RUN_TEST(test_port_listed_found_and_absent);
  RUN_TEST(test_listener_slot_prefers_same_port);
  RUN_TEST(test_listener_slot_first_free);
  RUN_TEST(test_listener_slot_none);
  RUN_TEST(test_idle_slot_skips_busy_and_closed);
  RUN_TEST(test_idle_slot_none);
  RUN_TEST(test_free_slot_first_and_none);
  RUN_TEST(test_ports_over_at_and_above_budget);
  return UNITY_END();
}

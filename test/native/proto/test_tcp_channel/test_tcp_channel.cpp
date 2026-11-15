// Tests of the pure decisions of the Grenton TCP frame channel 2001 and the QoS link (lib/proto/grenton_proto
// tcp_channel.h): CLU port and time facts, read size and the 16-bit frame length, the client slot table, the shared
// connection budget, which frames are held, req_diagnostic_pack per connection kind, the lost 0.0.0.0 destination,
// the remote-call path with its UDP fallback, the QoS connect steps and peer order, and the sockets the loop waits on
// (Z-217).
// Run: bash .claude/skills/openclu-coding/test.sh test_tcp_channel

#include <unity.h>

#include <cstdint>

#include "tcp_channel.h"

using namespace grenton::proto::tcp;

// Unity hooks: nothing to set up.
void setUp()
{
}

// Unity hooks: nothing to tear down.
void tearDown()
{
}

// Ports and times of the CLU TCP task and tcp_conn_handler.
void test_facts()
{
  TEST_ASSERT_EQUAL_UINT16(2001, kFramePort);
  TEST_ASSERT_EQUAL_UINT16(2017, kQosLocalPort);
  TEST_ASSERT_EQUAL_UINT32(1000, kQosConnectMs);
  TEST_ASSERT_EQUAL_INT(60, kQosKeepIdleS);
  TEST_ASSERT_EQUAL_UINT32(65536, kRecvMax);
}

// One read takes what waits, at most 64 KiB: below, at and above the limit.
void test_read_size()
{
  TEST_ASSERT_EQUAL_UINT32(0, read_size(0));
  TEST_ASSERT_EQUAL_UINT32(1, read_size(1));
  TEST_ASSERT_EQUAL_UINT32(65535, read_size(65535));
  TEST_ASSERT_EQUAL_UINT32(65536, read_size(65536));
  TEST_ASSERT_EQUAL_UINT32(65536, read_size(65537));
}

// The board frame limit: a read below and at the limit fits, one byte above does not (2 KB board, 64 KiB board).
void test_frame_fits_board_limit()
{
  TEST_ASSERT_TRUE(frame_fits(2047, 2048));
  TEST_ASSERT_TRUE(frame_fits(2048, 2048));
  TEST_ASSERT_FALSE(frame_fits(2049, 2048));
  TEST_ASSERT_TRUE(frame_fits(0, 2048));
  TEST_ASSERT_TRUE(frame_fits(read_size(70000), 65536));
}

// The CLU passes `len & 0xffff`: 65535 stays, 65536 becomes 0 (an empty frame, dropped).
void test_frame_length()
{
  TEST_ASSERT_EQUAL_UINT32(0, frame_length(0));
  TEST_ASSERT_EQUAL_UINT32(48, frame_length(48));
  TEST_ASSERT_EQUAL_UINT32(65535, frame_length(65535));
  TEST_ASSERT_EQUAL_UINT32(0, frame_length(65536));
}

// The first free slot is taken; a full table accepts nothing; an empty table has no slot.
void test_free_slot()
{
  bool used[2] = {false, false};
  TEST_ASSERT_EQUAL_INT(0, free_slot(used));
  used[0] = true;
  TEST_ASSERT_EQUAL_INT(1, free_slot(used));
  used[1] = true;
  TEST_ASSERT_EQUAL_INT(-1, free_slot(used));
  used[0] = false;
  TEST_ASSERT_EQUAL_INT(0, free_slot(used));
  TEST_ASSERT_EQUAL_INT(-1, free_slot(std::span<const bool>()));
}

// Clients and the QoS link share the connections: below, at and above the maximum of 2.
void test_connection_free()
{
  TEST_ASSERT_TRUE(connection_free(0, false, 2));
  TEST_ASSERT_TRUE(connection_free(1, false, 2));
  TEST_ASSERT_TRUE(connection_free(0, true, 2));
  TEST_ASSERT_FALSE(connection_free(1, true, 2));
  TEST_ASSERT_FALSE(connection_free(2, false, 2));
  TEST_ASSERT_FALSE(connection_free(2, true, 2));
  TEST_ASSERT_FALSE(connection_free(0, false, 0));
}

// TCP frames wait only during the req_set_clu_ip bind (Z-216), not during the resp_refresh_config delay.
void test_frames_held()
{
  TEST_ASSERT_TRUE(frames_held(true));
  TEST_ASSERT_FALSE(frames_held(false));
}

// req_diagnostic_pack is answered only on an accepted TCP connection.
void test_diagnostic_pack_per_connection()
{
  TEST_ASSERT_TRUE(answers_diagnostic_pack(Conn::TcpIn));
  TEST_ASSERT_FALSE(answers_diagnostic_pack(Conn::Udp));
  TEST_ASSERT_FALSE(answers_diagnostic_pack(Conn::TcpOut));
  TEST_ASSERT_EQUAL_UINT8(1, static_cast<std::uint8_t>(Conn::Udp));
  TEST_ASSERT_EQUAL_UINT8(3, static_cast<std::uint8_t>(Conn::TcpIn));
  TEST_ASSERT_EQUAL_UINT8(4, static_cast<std::uint8_t>(Conn::TcpOut));
}

// Only 0.0.0.0 is a lost UDP destination.
void test_udp_destination_lost()
{
  TEST_ASSERT_TRUE(udp_destination_lost(0));
  TEST_ASSERT_FALSE(udp_destination_lost(0x0A4D0C64u));
  TEST_ASSERT_FALSE(udp_destination_lost(0xFFFFFFFFu));
}

// QoS at call time x link state: TCP only with QoS on and the link connected.
void test_remote_path()
{
  TEST_ASSERT_EQUAL(RemotePath::Udp, remote_path(0, false));
  TEST_ASSERT_EQUAL(RemotePath::Udp, remote_path(0, true));
  TEST_ASSERT_EQUAL(RemotePath::Udp, remote_path(1, false));
  TEST_ASSERT_EQUAL(RemotePath::Tcp, remote_path(1, true));
}

// A negative send() result without "would block" is a broken connection; with a pending tail it is never sent.
void test_classify_send_error_is_broken()
{
  TEST_ASSERT_EQUAL(SendResult::Broken, classify_send(-1, 48, false, false));
  TEST_ASSERT_EQUAL(SendResult::Refused, classify_send(-1, 48, true, false));
}

// A refused send (would block, 0 bytes, or an earlier frame still pending) drops the frame or falls back to UDP; a
// short send keeps a tail; a whole send is done.
void test_classify_send()
{
  TEST_ASSERT_EQUAL(SendResult::Refused, classify_send(-1, 48, false, true));
  TEST_ASSERT_EQUAL(SendResult::Refused, classify_send(0, 48, false, false));
  TEST_ASSERT_EQUAL(SendResult::Partial, classify_send(1, 48, false, false));
  TEST_ASSERT_EQUAL(SendResult::Partial, classify_send(47, 48, false, false));
  TEST_ASSERT_EQUAL(SendResult::Whole, classify_send(48, 48, false, false));
  TEST_ASSERT_EQUAL(SendResult::Refused, classify_send(48, 48, true, false));
}

// Connect steps: done -> connected (also after the limit), failed -> abort, pending -> wait until 1000 ms, then abort;
// the clock may wrap.
void test_qos_connect_step()
{
  TEST_ASSERT_EQUAL(QosStep::Connected, qos_connect_step(ConnectPoll::Done, 100, 100));
  TEST_ASSERT_EQUAL(QosStep::Connected, qos_connect_step(ConnectPoll::Done, 5000, 100));
  TEST_ASSERT_EQUAL(QosStep::Abort, qos_connect_step(ConnectPoll::Failed, 100, 100));
  TEST_ASSERT_EQUAL(QosStep::Wait, qos_connect_step(ConnectPoll::Pending, 100, 100));
  TEST_ASSERT_EQUAL(QosStep::Wait, qos_connect_step(ConnectPoll::Pending, 1099, 100));
  TEST_ASSERT_EQUAL(QosStep::Abort, qos_connect_step(ConnectPoll::Pending, 1100, 100));
  TEST_ASSERT_EQUAL(QosStep::Wait, qos_connect_step(ConnectPoll::Pending, 500, 0xFFFFFF00u));
  TEST_ASSERT_EQUAL(QosStep::Abort, qos_connect_step(ConnectPoll::Pending, 744, 0xFFFFFF00u));
}

// The next attempt goes to the following peer in creation order and wraps; a stale index starts again at 0.
void test_next_qos_peer()
{
  TEST_ASSERT_EQUAL_UINT32(0, next_qos_peer(0, 1));
  TEST_ASSERT_EQUAL_UINT32(1, next_qos_peer(0, 3));
  TEST_ASSERT_EQUAL_UINT32(2, next_qos_peer(1, 3));
  TEST_ASSERT_EQUAL_UINT32(0, next_qos_peer(2, 3));
  TEST_ASSERT_EQUAL_UINT32(0, next_qos_peer(7, 3));
  TEST_ASSERT_EQUAL_UINT32(0, next_qos_peer(0, 0));
}

// Held frames keep their sockets out of the wait; the listener only with a free slot.
void test_wait_set()
{
  WaitSet set = wait_set(false, false, true);
  TEST_ASSERT_TRUE(set.udp);
  TEST_ASSERT_TRUE(set.listener);
  TEST_ASSERT_TRUE(set.connections);
  set = wait_set(true, false, false);
  TEST_ASSERT_FALSE(set.udp);
  TEST_ASSERT_FALSE(set.listener);
  TEST_ASSERT_TRUE(set.connections);
  set = wait_set(true, true, true);
  TEST_ASSERT_FALSE(set.udp);
  TEST_ASSERT_TRUE(set.listener);
  TEST_ASSERT_FALSE(set.connections);
}

// The loop waits on its sockets unless data was left after the read budget.
void test_sleep_on_sockets()
{
  TEST_ASSERT_TRUE(sleep_on_sockets(false));
  TEST_ASSERT_FALSE(sleep_on_sockets(true));
}

// Runs every test of the TCP channel decisions.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_facts);
  RUN_TEST(test_read_size);
  RUN_TEST(test_frame_length);
  RUN_TEST(test_frame_fits_board_limit);
  RUN_TEST(test_free_slot);
  RUN_TEST(test_connection_free);
  RUN_TEST(test_frames_held);
  RUN_TEST(test_diagnostic_pack_per_connection);
  RUN_TEST(test_udp_destination_lost);
  RUN_TEST(test_remote_path);
  RUN_TEST(test_classify_send);
  RUN_TEST(test_classify_send_error_is_broken);
  RUN_TEST(test_qos_connect_step);
  RUN_TEST(test_next_qos_peer);
  RUN_TEST(test_wait_set);
  RUN_TEST(test_sleep_on_sockets);
  return UNITY_END();
}

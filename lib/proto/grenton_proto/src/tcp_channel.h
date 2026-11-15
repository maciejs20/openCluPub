#pragma once

// Pure decisions of the Grenton TCP frame channel on port 2001 and of the outgoing QoS link, like the TCP task of
// CLU 5.15.24 (listener 2001, one recv of up to 64 KiB = one frame, answers on the same socket) and its
// tcp_conn_handler / tcp_send_req (QoS: an outgoing connection from port 2017 to port 2001 of another CLU, a remote
// call goes over it when QoS is on and it is connected, otherwise by UDP).  Firmware (src/grenton/proto/tcp/) reads
// its socket state, calls these functions and does the socket calls itself.  No hardware, no logging, no state;
// any thread.

#include <cstddef>
#include <cstdint>
#include <span>

namespace grenton::proto::tcp
{

// Listener port of the CLU TCP task (connect target 0x7d1 of tcp_conn_handler, 5.15.24 N:145658).
constexpr std::uint16_t kFramePort = 2001;
// Local port of the outgoing QoS connection: bind(0.0.0.0:2017) in tcp_conn_handler (0x7e1, N:145658).  A second
// connection cannot bind the same port, so at most one outgoing link exists at a time.
constexpr std::uint16_t kQosLocalPort = 2017;
// Connect time limit of tcp_conn_handler (socket option 1 = 1000 ms, N:145658).
constexpr std::uint32_t kQosConnectMs = 1000;
// Keepalive idle time of the QoS link: the CLU sets the RTCS keepalive option to 1, read as minutes (hypothesis,
// operator 2026-10-14 N6); probe interval and count stay the lwIP defaults.
constexpr int kQosKeepIdleS = 60;
// recv() size of the CLU TCP task (64 KiB); the length goes on as 16 bits (`len & 0xffff`).
constexpr std::size_t kRecvMax = 65536;

// Connection kind of a frame like CLU connection_def.conn_type (useful-source.c:11389-11409): 1 UDP, 3 accepted TCP
// connection, 4 outgoing TCP connection (QoS).
enum class Conn : std::uint8_t
{
  Udp = 1,
  TcpIn = 3,
  TcpOut = 4,
};

// Bytes one read takes: what waits on the socket, at most kRecvMax.
std::size_t read_size(std::size_t available);

// True when a read of `n` bytes fits the board's frame limit `limit` (bytes; at most kRecvMax): its block is taken.
// False: the panel reads the bytes and drops the frame (counted), so a board without PSRAM never takes a block for a
// frame above its limit.
bool frame_fits(std::size_t n, std::size_t limit);

// Frame length the CLU passes on for `received` bytes: the low 16 bits, so a read of exactly kRecvMax bytes gives 0
// (an empty frame, dropped).
std::size_t frame_length(std::size_t received);

// Index of the first free entry of `used`; -1 when every entry is taken.
int free_slot(std::span<const bool> used);

// True when one more TCP connection may be opened: `incoming` accepted clients and the QoS link (when it exists)
// share the panel's `max` connections of the channel (operator 2026-10-14 N3: listener + 2 connections).
bool connection_free(std::uint8_t incoming, bool qos_link, std::uint8_t max);

// True when the TCP frames wait in their sockets: while a req_set_clu_ip waits for its bind (I-entry of 0.2.25,
// operator 2026-10-14 N7 v; the UDP frames wait then too).  A delayed resp_refresh_config does not hold them: on the
// CLU only its UDP task sleeps.
bool frames_held(bool set_clu_ip_bind_wait);

// True when req_diagnostic_pack is answered on a connection of this kind: only on an accepted TCP connection
// (diagnosticPackReq answers conn type 3 only, N:157262).
bool answers_diagnostic_pack(Conn conn);

// True when a UDP frame to `ip` (host order) is lost instead of sent: the address 0.0.0.0 that a TCP frame leaves as
// its sender (discovery, refresh_modules, set_clu_ip targets, clientRegister of a TCP req:, resp_reset).
bool udp_destination_lost(std::uint32_t ip);

// Path of a remote call (UDPs_SendReq): TCP when the current QoS is on and the link to that CLU is connected,
// otherwise UDP (tcp_send_req returns 4 without an entry and 1 without a socket; both go by UDP).
enum class RemotePath : std::uint8_t
{
  Udp,
  Tcp,
};

// Returns the path for the current QoS value and the state of the link to the destination.
RemotePath remote_path(std::uint8_t qos, bool link_connected);

// Result of one non-blocking send of a whole frame.
enum class SendResult : std::uint8_t
{
  Whole,   // every byte taken by the socket
  Partial, // a part taken: the rest has to follow before anything else on that connection
  Refused, // nothing taken (full buffer): the frame is dropped (incoming) or goes by UDP (QoS)
  Broken,  // send() failed with an error other than "would block": the connection has to be closed
};

// Classifies the return value `sent` of send() for a frame of `len` bytes; `tail_pending` (an earlier frame is not
// sent whole yet) refuses the new frame without a send; `would_block` (errno EAGAIN/EWOULDBLOCK after a negative
// `sent`) tells a full buffer (Refused) from a broken connection (Broken).
SendResult classify_send(long sent, std::size_t len, bool tail_pending, bool would_block);

// State of a non-blocking connect() of the QoS link, read once per loop pass.
enum class ConnectPoll : std::uint8_t
{
  Pending,
  Done,
  Failed,
};

// What the QoS link does after a poll.
enum class QosStep : std::uint8_t
{
  Wait,      // still connecting within kQosConnectMs
  Connected, // the link is up
  Abort,     // failed or over the time limit: close; the next loop pass tries again
};

// Returns the step for `poll` of a connect started at `started` (wrap-safe ms clock).
QosStep qos_connect_step(ConnectPoll poll, std::uint32_t now, std::uint32_t started);

// Peer the next link attempt goes to: the one after `last` in creation order (wrapping), so every QoS peer gets its
// turn when the link of the others fails; 0 for the first attempt (`last` past the end).  `count` > 0.
std::size_t next_qos_peer(std::size_t last, std::size_t count);

// Sockets the grenton loop waits on while it sleeps (Z-217): the Grenton UDP socket unless its frames are held, the
// TCP listener only while a client slot is free (a waiting connection would wake the loop at once otherwise), the
// TCP connections unless their frames are held.  The TFTP socket is always waited on.
struct WaitSet
{
  bool udp = false;
  bool listener = false;
  bool connections = false;
};

// Returns the wait set for the hold states and the free client slot.
WaitSet wait_set(bool udp_held, bool tcp_held, bool slot_free);

// True when the loop sleeps waiting on its sockets; false when a socket still had data after its read budget (the
// loop then sleeps its plain delay, so the idle task gets time, Z-156).
bool sleep_on_sockets(bool more_waiting);

} // namespace grenton::proto::tcp

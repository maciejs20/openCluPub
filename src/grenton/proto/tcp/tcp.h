#pragma once

// TCP frame channel of the grenton module like the TCP task of CLU 5.15.24: the listener on port 2001 with its client
// slots (listener.cpp) and the outgoing QoS link to another CLU (qos_link.cpp), both on non-blocking lwIP sockets;
// reading one frame per readable connection and sending without blocking are shared (tcp_io.cpp).  A frame read
// here goes to handle_frame() like a UDP datagram, with the route TcpIn (slot) or TcpOut.  Internal to
// src/grenton/; the decisions are in lib/proto/grenton_proto/tcp_channel.h.
//
// Threads: grenton task only (the module state is touched by that task alone, no lock).  Memory: the state of a
// connection is taken from PSRAM when it is accepted or opened and freed when it closes; the buffers of a frame only
// while that frame is handled; the slot table is cfg::kGrentonTcpConnMax pointers (30 x 4 B on the PSRAM boards).
// Socket budget (cfg::kSocketPlan, Z-877; operator 2026-10-14 N3, docs/odstepstwa.md I-21): listener +
// cfg::kGrentonTcpConnMax connections (30 like the CLU on the PSRAM boards, 2 on the KC868-A8), incoming clients and
// the QoS link together.
// Invariant: a handler may close every connection (req_reset), so after handle_frame() the readers never touch the
// connection they read from.

#include <cstddef>
#include <cstdint>

#include <sys/select.h>

namespace grenton::internal::tcp
{

// Opens the listener on port 2001 (no options, backlog 0 like the CLU); false when a socket call failed.  Like the
// CLU the listener then stays closed until the next start (operator 2026-10-14 N7 vi).  Grenton task, at start.
bool open_listener();

// Accepts waiting clients while a connection is free and reads one frame from every readable client; with `held`
// (req_set_clu_ip bind) the frames wait in their sockets.  Unsent tails of earlier answers are flushed first.
// Grenton task, every loop pass.
void step_incoming(bool held);

// Keeps the QoS link: opens it to the next QoS peer when none exists and a connection is free, follows a running
// connect (1000 ms), drops a link whose peer left the list, and reads one frame from it unless `held`.  Grenton
// task, every loop pass.
void step_qos(bool held, std::uint32_t now);

// Sends a sealed answer to the client of `slot` without blocking; false (counted on the dashboard) when the slot is
// empty or the client cannot take the frame now.  Grenton task.
bool send_incoming(std::int8_t slot, const std::uint8_t *data, std::size_t len);

// Sends a sealed remote call to `ip` (host order) over the QoS link when the current QoS allows it and the link to
// that CLU is connected; false when the call has to go by UDP.  Grenton task.
bool send_qos(std::uint32_t ip, std::uint8_t qos, const std::uint8_t *data, std::size_t len);

// Closes every TCP connection (incoming clients and the QoS link) like the reboot of the CLU after req_reset.  The
// listener stays open.  Grenton task.
void close_all();

// Closes the QoS link (script reload: the peer list is rebuilt by the new script).  Grenton task.
void close_qos();

// Adds the sockets the loop may sleep on to `set` (raising `max_fd`): the listener while a connection is free and,
// unless `held`, the connections.  Grenton task.
void add_wait_fds(fd_set &set, int &max_fd, bool held);

// Dashboard figures: listener open, connected clients, QoS link up, frames or answers dropped since start.
bool listening();
std::uint8_t clients();
bool qos_connected();
std::uint32_t dropped();

} // namespace grenton::internal::tcp

#pragma once

// Connection state and the byte moves shared by the TCP listener (listener.cpp) and the QoS link (qos_link.cpp):
// taking and freeing the state of one connection, reading one frame from a readable socket into buffers taken for
// that frame and handing it to handle_frame(), sending a whole frame without blocking (a part the socket did not take
// waits as a tail and is sent before anything else), and the drop counter of the dashboard.  Internal to
// src/grenton/proto/tcp/.  Grenton task only; no lock.

#include <cstddef>
#include <cstdint>

#include "grenton/internal/runtime.h"

namespace grenton::internal::tcp
{

// One TCP connection: its socket and the unsent rest of an earlier frame (PSRAM block of `tail_len` bytes, sent
// from `tail_pos`; nullptr when nothing waits).
struct Conn
{
  int fd = -1;
  std::uint8_t *tail = nullptr;
  std::size_t tail_len = 0;
  std::size_t tail_pos = 0;
};

// Result of one read of a connection.
enum class ReadResult : std::uint8_t
{
  Idle,   // nothing waited
  Frame,  // one frame was read (handled or dropped)
  Closed, // the peer closed the connection or the socket failed: the caller closes it
};

// Result of a send of a whole frame.
enum class Sent : std::uint8_t
{
  Whole,   // all bytes taken, or the rest kept as the tail
  Refused, // nothing taken (full buffer, error or a tail still waiting): the frame is not sent
  Broken,  // a part was taken but the rest could not be kept: the stream is cut, the caller closes the connection
};

// Takes the state of a connection for socket `fd` (PSRAM first); nullptr without memory (the caller closes `fd`).
Conn *open_conn(int fd);

// Closes the socket of `conn`, frees its tail and its state, and sets `conn` to nullptr; nothing for nullptr.
void close_conn(Conn *&conn);

// Switches `fd` to non-blocking mode; false when fcntl refuses.
bool set_non_blocking(int fd);

// Reads what waits on `fd` (at most 64 KiB, one recv like the CLU) as one frame and hands it to handle_frame() with
// `route`; the frame buffers live only for that call.  A frame of length 0 (a read of exactly 64 KiB, `len & 0xffff`)
// is dropped; a frame above the board limit (cfg::kGrentonTcpFrameMaxBytes) or without memory for its buffers is read
// and dropped (counted).  The caller must not use the
// connection after a Frame result: the handler may have closed it.
ReadResult read_frame(int fd, const Route &route);

// Sends the waiting tail of `conn`; false when the socket failed (the caller closes the connection).
bool flush_tail(Conn &conn);

// Sends `len` bytes of `data` on `conn` without blocking (see Sent).
Sent send_whole(Conn &conn, const std::uint8_t *data, std::size_t len);

// True while the QoS link has a socket (connecting or connected): it takes one connection of the budget
// (qos_link.cpp).
bool qos_open();

// Socket of the connected QoS link for the loop wait, -1 without one (qos_link.cpp).
int qos_wait_fd();

// Counts one frame or answer dropped by the TCP channel; the first of a burst is logged with `what`.
void count_dropped(const char *what);

// Frames and answers dropped since start.
std::uint32_t dropped_total();

} // namespace grenton::internal::tcp

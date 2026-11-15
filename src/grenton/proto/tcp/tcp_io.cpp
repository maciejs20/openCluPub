// Connection state, frame read and non-blocking send of the TCP channel (see tcp_io.h).  Grenton task only.

#include "grenton/proto/tcp/tcp_io.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <lwip/sockets.h>
#include <new>
#include <unistd.h>

#include "client_source.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "grenton_frames.h"
#include "tcp_channel.h"

namespace grenton::internal::tcp
{
namespace
{
constexpr const char *kTag = "clu";
// Bytes read per call when a frame without memory is thrown away.
constexpr std::size_t kDiscardChunk = 128;

// Frames and answers dropped since start; the log flag keeps one line per burst (cleared by the next frame that
// goes through).  Grenton task only.
std::uint32_t s_dropped = 0;
bool s_drop_logged = false;

// Ends a burst of drops: the next drop is logged again.
void note_ok()
{
  s_drop_logged = false;
}

// True when the peer closed `fd` (recv of a peeked byte gives 0) or the socket failed; false while it is only idle.
bool peer_closed(int fd)
{
  std::uint8_t byte = 0;
  const ssize_t n = recv(fd, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
  if (n > 0)
  {
    return false;
  }
  return n == 0 || (errno != EWOULDBLOCK && errno != EAGAIN);
}

// Reads and throws away `n` bytes waiting on `fd` (a frame without memory for its buffers); false when the socket
// closed or failed meanwhile.
bool discard(int fd, std::size_t n)
{
  std::uint8_t chunk[kDiscardChunk];
  while (n > 0)
  {
    const ssize_t got = recv(fd, chunk, n < sizeof chunk ? n : sizeof chunk, MSG_DONTWAIT);
    if (got <= 0)
    {
      return got < 0 && (errno == EWOULDBLOCK || errno == EAGAIN);
    }
    n -= static_cast<std::size_t>(got);
  }
  return true;
}

// Bytes of the block of one frame of `n` cipher bytes: cipher, zero-extended plaintext and the two body rewrite
// buffers of the CLU size (cipher length + 80, client_source.h).
std::size_t frame_block_bytes(std::size_t n)
{
  return n + (n + proto::kRawExtra) + 2 * proto::req_body_buffer(n);
}

} // namespace

// PSRAM first (psram::allocate, internal RAM without PSRAM), constructed in place.
Conn *open_conn(int fd)
{
  void *mem = psram::allocate(sizeof(Conn));
  if (mem == nullptr)
  {
    return nullptr;
  }
  Conn *conn = new (mem) Conn{};
  conn->fd = fd;
  return conn;
}

// Closes the socket and frees the tail and the state.
void close_conn(Conn *&conn)
{
  if (conn == nullptr)
  {
    return;
  }
  if (conn->fd >= 0)
  {
    close(conn->fd);
  }
  psram::release(conn->tail);
  conn->~Conn();
  psram::release(conn);
  conn = nullptr;
}

// fcntl O_NONBLOCK.
bool set_non_blocking(int fd)
{
  const int flags = fcntl(fd, F_GETFL, 0);
  return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

// FIONREAD tells what waits; nothing waiting -> a peek tells idle from closed.  One recv takes the frame.
ReadResult read_frame(int fd, const Route &route)
{
  int avail = 0;
  if (lwip_ioctl(fd, FIONREAD, &avail) != 0)
  {
    return ReadResult::Closed;
  }
  if (avail <= 0)
  {
    return peer_closed(fd) ? ReadResult::Closed : ReadResult::Idle;
  }
  const std::size_t n = proto::tcp::read_size(static_cast<std::size_t>(avail));
  // A frame above the board limit takes no block (bounded per-frame memory without PSRAM): read and dropped.
  if (!proto::tcp::frame_fits(n, cfg::kGrentonTcpFrameMaxBytes))
  {
    count_dropped("frame above the board limit");
    return discard(fd, n) ? ReadResult::Frame : ReadResult::Closed;
  }
  psram::Array<std::uint8_t> block(static_cast<std::uint8_t *>(psram::allocate(frame_block_bytes(n))));
  if (!block)
  {
    count_dropped("no memory for a frame");
    return discard(fd, n) ? ReadResult::Frame : ReadResult::Closed;
  }
  std::uint8_t *cipher = block.get();
  const ssize_t got = recv(fd, cipher, n, MSG_DONTWAIT);
  if (got <= 0)
  {
    // RTCS reports the FIN of the peer as an error, so the CLU frees the slot then too (hypothesis, Z-218).
    return got < 0 && (errno == EWOULDBLOCK || errno == EAGAIN) ? ReadResult::Idle : ReadResult::Closed;
  }
  const std::size_t len = proto::tcp::frame_length(static_cast<std::size_t>(got));
  if (len == 0)
  {
    return ReadResult::Frame;
  }
  // A req: may run Lua for up to cfg::kGrentonLuaSliceMs; feed per frame like the UDP drain.
  supervisor::feed(supervisor::Task::Grenton);
  FrameBuffers buf;
  buf.plain = cipher + n;
  buf.plain_cap = n + proto::kRawExtra;
  buf.sub = reinterpret_cast<char *>(buf.plain + buf.plain_cap);
  buf.sub_cap = proto::req_body_buffer(n);
  buf.sub_tmp = buf.sub + buf.sub_cap;
  note_ok();
  handle_frame(route, cipher, len, buf);
  return ReadResult::Frame;
}

// Sends from the tail position until the socket is full; the tail is freed once sent.
bool flush_tail(Conn &conn)
{
  while (conn.tail != nullptr && conn.tail_pos < conn.tail_len)
  {
    const ssize_t sent = send(conn.fd, conn.tail + conn.tail_pos, conn.tail_len - conn.tail_pos, MSG_DONTWAIT);
    if (sent < 0)
    {
      return errno == EWOULDBLOCK || errno == EAGAIN;
    }
    if (sent == 0)
    {
      return true;
    }
    conn.tail_pos += static_cast<std::size_t>(sent);
  }
  psram::release(conn.tail);
  conn.tail = nullptr;
  conn.tail_len = 0;
  conn.tail_pos = 0;
  return true;
}

// One non-blocking send; a short send keeps the rest as the tail (PSRAM); an error other than "would block" is
// Broken (the caller closes the connection).
Sent send_whole(Conn &conn, const std::uint8_t *data, std::size_t len)
{
  const bool tail_pending = conn.tail != nullptr;
  const ssize_t sent = tail_pending ? 0 : send(conn.fd, data, len, MSG_DONTWAIT);
  const bool would_block = sent < 0 && (errno == EWOULDBLOCK || errno == EAGAIN);
  const proto::tcp::SendResult result =
      proto::tcp::classify_send(static_cast<long>(sent), len, tail_pending, would_block);
  if (result == proto::tcp::SendResult::Whole)
  {
    note_ok();
    return Sent::Whole;
  }
  if (result == proto::tcp::SendResult::Refused)
  {
    return Sent::Refused;
  }
  if (result == proto::tcp::SendResult::Broken)
  {
    return Sent::Broken;
  }
  const std::size_t rest = len - static_cast<std::size_t>(sent);
  conn.tail = static_cast<std::uint8_t *>(psram::allocate(rest));
  if (conn.tail == nullptr)
  {
    return Sent::Broken;
  }
  std::memcpy(conn.tail, data + sent, rest);
  conn.tail_len = rest;
  conn.tail_pos = 0;
  note_ok();
  return Sent::Whole;
}

// Counter of the dashboard; one log line per burst.
void count_dropped(const char *what)
{
  if (s_dropped < UINT32_MAX)
  {
    s_dropped += 1;
  }
  if (!s_drop_logged)
  {
    s_drop_logged = true;
    LOGW(kTag, "tcp frame dropped: %s", what);
  }
}

// Total of count_dropped().
std::uint32_t dropped_total()
{
  return s_dropped;
}

} // namespace grenton::internal::tcp

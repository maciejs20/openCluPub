// Socket helpers of the telnet servers (see telnet_socket.h): non-blocking listener, accept with the peer address
// and the session output buffer.  Grenton task only.

#include "grenton/proto/telnet/telnet_socket.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include "app/app_config.h"
#include "core/log.h"

namespace grenton::internal::telnet_socket
{
namespace
{

// Keepalive idle time of a session (CLU fact, F-101: TELNETSRV_task sets keepalive 1 on its socket, dump:382290-382470;
// read as 60 s idle like the QoS link, kQosKeepIdleS, hypothesis, operator 2026-10-14 N6, Z-573).
constexpr int kTelnetKeepIdleS = 60;

// Sets one socket option of `fd` to `value`; a refusal is logged with errno under `tag`.
void set_keep_option(int fd, int level, int name, int value, const char *what, const char *tag)
{
  if (setsockopt(fd, level, name, &value, sizeof value) != 0)
  {
    LOGW(tag, "client %s failed errno %d", what, errno);
  }
}

// Keepalive of a session socket: idle kTelnetKeepIdleS, then cfg::kGrentonTelnetKeepCount probes every
// cfg::kGrentonTelnetKeepIntvlS (about 12.25 min until a dead client is closed).
void set_keepalive(int fd, const char *tag)
{
  set_keep_option(fd, SOL_SOCKET, SO_KEEPALIVE, 1, "SO_KEEPALIVE", tag);
  set_keep_option(fd, IPPROTO_TCP, TCP_KEEPIDLE, kTelnetKeepIdleS, "TCP_KEEPIDLE", tag);
  set_keep_option(fd, IPPROTO_TCP, TCP_KEEPINTVL, cfg::kGrentonTelnetKeepIntvlS, "TCP_KEEPINTVL", tag);
  set_keep_option(fd, IPPROTO_TCP, TCP_KEEPCNT, cfg::kGrentonTelnetKeepCount, "TCP_KEEPCNT", tag);
}

} // namespace

// Switches `fd` to non-blocking mode; false when fcntl refuses.
bool set_nonblock(int fd)
{
  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags < 0)
  {
    return false;
  }
  return fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

// Opens the listener; every step is checked and the first failing call is logged with its errno when
// `log_failure` is set.
int open_listener(std::uint16_t port, bool log_failure, const char *tag)
{
  const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (fd < 0)
  {
    if (log_failure)
    {
      LOGW(tag, "socket failed errno %d", errno);
    }
    return -1;
  }
  const int yes = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  const char *failed = nullptr;
  if (!set_nonblock(fd))
  {
    failed = "fcntl";
  }
  else if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) != 0)
  {
    failed = "bind";
  }
  else if (listen(fd, 1) != 0)
  {
    failed = "listen";
  }
  if (failed != nullptr)
  {
    const int err = errno;
    close(fd);
    if (log_failure)
    {
      LOGW(tag, "%s on port %u failed errno %d", failed, static_cast<unsigned>(port), err);
    }
    return -1;
  }
  LOGI(tag, "listening on port %u fd %d", static_cast<unsigned>(port), fd);
  return fd;
}

// accept() on the non-blocking listener, then the session keepalive; -1 when no connection waits.
int accept_peer(int listen_fd, std::uint32_t &ip, std::uint16_t &port, const char *tag)
{
  sockaddr_in from{};
  socklen_t from_len = sizeof from;
  const int fd = accept(listen_fd, reinterpret_cast<sockaddr *>(&from), &from_len);
  if (fd < 0)
  {
    return -1;
  }
  set_keepalive(fd, tag);
  ip = ntohl(from.sin_addr.s_addr);
  port = ntohs(from.sin_port);
  return fd;
}

// Uses the caller's memory and empties it.
void OutBuf::attach(std::uint8_t *buf, std::size_t cap)
{
  if (buf_ != buf)
  {
    buf_ = buf;
    cap_ = cap;
    reset();
  }
}

// Empties the buffer.
void OutBuf::reset()
{
  len_ = 0;
  pos_ = 0;
  stall_at_ = 0;
}

// Moves the unsent part of the buffer to its front.
void OutBuf::compact()
{
  if (pos_ > 0)
  {
    std::memmove(buf_, buf_ + pos_, len_ - pos_);
    len_ -= pos_;
    pos_ = 0;
  }
}

// Appends raw bytes when they fit.
bool OutBuf::append(const std::uint8_t *data, std::size_t n)
{
  compact();
  if (n == 0)
  {
    return true;
  }
  if (buf_ == nullptr || n > cap_ - len_)
  {
    return false;
  }
  std::memcpy(buf_ + len_, data, n);
  len_ += n;
  return true;
}

// Sends until empty (Done) or the socket is full (Waiting, the first refusal time kept for the send timeout of the
// caller); Error on any other send failure.
OutBuf::Flush OutBuf::flush(int fd, std::uint32_t now)
{
  while (pos_ < len_)
  {
    const ssize_t sent = send(fd, buf_ + pos_, len_ - pos_, 0);
    if (sent > 0)
    {
      pos_ += static_cast<std::size_t>(sent);
      stall_at_ = 0;
      continue;
    }
    if (sent < 0 && (errno == EWOULDBLOCK || errno == EAGAIN))
    {
      if (stall_at_ == 0)
      {
        stall_at_ = now == 0 ? 1u : now;
      }
      return Flush::Waiting;
    }
    return Flush::Error;
  }
  reset();
  return Flush::Done;
}

// Encodes in chunks of kChunk bytes on the stack and appends each; stops at the first chunk that does not fit.
void append_encoded(OutBuf &out, const telnetlog::Nvt &nvt, std::string_view text, telnetlog::WriteUnit unit)
{
  constexpr std::size_t kChunk = 64;
  std::uint8_t buf[kChunk];
  std::size_t pos = 0;
  while (pos < text.size())
  {
    const std::size_t n = nvt.encode(text, pos, buf, sizeof buf, unit);
    if (n == 0 || !out.append(buf, n))
    {
      return;
    }
  }
}

} // namespace grenton::internal::telnet_socket

// TCP listener of the Grenton frame channel on port 2001 and its client slots (see tcp.h), like the TCP task of CLU
// 5.15.24: INADDR_ANY:2001 without options, backlog 0, a failed open leaves the channel closed until the next start;
// every client is read once per loop pass, one recv = one frame, the answer goes back on the same socket; a client is
// closed only when its socket reports the end or an error.  The panel serves at most cfg::kGrentonTcpConnMax
// connections (30 like the CLU on the PSRAM boards, shared with the QoS link; 2 on the KC868-A8, I-21); a further
// client waits unaccepted in the lwIP backlog.  Grenton task only.

#include "grenton/proto/tcp/tcp.h"
#include "grenton/proto/tcp/tcp_io.h"

#include <cerrno>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "app/app_config.h"
#include "core/log.h"
#include "core/sockets.h"
#include "grenton/internal/runtime.h"
#include "tcp_channel.h"

namespace grenton::internal::tcp
{
namespace
{
constexpr const char *kTag = "clu";

static_assert(static_cast<std::uint8_t>(RouteKind::TcpIn) == static_cast<std::uint8_t>(proto::tcp::Conn::TcpIn));
static_assert(static_cast<std::uint8_t>(RouteKind::TcpOut) == static_cast<std::uint8_t>(proto::tcp::Conn::TcpOut));
static_assert(static_cast<std::uint8_t>(RouteKind::Udp) == static_cast<std::uint8_t>(proto::tcp::Conn::Udp));

// Listener socket (-1 when closed) and the client slots (state in PSRAM, nullptr = free).  Grenton task only.
int s_listen_fd = -1;
Conn *s_slots[cfg::kGrentonTcpConnMax] = {};

// True when one more connection fits the channel budget (clients and the QoS link).
bool connection_free()
{
  return proto::tcp::connection_free(clients(), qos_open(), cfg::kGrentonTcpConnMax);
}

// Index of a free slot, -1 when all are taken.
int free_slot_index()
{
  bool used[cfg::kGrentonTcpConnMax] = {};
  for (std::size_t i = 0; i < cfg::kGrentonTcpConnMax; ++i)
  {
    used[i] = s_slots[i] != nullptr;
  }
  return proto::tcp::free_slot(used);
}

// Accepts the waiting clients while a connection and a slot are free; a client without memory for its state is
// closed and counted.
void accept_clients()
{
  while (s_listen_fd >= 0 && connection_free())
  {
    const int slot = free_slot_index();
    if (slot < 0)
    {
      return;
    }
    sockaddr_in from{};
    socklen_t from_len = sizeof from;
    const int fd = accept(s_listen_fd, reinterpret_cast<sockaddr *>(&from), &from_len);
    if (fd < 0)
    {
      return;
    }
    // An accepted lwIP socket does not inherit O_NONBLOCK; a blocking one would stop the task in recv().
    Conn *conn = set_non_blocking(fd) ? open_conn(fd) : nullptr;
    if (conn == nullptr)
    {
      close(fd);
      count_dropped("client not taken");
      continue;
    }
    s_slots[slot] = conn;
    const std::uint32_t ip = ntohl(from.sin_addr.s_addr);
    LOGI(kTag, "tcp client %d from %u.%u.%u.%u:%u", slot, static_cast<unsigned>(ip >> 24),
         static_cast<unsigned>((ip >> 16) & 0xffu), static_cast<unsigned>((ip >> 8) & 0xffu),
         static_cast<unsigned>(ip & 0xffu), static_cast<unsigned>(ntohs(from.sin_port)));
  }
}

// Closes the client of `slot` and logs it; its deferred req: answers are forgotten first, so a new client in the
// slot does not get them.
void close_slot(std::size_t slot)
{
  engine::forget_client(static_cast<std::int8_t>(slot));
  close_conn(s_slots[slot]);
  LOGI(kTag, "tcp client %u closed", static_cast<unsigned>(slot));
}

} // namespace

// socket / non-blocking / bind / listen(0); the first failing call is logged with errno.
bool open_listener()
{
  const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (fd < 0)
  {
    LOGW(kTag, "tcp %u: socket failed errno %d", static_cast<unsigned>(proto::tcp::kFramePort), errno);
    sockets::failed(sockets::Service::GrentonTcp);
    return false;
  }
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(proto::tcp::kFramePort);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  const char *failed = nullptr;
  if (!set_non_blocking(fd))
  {
    failed = "fcntl";
  }
  else if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) != 0)
  {
    failed = "bind";
  }
  else if (listen(fd, 0) != 0)
  {
    failed = "listen";
  }
  if (failed != nullptr)
  {
    const int err = errno;
    close(fd);
    LOGW(kTag, "tcp %u: %s failed errno %d, channel closed until restart",
         static_cast<unsigned>(proto::tcp::kFramePort), failed, err);
    return false;
  }
  s_listen_fd = fd;
  LOGI(kTag, "listening tcp %u fd %d", static_cast<unsigned>(proto::tcp::kFramePort), fd);
  return true;
}

// Tails first (a broken socket closes its client), then accept, then one frame per client unless held.
void step_incoming(bool held)
{
  for (std::size_t i = 0; i < cfg::kGrentonTcpConnMax; ++i)
  {
    if (s_slots[i] != nullptr && !flush_tail(*s_slots[i]))
    {
      close_slot(i);
    }
  }
  accept_clients();
  if (held)
  {
    return;
  }
  for (std::size_t i = 0; i < cfg::kGrentonTcpConnMax; ++i)
  {
    if (s_slots[i] == nullptr)
    {
      continue;
    }
    Route route;
    route.kind = RouteKind::TcpIn;
    route.slot = static_cast<std::int8_t>(i);
    // After a Frame result the slot is not touched: the handler may have closed it (req_reset).
    if (read_frame(s_slots[i]->fd, route) == ReadResult::Closed)
    {
      close_slot(i);
    }
  }
}

// Whole frame or nothing (a refused answer is dropped and counted, I-22); a cut stream closes the client.
bool send_incoming(std::int8_t slot, const std::uint8_t *data, std::size_t len)
{
  if (slot < 0 || static_cast<std::size_t>(slot) >= cfg::kGrentonTcpConnMax || s_slots[slot] == nullptr)
  {
    count_dropped("client gone");
    return false;
  }
  const Sent sent = send_whole(*s_slots[slot], data, len);
  if (sent == Sent::Whole)
  {
    return true;
  }
  if (sent == Sent::Broken)
  {
    close_slot(static_cast<std::size_t>(slot));
    count_dropped("answer cut, client closed");
    return false;
  }
  count_dropped("client buffer full");
  return false;
}

// Every client, then the QoS link.
void close_all()
{
  for (std::size_t i = 0; i < cfg::kGrentonTcpConnMax; ++i)
  {
    if (s_slots[i] != nullptr)
    {
      close_slot(i);
    }
  }
  close_qos();
}

// Listener while a connection is free; clients and the QoS link unless held (lib wait_set()).
void add_wait_fds(fd_set &set, int &max_fd, bool held)
{
  const proto::tcp::WaitSet wait = proto::tcp::wait_set(false, held, s_listen_fd >= 0 && connection_free());
  // Puts one socket into the set and raises the highest descriptor.
  const auto add = [&set, &max_fd](int fd)
  {
    FD_SET(fd, &set);
    max_fd = fd > max_fd ? fd : max_fd;
  };
  if (wait.listener)
  {
    add(s_listen_fd);
  }
  if (!wait.connections)
  {
    return;
  }
  for (const Conn *conn : s_slots)
  {
    if (conn != nullptr)
    {
      add(conn->fd);
    }
  }
  const int link = qos_wait_fd();
  if (link >= 0)
  {
    add(link);
  }
}

// Listener open.
bool listening()
{
  return s_listen_fd >= 0;
}

// Occupied slots.
std::uint8_t clients()
{
  std::uint8_t n = 0;
  for (const Conn *conn : s_slots)
  {
    n = static_cast<std::uint8_t>(n + (conn != nullptr ? 1 : 0));
  }
  return n;
}

// Frames and answers dropped since start.
std::uint32_t dropped()
{
  return dropped_total();
}

} // namespace grenton::internal::tcp

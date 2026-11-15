// Outgoing QoS link of the Grenton TCP channel (see tcp.h), like tcp_conn_handler / tcp_send_req of CLU 5.15.24:
// for a CLU on the QoS peer list (RemoteClu objects created with CLU QoS 1, engine::qos_peer()) a TCP connection
// from local port 2017 to port 2001 of that CLU with keepalive (idle 60 s, hypothesis N6) and a connect limit of
// 1000 ms; a failure closes it and a later loop pass tries again (the CLU every 5 ms, here once per pass, I-23).  The
// connect() itself runs in the net task (net::request_connect, Z-878: on a PSRAM stack it asserts in the lwIP ISN
// hook); the link follows the posted request, then the socket, within the same 1000 ms.  One
// link at a time: a second connection cannot bind port 2017.  A remote call goes over the link when QoS is 1 at call
// time and the link to that CLU is up, otherwise (or when the socket does not take the frame at once, I-22) by UDP.
// Frames read from the link are handled with the route TcpOut; their answers are lost like on the CLU.  Grenton
// task only.

#include "grenton/proto/tcp/tcp.h"
#include "grenton/proto/tcp/tcp_io.h"

#include <cerrno>
#include <cstddef>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include "app/app_config.h"
#include "core/log.h"
#include "core/sockets.h"
#include "grenton/engine.h"
#include "net/connect_requests.h"
#include "net/net.h"
#include "tcp_channel.h"

namespace grenton::internal::tcp
{
namespace
{
constexpr const char *kTag = "clu";

// The link (state in PSRAM, nullptr without one), its CLU, the connect posted to the net task (kNoTicket once its
// result is taken), whether connect() finished, when it started, the peer index of the last attempt and the
// one-line-per-episode flag of open failures.  Grenton task only.
Conn *s_link = nullptr;
std::uint32_t s_link_ip = 0;
net::ConnectTicket s_ticket = net_connect::kNoTicket;
bool s_connected = false;
std::uint32_t s_started = 0;
std::size_t s_last_peer = static_cast<std::size_t>(-1);
bool s_open_failure_logged = false;

// Logs a failed link open once per episode (cleared when a link connects).
void note_open_failure(const char *what, int err)
{
  if (!s_open_failure_logged)
  {
    s_open_failure_logged = true;
    LOGW(kTag, "qos link: %s failed errno %d", what, err);
  }
}

// Sets one socket option; a failure is logged once per episode (the link still goes on without it).
void set_option(int fd, int level, int option, int value, const char *what)
{
  if (setsockopt(fd, level, option, &value, sizeof value) != 0)
  {
    note_open_failure(what, errno);
  }
}

// True when `ip` is still on the QoS peer list of the running script.
bool peer_listed(std::uint32_t ip)
{
  const std::size_t count = engine::qos_peer_count();
  for (std::size_t i = 0; i < count; ++i)
  {
    if (engine::qos_peer(i) == ip)
    {
      return true;
    }
  }
  return false;
}

// Closes the link; a connect still posted is released first, and a socket the net task is connecting is left to it
// (Z-878: never closed under its connect()).
void drop_link()
{
  if (s_link == nullptr)
  {
    return;
  }
  if (s_ticket != net_connect::kNoTicket && !net::connect_release(s_ticket))
  {
    s_link->fd = -1;
  }
  s_ticket = net_connect::kNoTicket;
  close_conn(s_link);
}

// Starts a link to `ip` (host order): socket, keepalive, bind 0.0.0.0:2017, non-blocking, then the connect to ip:2001
// posted to the net task.  A failing step closes the socket (logged once per episode); the next loop pass tries
// again.
void open_link(std::uint32_t ip, std::uint32_t now)
{
  const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (fd < 0)
  {
    note_open_failure("socket", errno);
    sockets::failed(sockets::Service::GrentonTcp);
    return;
  }
  set_option(fd, SOL_SOCKET, SO_KEEPALIVE, 1, "keepalive");
  set_option(fd, IPPROTO_TCP, TCP_KEEPIDLE, proto::tcp::kQosKeepIdleS, "keepalive idle");
  sockaddr_in local{};
  local.sin_family = AF_INET;
  local.sin_port = htons(proto::tcp::kQosLocalPort);
  local.sin_addr.s_addr = htonl(INADDR_ANY);
  const char *failed = nullptr;
  if (bind(fd, reinterpret_cast<sockaddr *>(&local), sizeof local) != 0)
  {
    failed = "bind";
  }
  else if (!set_non_blocking(fd))
  {
    failed = "fcntl";
  }
  Conn *conn = failed == nullptr ? open_conn(fd) : nullptr;
  if (conn == nullptr)
  {
    note_open_failure(failed != nullptr ? failed : "memory", errno);
    close(fd);
    return;
  }
  const net::ConnectTicket ticket = net::request_connect(fd, ip, proto::tcp::kFramePort);
  if (ticket == net_connect::kNoTicket)
  {
    note_open_failure("connect queue", 0);
    close_conn(conn);
    return;
  }
  s_ticket = ticket;
  s_link = conn;
  s_link_ip = ip;
  s_connected = false;
  s_started = now;
}

// State of the running connect(): writable with SO_ERROR 0 = done, writable with an error = failed, else pending.
proto::tcp::ConnectPoll poll_connect(int fd)
{
  fd_set writable;
  FD_ZERO(&writable);
  FD_SET(fd, &writable);
  timeval zero{};
  const int ready = select(fd + 1, nullptr, &writable, nullptr, &zero);
  if (ready < 0)
  {
    return proto::tcp::ConnectPoll::Failed;
  }
  if (ready == 0)
  {
    return proto::tcp::ConnectPoll::Pending;
  }
  int err = 0;
  socklen_t len = sizeof err;
  if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0)
  {
    return proto::tcp::ConnectPoll::Failed;
  }
  return proto::tcp::ConnectPoll::Done;
}

// State of the link's connect: the posted request while the net task has not answered (Pending), its immediate
// failure (logged once per episode), then the socket itself.
proto::tcp::ConnectPoll link_connect_state()
{
  if (s_ticket != net_connect::kNoTicket)
  {
    const net::ConnectOutcome out = net::connect_progress(s_ticket);
    if (out.progress == net_connect::Progress::Pending)
    {
      return proto::tcp::ConnectPoll::Pending;
    }
    s_ticket = net_connect::kNoTicket;
    if (out.progress != net_connect::Progress::Started)
    {
      note_open_failure("connect", out.err);
      return proto::tcp::ConnectPoll::Failed;
    }
  }
  return poll_connect(s_link->fd);
}

// Follows the running connect: up -> logged, failed or over 1000 ms -> closed.
void follow_connect(std::uint32_t now)
{
  const proto::tcp::QosStep step = proto::tcp::qos_connect_step(link_connect_state(), now, s_started);
  if (step == proto::tcp::QosStep::Wait)
  {
    return;
  }
  if (step == proto::tcp::QosStep::Abort)
  {
    drop_link();
    return;
  }
  s_connected = true;
  s_open_failure_logged = false;
  LOGI(kTag, "qos link to %u.%u.%u.%u up", static_cast<unsigned>(s_link_ip >> 24),
       static_cast<unsigned>((s_link_ip >> 16) & 0xffu), static_cast<unsigned>((s_link_ip >> 8) & 0xffu),
       static_cast<unsigned>(s_link_ip & 0xffu));
}

// Starts a link to the next QoS peer when there is none and a connection of the budget is free.
void start_next(std::uint32_t now)
{
  const std::size_t count = engine::qos_peer_count();
  if (count == 0 || !proto::tcp::connection_free(clients(), false, cfg::kGrentonTcpConnMax))
  {
    return;
  }
  s_last_peer = proto::tcp::next_qos_peer(s_last_peer, count);
  open_link(engine::qos_peer(s_last_peer), now);
}

} // namespace

// Drop a stale link, start or follow one, flush its tail, then read one frame unless held.
void step_qos(bool held, std::uint32_t now)
{
  if (s_link != nullptr && !peer_listed(s_link_ip))
  {
    close_qos();
  }
  if (s_link == nullptr)
  {
    start_next(now);
    return;
  }
  if (!s_connected)
  {
    follow_connect(now);
    return;
  }
  if (!flush_tail(*s_link))
  {
    close_qos();
    return;
  }
  if (held)
  {
    return;
  }
  Route route;
  route.kind = RouteKind::TcpOut;
  // After a Frame result the link is not touched: the handler may have closed it (req_reset, script reload).
  if (read_frame(s_link->fd, route) == ReadResult::Closed)
  {
    close_qos();
  }
}

// TCP only for QoS 1 and a connected link to `ip`; a refused frame goes by UDP, a cut stream closes the link and
// the frame goes by UDP too.
bool send_qos(std::uint32_t ip, std::uint8_t qos, const std::uint8_t *data, std::size_t len)
{
  const bool linked = s_link != nullptr && s_connected && s_link_ip == ip;
  if (proto::tcp::remote_path(qos, linked) == proto::tcp::RemotePath::Udp)
  {
    return false;
  }
  const Sent sent = send_whole(*s_link, data, len);
  if (sent == Sent::Broken)
  {
    close_qos();
  }
  return sent == Sent::Whole;
}

// Closes the link and logs it when it was up.
void close_qos()
{
  if (s_link == nullptr)
  {
    return;
  }
  if (s_connected)
  {
    LOGI(kTag, "qos link closed");
  }
  drop_link();
  s_connected = false;
}

// A socket exists (connecting or connected).
bool qos_open()
{
  return s_link != nullptr;
}

// The connected link's socket for the loop wait.
int qos_wait_fd()
{
  return s_link != nullptr && s_connected ? s_link->fd : -1;
}

// Link up.
bool qos_connected()
{
  return s_link != nullptr && s_connected;
}

} // namespace grenton::internal::tcp

// Sockets of the GATE Modbus TCP objects (lib/clu/gate_objects, classes 205 and 206, docs/gate-modbus/modbus.md 8.4):
// the TCP port of the ModbusClient objects (one connection per server address, one transaction at a time on it) and
// the listeners of the ModbusServer objects (one per Port, Z-538) with their accepted connections, whose requests are
// served by gate_objects::modbus_server_serve().  Every socket is non-blocking and runs in the grenton task (like the
// TCP frame channel 2001); the loop wakes on them (gate_modbus_tcp_add_wait_fds) and passes at least every
// cfg::kGateSlavePassMs while server objects exist.
//
// Socket budget: at most cfg::kModbusTcpSocketsMax (operator 2026-10-15, I-21) for listeners, client connections and
// server connections together; at the limit an idle client connection is closed first, otherwise the socket is
// refused and counted (sockets::failed, dashboard).  Connection rules where the sources are silent (Z-538): a client
// connection opens on the first transaction to its address, stays open, and closes after a failed transaction
// (timeout, connection error, broken answer; the next transaction reconnects) or when the script is reloaded; the
// connect and the answer share ResponseTimeout; a server connection closes when its client closes it, after a broken
// header, or after cfg::kGateTcpIdleMs without a request; a client that finds no free socket waits in the lwIP backlog.
// The connect() of a client connection runs in the net task (net::request_connect, Z-878: on the PSRAM stack of the
// grenton task it asserts in the lwIP ISN hook); the client follows the posted request, then the socket.
// Records in PSRAM, taken on demand.  Built with the GATE identity only (src/grenton/script/gate/).  Grenton task
// only, except gate_tcp_map_failed() (atomic, any task).

#include "grenton/script/script.h"
#include "grenton/grenton.h"

#include <atomic>
#include <cerrno>
#include <cstring>
#include <netinet/in.h>
#include <new>
#include <sys/socket.h>
#include <unistd.h>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/sockets.h"
#include "gate_modbus_objects.h"
#include "grenton/proto/tcp/tcp_io.h"
#include "modbus_tcp.h"
#include "net/connect_requests.h"
#include "net/net.h"
#include "ms_clock.h"

namespace grenton
{
namespace internal
{
namespace
{

constexpr const char *kTag = "gate";
constexpr std::uint8_t kSockets = cfg::kModbusTcpSocketsMax;

// One server address of the ModbusClient objects: its connection and the transaction on it.
struct Client
{
  int fd = -1;
  std::uint32_t ip = 0;
  std::uint16_t port = 0;
  bool connected = false;
  net::ConnectTicket connect_ticket = net_connect::kNoTicket; // connect posted to the net task, result not taken
  bool busy = false; // a ticket is out (in flight or done and not yet taken)
  bool done = false;
  std::uint32_t ticket = 0;
  std::uint32_t deadline_ms = 0;
  std::uint16_t tid = 0;
  modbus_rtu::Request request;
  modbus_rtu::Result result;
  std::uint8_t tx[modbus_tcp::kBufferBytes] = {};
  std::size_t tx_len = 0;
  std::size_t tx_sent = 0;
  std::uint8_t rx[modbus_tcp::kBufferBytes] = {};
  std::size_t rx_len = 0;
};

// One accepted connection of a ModbusServer listener.
struct ServerConn
{
  int fd = -1;
  std::uint16_t port = 0;
  std::uint32_t last_ms = 0;
  std::uint8_t rx[modbus_tcp::kBufferBytes] = {};
  std::size_t rx_len = 0;
  std::uint8_t tx[modbus_tcp::kBufferBytes] = {};
};

// One listener (fd -1 while closed; a failed open is retried at retry_ms).
struct Listener
{
  bool used = false;
  int fd = -1;
  std::uint16_t port = 0;
  std::uint32_t retry_ms = 0;
  bool failure_noted = false; // the failure of this listener is counted once until it opens
  bool backlog_noted = false; // a client waiting without a free socket is counted once until an accept succeeds
};

Client *s_clients[kSockets] = {};
ServerConn *s_conns[kSockets] = {};
Listener s_listeners[kSockets] = {};
std::uint32_t s_now_ms = 0;
std::uint32_t s_next_ticket = 0;
std::uint16_t s_next_tid = 0;
bool s_refusal_logged = false;
// A client record without memory is logged once until one is taken (the transaction is retried as Full).
bool s_memory_logged = false;
bool s_ports_over_noted = false;
std::atomic<bool> s_map_failed{false};

// Sockets of the Modbus TCP objects open now.
std::uint8_t used_sockets()
{
  std::uint8_t n = 0;
  for (std::uint8_t i = 0; i < kSockets; ++i)
  {
    n = static_cast<std::uint8_t>(n + (s_clients[i] != nullptr && s_clients[i]->fd >= 0 ? 1 : 0) +
                                  (s_conns[i] != nullptr ? 1 : 0) + (s_listeners[i].fd >= 0 ? 1 : 0));
  }
  return n;
}

// Publishes the use for /api/status; the refusal log is armed again once a socket is free.
void note_used()
{
  const std::uint8_t used = used_sockets();
  sockets::set_used(sockets::Service::ModbusTcp, used);
  if (used < kSockets)
  {
    s_refusal_logged = false;
  }
}

// Counts one refused socket (dashboard) and logs the first of a burst.
void refuse(const char *what)
{
  sockets::failed(sockets::Service::ModbusTcp);
  if (!s_refusal_logged)
  {
    s_refusal_logged = true;
    LOGW(kTag, "modbus tcp: %s refused, all %u sockets in use", what, static_cast<unsigned>(kSockets));
  }
}

// Closes the connection of `c` (the record stays); a connect still posted is released first, and a socket the net
// task is connecting is left to it (Z-878: never closed under its connect()).
void close_client(Client &c)
{
  if (c.connect_ticket != net_connect::kNoTicket && !net::connect_release(c.connect_ticket))
  {
    c.fd = -1;
  }
  c.connect_ticket = net_connect::kNoTicket;
  if (c.fd >= 0)
  {
    close(c.fd);
    c.fd = -1;
  }
  c.connected = false;
  c.rx_len = 0;
}

// Index of the first open client connection without a transaction in flight, or -1 when there is none.
std::int8_t idle_client_index()
{
  modbus_tcp::ConnView views[kSockets] = {};
  for (std::uint8_t i = 0; i < kSockets; ++i)
  {
    const Client *c = s_clients[i];
    views[i] = {c != nullptr, c != nullptr && c->fd >= 0, c != nullptr && c->busy};
  }
  return modbus_tcp::idle_slot(views, kSockets);
}

// Index of the first free server connection record, or -1 when all are taken.
std::int8_t free_conn_slot()
{
  bool taken[kSockets] = {};
  for (std::uint8_t i = 0; i < kSockets; ++i)
  {
    taken[i] = s_conns[i] != nullptr;
  }
  return modbus_tcp::free_slot(taken, kSockets);
}

// True when a server accept can succeed now: a record free and a socket free or freeable (accept_possible).
bool can_accept()
{
  return modbus_tcp::accept_possible(free_conn_slot() >= 0, used_sockets(), kSockets, idle_client_index() >= 0);
}

// True when a socket may be opened: free, or made free by closing an idle client connection (room_for_socket).
bool make_room()
{
  const std::int8_t idle_index = idle_client_index();
  const bool idle_index_found = idle_index >= 0;
  const auto idle = static_cast<std::uint8_t>(idle_index_found ? idle_index : 0);
  switch (modbus_tcp::room_for_socket(used_sockets(), kSockets, idle_index_found))
  {
  case modbus_tcp::Room::Free:
    return true;
  case modbus_tcp::Room::CloseIdle:
    close_client(*s_clients[idle]);
    return true;
  case modbus_tcp::Room::Full:
  default:
    return false;
  }
}

// Ends the transaction of `c` with `e`; every failure but an exception reply closes the connection (Z-538).
void end_client(Client &c, modbus_rtu::TxError e)
{
  c.result.error = e;
  c.done = true;
  if (e != modbus_rtu::TxError::None && e != modbus_rtu::TxError::Exception)
  {
    close_client(c);
  }
}

// Opens the non-blocking socket of `c` and posts its connect to the net task; false when the socket or fcntl failed
// (logged with errno) or the connect queue is full.
bool open_client(Client &c)
{
  const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (fd < 0)
  {
    sockets::failed(sockets::Service::ModbusTcp);
    LOGW(kTag, "modbus tcp client: socket failed errno %d", errno);
    return false;
  }
  if (!tcp::set_non_blocking(fd))
  {
    LOGD(kTag, "modbus tcp client: fcntl failed errno %d", errno);
    close(fd);
    return false;
  }
  const net::ConnectTicket ticket = net::request_connect(fd, c.ip, c.port);
  if (ticket == net_connect::kNoTicket)
  {
    LOGD(kTag, "modbus tcp client: connect queue full");
    close(fd);
    return false;
  }
  c.fd = fd;
  c.connect_ticket = ticket;
  c.connected = false;
  return true;
}

// Free entry for a new server address: an empty one first, else one without a transaction; nullptr when none.
Client **free_record()
{
  for (Client *&c : s_clients)
  {
    if (c == nullptr)
    {
      return &c;
    }
  }
  for (Client *&c : s_clients)
  {
    if (!c->busy)
    {
      return &c;
    }
  }
  return nullptr;
}

// Record of server `ip`:`port`, else a new record, else an idle one (its old connection closed); nullptr when every
// record carries a transaction or there is no memory (logged once until a record is taken).
Client *client_record(std::uint32_t ip, std::uint16_t port)
{
  for (Client *c : s_clients)
  {
    if (c != nullptr && c->ip == ip && c->port == port)
    {
      return c;
    }
  }
  Client **pick = free_record();
  if (pick == nullptr)
  {
    return nullptr;
  }
  if (*pick == nullptr)
  {
    void *mem = psram::allocate(sizeof(Client));
    if (mem == nullptr)
    {
      if (!s_memory_logged)
      {
        s_memory_logged = true;
        LOGW(kTag, "modbus tcp client: no memory for a connection");
      }
      return nullptr;
    }
    s_memory_logged = false;
    *pick = new (mem) Client();
  }
  close_client(**pick);
  (*pick)->ip = ip;
  (*pick)->port = port;
  return *pick;
}

// TcpPort::submit: framed on the connection of the job's address (opened when needed); Full while that connection
// (or, for a new address, every record) carries a transaction; NoBus without a socket.  A connect that fails at once
// ends the transaction (-7 on take).
modbus_rtu::SubmitResult client_submit(const gate_objects::TcpJob &job, std::uint32_t &ticket)
{
  Client *c = client_record(job.ip, job.port);
  if (c == nullptr || c->busy)
  {
    return modbus_rtu::SubmitResult::Full;
  }
  s_next_tid = static_cast<std::uint16_t>(s_next_tid + 1);
  c->tx_len = modbus_tcp::build_request(job.request, s_next_tid, c->tx, sizeof c->tx);
  if (c->tx_len == 0)
  {
    return modbus_rtu::SubmitResult::Invalid;
  }
  if (c->fd < 0 && !make_room())
  {
    refuse("client connection");
    return modbus_rtu::SubmitResult::NoBus;
  }
  c->tid = s_next_tid;
  c->request = job.request;
  c->result = {};
  c->tx_sent = 0;
  c->rx_len = 0;
  c->busy = true;
  c->done = false;
  s_next_ticket = s_next_ticket + 1 == 0 ? 1 : s_next_ticket + 1;
  c->ticket = s_next_ticket;
  ticket = c->ticket;
  c->deadline_ms = s_now_ms + job.timeout_ms;
  if (c->fd < 0 && !open_client(*c))
  {
    end_client(*c, modbus_rtu::TxError::Aborted);
  }
  note_used();
  return modbus_rtu::SubmitResult::Ok;
}

// TcpPort::take: the result once done (the record is free for the next transaction).
modbus_rtu::TakeResult client_take(std::uint32_t ticket, modbus_rtu::Result &out)
{
  for (Client *c : s_clients)
  {
    if (c != nullptr && c->busy && c->ticket == ticket)
    {
      if (!c->done)
      {
        return modbus_rtu::TakeResult::Pending;
      }
      out = c->result;
      c->busy = false;
      c->done = false;
      return modbus_rtu::TakeResult::Done;
    }
  }
  return modbus_rtu::TakeResult::Unknown;
}

// TcpPort::cancel: the connection carrying the ticket is closed (an answer would come for nobody).
void client_cancel(std::uint32_t ticket)
{
  for (Client *c : s_clients)
  {
    if (c != nullptr && c->busy && c->ticket == ticket)
    {
      close_client(*c);
      c->busy = false;
      c->done = false;
    }
  }
  note_used();
}

// True when the non-blocking connect of `fd` has finished; `failed` when it ended with an error.
bool connect_finished(int fd, bool &failed)
{
  fd_set writable;
  FD_ZERO(&writable);
  FD_SET(fd, &writable);
  timeval zero{};
  failed = false;
  if (select(fd + 1, nullptr, &writable, nullptr, &zero) <= 0)
  {
    return false;
  }
  int err = 0;
  socklen_t len = sizeof err;
  failed = getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0;
  return true;
}

// Sends the rest of the request and reads the answer; false when the connection failed.
bool client_io(Client &c)
{
  if (c.tx_sent < c.tx_len)
  {
    const ssize_t n = send(c.fd, c.tx + c.tx_sent, c.tx_len - c.tx_sent, MSG_DONTWAIT);
    if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
    {
      return false;
    }
    c.tx_sent += n > 0 ? static_cast<std::size_t>(n) : 0;
  }
  const std::size_t room = sizeof c.rx - modbus_tcp::kCrcRoom - c.rx_len;
  if (room == 0)
  {
    return true;
  }
  const ssize_t n = recv(c.fd, c.rx + c.rx_len, room, MSG_DONTWAIT);
  if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK))
  {
    return false;
  }
  c.rx_len += n > 0 ? static_cast<std::size_t>(n) : 0;
  return true;
}

// State of the posted connect of `c`: true while the net task has not answered, and when its connect() failed (the
// transaction then ends like a connect failing at once, -7 on take); false once the connect started or when none is
// posted.  An answer spends the ticket.
bool connect_posted(Client &c)
{
  if (c.connect_ticket == net_connect::kNoTicket)
  {
    return false;
  }
  const net::ConnectOutcome out = net::connect_progress(c.connect_ticket);
  if (out.progress == net_connect::Progress::Pending)
  {
    return true;
  }
  c.connect_ticket = net_connect::kNoTicket;
  if (out.progress != net_connect::Progress::Started)
  {
    LOGD(kTag, "modbus tcp client: connect failed errno %d", out.err);
    end_client(c, modbus_rtu::TxError::Aborted);
    return true;
  }
  return false;
}

// One step of a client transaction: posted connect, connect, send, receive, parse, deadline.
void step_client(Client &c)
{
  if (connect_posted(c))
  {
    if (c.done)
    {
      return;
    }
  }
  else if (!c.connected)
  {
    bool failed = false;
    if (connect_finished(c.fd, failed))
    {
      if (failed)
      {
        end_client(c, modbus_rtu::TxError::Aborted);
        return;
      }
      c.connected = true;
    }
  }
  if (c.connected)
  {
    if (!client_io(c))
    {
      end_client(c, modbus_rtu::TxError::Aborted);
      return;
    }
    std::size_t adu = 0;
    const modbus_tcp::FrameState f = modbus_tcp::frame_state(c.rx, c.rx_len, adu);
    if (f == modbus_tcp::FrameState::Invalid)
    {
      end_client(c, modbus_rtu::TxError::Frame);
      return;
    }
    if (f == modbus_tcp::FrameState::Complete)
    {
      // Bytes after the answer belong to no request of ours: dropped with the receive buffer.
      end_client(c, modbus_tcp::parse_response(c.request, c.tid, c.rx, adu, c.result.response));
      c.rx_len = 0;
      return;
    }
  }
  // Wrap-safe deadline: a connect that did not finish is a connection error, a missing answer a timeout.
  if (ms_clock::reached(s_now_ms, c.deadline_ms))
  {
    end_client(c, c.connected ? modbus_rtu::TxError::Timeout : modbus_rtu::TxError::Aborted);
  }
}

// Closes server connection `i`.
void close_conn(std::uint8_t i)
{
  if (s_conns[i] == nullptr)
  {
    return;
  }
  close(s_conns[i]->fd);
  psram::release(s_conns[i]);
  s_conns[i] = nullptr;
}

// Closes listener `l` and the connections it accepted.
void close_listener(Listener &l)
{
  for (std::uint8_t i = 0; i < kSockets; ++i)
  {
    if (s_conns[i] != nullptr && s_conns[i]->port == l.port)
    {
      close_conn(i);
    }
  }
  if (l.fd >= 0)
  {
    close(l.fd);
    LOGI(kTag, "modbus tcp server: port %u closed", static_cast<unsigned>(l.port));
  }
  l = Listener{};
}

// Opens listener `l` on INADDR_ANY (uplink-independent) with backlog 1; a failure is counted and logged once until it
// opens, and retried after cfg::kGateTcpListenRetryMs.
void open_listener(Listener &l)
{
  if (!make_room())
  {
    if (!l.failure_noted)
    {
      l.failure_noted = true;
      refuse("server port");
    }
    l.retry_ms = s_now_ms + cfg::kGateTcpListenRetryMs;
    return;
  }
  const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(l.port);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  const bool ok = fd >= 0 && tcp::set_non_blocking(fd) &&
                  bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) == 0 && listen(fd, 1) == 0;
  if (!ok)
  {
    const int err = errno;
    if (fd >= 0)
    {
      close(fd);
    }
    if (!l.failure_noted)
    {
      l.failure_noted = true;
      sockets::failed(sockets::Service::ModbusTcp);
      LOGW(kTag, "modbus tcp server: port %u not opened errno %d", static_cast<unsigned>(l.port), err);
    }
    l.retry_ms = s_now_ms + cfg::kGateTcpListenRetryMs;
    return;
  }
  l.fd = fd;
  l.failure_noted = false;
  LOGI(kTag, "modbus tcp server: listening on port %u", static_cast<unsigned>(l.port));
}

// Listener entry of `port`, else a free entry, else nullptr (choice: modbus_tcp::listener_slot).
Listener *listener_for(std::uint16_t port)
{
  modbus_tcp::ListenerView views[kSockets] = {};
  for (std::uint8_t i = 0; i < kSockets; ++i)
  {
    views[i] = {s_listeners[i].used, s_listeners[i].port};
  }
  const std::int8_t slot = modbus_tcp::listener_slot(views, kSockets, port);
  return slot < 0 ? nullptr : &s_listeners[slot];
}

// Listeners follow the Port values of the ModbusServer objects: closed for a port no object has, opened (or retried)
// for a new one; ports beyond the budget are counted once until they fit.
void sync_listeners()
{
  std::uint16_t ports[kSockets + 1] = {};
  const std::size_t n = gate_objects::modbus_server_ports(ports, kSockets + 1);
  for (Listener &l : s_listeners)
  {
    if (l.used && !modbus_tcp::port_listed(ports, n, l.port))
    {
      close_listener(l);
    }
  }
  for (std::size_t k = 0; k < n && k < kSockets; ++k)
  {
    Listener *l = listener_for(ports[k]);
    if (l != nullptr && !l->used)
    {
      l->used = true;
      l->port = ports[k];
    }
  }
  const bool over = modbus_tcp::ports_over(n, kSockets);
  if (over && !s_ports_over_noted)
  {
    refuse("server port");
  }
  s_ports_over_noted = over;
  for (Listener &l : s_listeners)
  {
    if (l.used && l.fd < 0 && ms_clock::reached(s_now_ms, l.retry_ms))
    {
      open_listener(l);
    }
  }
}

// True when a connection waits on listener `fd`.
bool connection_waits(int fd)
{
  fd_set readable;
  FD_ZERO(&readable);
  FD_SET(fd, &readable);
  timeval zero{};
  return select(fd + 1, &readable, nullptr, nullptr, &zero) > 0;
}

// Accepts the waiting clients of `l` while an accept can succeed (accept_possible: record and socket free or
// freeable); a client left waiting without a socket is counted once until an accept succeeds.
void accept_clients(Listener &l)
{
  while (l.fd >= 0)
  {
    const std::int8_t slot = free_conn_slot();
    if (!can_accept() || !make_room())
    {
      if (connection_waits(l.fd) && !l.backlog_noted)
      {
        l.backlog_noted = true;
        refuse("server client");
      }
      return;
    }
    const int fd = accept(l.fd, nullptr, nullptr);
    if (fd < 0)
    {
      return;
    }
    void *mem = psram::allocate(sizeof(ServerConn));
    // An accepted lwIP socket does not inherit O_NONBLOCK; a blocking one would stop the task in recv().
    if (mem == nullptr || !tcp::set_non_blocking(fd))
    {
      LOGW(kTag, "modbus tcp server: client on port %u not taken", static_cast<unsigned>(l.port));
      psram::release(mem);
      close(fd);
      continue;
    }
    ServerConn *c = new (mem) ServerConn();
    c->fd = fd;
    c->port = l.port;
    c->last_ms = s_now_ms;
    s_conns[slot] = c;
    l.backlog_noted = false;
  }
}

// Reads connection `c` and serves every complete request in it; false when the connection is to be closed (closed by
// the client, a broken header or reply, idle for cfg::kGateTcpIdleMs).
bool serve_conn(lua_State *state, ServerConn &c)
{
  const ssize_t n = recv(c.fd, c.rx + c.rx_len, sizeof c.rx - modbus_tcp::kCrcRoom - c.rx_len, MSG_DONTWAIT);
  if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK))
  {
    return false;
  }
  if (n > 0)
  {
    c.rx_len += static_cast<std::size_t>(n);
    c.last_ms = s_now_ms;
  }
  for (;;)
  {
    std::size_t adu = 0;
    const modbus_tcp::FrameState f = modbus_tcp::frame_state(c.rx, c.rx_len, adu);
    if (f == modbus_tcp::FrameState::Invalid)
    {
      return false;
    }
    if (f == modbus_tcp::FrameState::Incomplete)
    {
      return static_cast<std::int32_t>(s_now_ms - c.last_ms) < static_cast<std::int32_t>(cfg::kGateTcpIdleMs);
    }
    std::size_t out_len = 0;
    if (gate_objects::modbus_server_serve(state, c.port, c.rx, adu, c.tx, sizeof c.tx, out_len) &&
        send(c.fd, c.tx, out_len, MSG_DONTWAIT) != static_cast<ssize_t>(out_len))
    {
      // A reply the socket does not take whole leaves the stream broken.
      return false;
    }
    std::memmove(c.rx, c.rx + adu, c.rx_len - adu);
    c.rx_len -= adu;
  }
}

} // namespace

// Hands the client port to the ModbusClient objects.
void install_gate_modbus_tcp_port()
{
  gate_objects::TcpPort port;
  port.submit = &client_submit;
  port.take = &client_take;
  port.cancel = &client_cancel;
  gate_objects::set_tcp_port(port);
}

// Clients, listeners, accepts, then the requests of every server connection; the use and the map state published.
void gate_modbus_tcp_step(lua_State *state, std::uint32_t now_ms)
{
  s_now_ms = now_ms;
  for (Client *c : s_clients)
  {
    if (c != nullptr && c->busy && !c->done)
    {
      step_client(*c);
    }
  }
  sync_listeners();
  for (Listener &l : s_listeners)
  {
    accept_clients(l);
  }
  for (std::uint8_t i = 0; i < kSockets; ++i)
  {
    if (s_conns[i] != nullptr && !serve_conn(state, *s_conns[i]))
    {
      close_conn(i);
    }
  }
  s_map_failed.store(gate_objects::modbus_server_map_failed(), std::memory_order_relaxed);
  note_used();
}

// Every socket closed and every record freed (scripts stopped).
void gate_modbus_tcp_close_all()
{
  for (Listener &l : s_listeners)
  {
    if (l.used)
    {
      close_listener(l);
    }
  }
  for (Client *&c : s_clients)
  {
    if (c != nullptr)
    {
      close_client(*c);
      psram::release(c);
      c = nullptr;
    }
  }
  s_map_failed.store(false, std::memory_order_relaxed);
  note_used();
}

// Open listeners only while an accept can succeed (accept_possible; a backlog client that cannot be taken would
// make every select() return at once, R05-06), the server connections, and the client connections with a
// transaction in flight.
void gate_modbus_tcp_add_wait_fds(fd_set &set, int &max_fd)
{
  // Puts one socket into the set and raises the highest descriptor.
  const auto add = [&set, &max_fd](int fd)
  {
    FD_SET(fd, &set);
    max_fd = fd > max_fd ? fd : max_fd;
  };
  const bool accept_ok = can_accept();
  for (const ServerConn *c : s_conns)
  {
    if (c != nullptr)
    {
      add(c->fd);
    }
  }
  for (const Listener &l : s_listeners)
  {
    if (l.fd >= 0 && accept_ok)
    {
      add(l.fd);
    }
  }
  for (const Client *c : s_clients)
  {
    if (c != nullptr && c->fd >= 0 && c->connected && c->busy && !c->done)
    {
      add(c->fd);
    }
  }
}

} // namespace internal

// Atomic copy of the last step.
bool gate_tcp_map_failed()
{
  return internal::s_map_failed.load(std::memory_order_relaxed);
}

} // namespace grenton

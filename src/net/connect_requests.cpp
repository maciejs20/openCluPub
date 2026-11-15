// TCP connects of other tasks run by the net task (Z-878, op. 2026-10-29 option C; net/connect_requests.h): the request
// slots (lib/net/net_connect_queue, static in internal RAM because their atomics need compare-exchange), the posting
// API for any task and the net task side that runs connect() on its internal stack.  The lwIP ISN hook asserts when
// connect() runs on a PSRAM stack; this file is the only place of src/ that calls connect()
// (scripts/build/check_targets.py, _TCP_CONNECT_ALLOWED).

#include "net/connect_requests.h"
#include "net/internal/state.h"

#include <cerrno>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "app/app_config.h"

namespace net
{
namespace
{

static_assert(cfg::kNetConnectQueueMax <= net_connect::kMaxSlots, "a connect ticket names at most 255 slots");

// Request slots: written by the posting tasks and the net task through their atomic words only (connect_queue.h).
net_connect::Slot s_slots[cfg::kNetConnectQueueMax];
net_connect::Queue s_queue{s_slots, cfg::kNetConnectQueueMax};

// Runs connect() for every queued request; a request released while it ran gets its socket closed here.
void run_connects()
{
  std::size_t index = 0;
  net_connect::Request req;
  while (s_queue.begin(index, req))
  {
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(req.port);
    to.sin_addr.s_addr = htonl(req.ip);
    const int rc = connect(req.fd, reinterpret_cast<sockaddr *>(&to), sizeof to);
    const int err = rc == 0 ? 0 : errno;
    if (s_queue.finish(index, rc, err))
    {
      close(req.fd);
    }
  }
}

} // namespace

namespace internal
{

// Runs the queue, then sleeps on the task notification for the rest of the period and runs it after every wake, so a
// posted connect waits for no net task period and the loop keeps its period.
void wait_running_connects(uint32_t period_ms)
{
  const TickType_t period = pdMS_TO_TICKS(period_ms);
  const TickType_t started = xTaskGetTickCount();
  run_connects();
  for (;;)
  {
    const uint32_t left = net_connect::wait_left(started, xTaskGetTickCount(), period);
    if (left == 0)
    {
      return;
    }
    ulTaskNotifyTake(pdTRUE, left);
    run_connects();
  }
}

} // namespace internal

// Posts the request and wakes the net task (its handle is set once by start(), before any poster runs).
ConnectTicket request_connect(int fd, uint32_t ip, uint16_t port)
{
  net_connect::Request req;
  req.fd = fd;
  req.ip = ip;
  req.port = port;
  const ConnectTicket ticket = s_queue.post(req);
  if (ticket != net_connect::kNoTicket)
  {
    net::internal::wake_net_task();
  }
  return ticket;
}

// Reads (and on a result spends) the ticket.
ConnectOutcome connect_progress(ConnectTicket ticket)
{
  return s_queue.take(ticket);
}

// Gives the ticket up; see net/connect_requests.h for who closes the socket.
bool connect_release(ConnectTicket ticket)
{
  return s_queue.release(ticket);
}

} // namespace net

#pragma once

// openClu's service of the net task that runs TCP connects for tasks with a PSRAM stack (Z-878, Z-927).  Callers:
// grenton/proto/tcp/qos_link.cpp, grenton/script/gate/gate_modbus_tcp.cpp.  Defined in net/connect_requests.cpp; the
// net task runs the queue in net_task_wait() (net/product_state.h).
//
// Threads: any task, see each function.

#include "connect_queue.h"

namespace net
{

// --- TCP connects for tasks with a PSRAM stack (Z-878, op. 2026-10-29 option C) ---
// With lwIP core locking connect() computes the initial sequence number in the calling task and asserts when its
// stack is in PSRAM (tcp_isn_default.c:178), so the grenton task (PSRAM stack on PSRAM boards) never calls connect():
// it creates its non-blocking socket, posts the connect here and follows the result; the net task (internal stack)
// runs connect() at once (woken by a task notification).  Upward use: src/grenton/ (QoS link, GATE Modbus TCP
// client).  Ownership (lib/net/net_connect_queue): the socket stays the poster's, but while the request is posted
// the poster closes it only after connect_release() returned true; false means the net task closes it.

// Ticket of a posted connect (net_connect::kNoTicket = none).
using ConnectTicket = net_connect::Ticket;
// Result of connect_progress(): Pending, Started (follow the socket: writable + SO_ERROR), Failed (with errno),
// Unknown (no such ticket).
using ConnectOutcome = net_connect::Outcome;

// Posts a connect of the non-blocking socket `fd` to `ip`:`port` (host order); returns its ticket, kNoTicket when the
// queue (cfg::kNetConnectQueueMax) is full.  Never blocks.  Any task.
ConnectTicket request_connect(int fd, uint32_t ip, uint16_t port);
// Progress of `ticket`; Started/Failed is returned once and spends the ticket.  Any task (the ticket owner).
ConnectOutcome connect_progress(ConnectTicket ticket);
// Gives up `ticket` whose result was not taken: true = the caller closes the socket now, false = the net task closes
// it after its running connect() (the caller forgets the socket).  Any task (the ticket owner), once per ticket.
bool connect_release(ConnectTicket ticket);

} // namespace net

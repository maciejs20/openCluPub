// Telnet server of the CLU log port 23 (the CLU "Telnet_dbg_server" with the output-only log shell).  The listener is
// open only while telnet logging is on (dev or user level not OFF, like the CLU telnsrv_set_dbg_enabled) and no client
// is connected: one socket per port (operator 2026-10-15, lwIP socket budget in app_config.h, docs/odstepstwa.md
// I-21), so a second client during a session is refused by the TCP stack.  Logging turned off closes the listener and
// the client.  The session opens with the CLU option offers, sends the log queue encoded like the CLU telnet device,
// answers option negotiation and echo.  The decisions and the byte rules are in lib/proto/telnet_log (telnet_nvt.h,
// telnet_log.h) and lib/net/net_socket_budget; this file only moves bytes through lwIP sockets.  Grenton task only;
// non-blocking sockets; module state below is touched by the grenton task only.

#include "grenton/proto/telnet/telnet_server.h"
#include "grenton/proto/telnet/telnet_socket.h"

#include "grenton/internal/runtime.h"

#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <unistd.h>

#include "app/app_config.h"
#include "core/log.h"
#include "core/sockets.h"
#include "socket_budget.h"
#include "telnet_log.h"
#include "telnet_nvt.h"
#include "ms_clock.h"

namespace grenton::internal
{
namespace
{

// CLU 5.13.02 fact: the log port.
constexpr std::uint16_t kTelnetPort = 23;
constexpr const char *kTag = "telnet";
// Output buffer of the session (Workspace::telnet_out): raw replies and encoded log text waiting for send().
constexpr std::size_t kOutCap = cfg::kGrentonTelnetOutBytes;
// Room kept free when log text is encoded, so replies and the closing text still fit.
constexpr std::size_t kOutReserve = 64;

int s_listen_fd = -1;
int s_client_fd = -1;
std::uint32_t s_stalls = 0;
// A failed listener open is logged once and retried after cfg::kGrentonTelnetListenRetryMs.
bool s_listen_failed = false;
std::uint32_t s_listen_retry_at = 0;

telnetlog::Nvt s_nvt;
// Output of the session over Workspace::telnet_out, attached by telnet_step before any other function here runs.
telnet_socket::OutBuf s_out;
// Position in the oldest queue entry already encoded into s_out.
std::size_t s_entry_pos = 0;
// The log shell ended: send what is left (closing text included), then close.
bool s_closing = false;

// Closes the client socket (if any) and forgets the session state.  The queued log entries are dropped by the
// caller.
void close_client()
{
  if (s_client_fd >= 0)
  {
    close(s_client_fd);
    s_client_fd = -1;
  }
  s_out.reset();
  s_entry_pos = 0;
  s_closing = false;
}

// Appends `n` raw bytes to the output buffer; false and nothing appended when they do not fit.
bool out_append(const std::uint8_t *data, std::size_t n)
{
  return s_out.append(data, n);
}

// Appends `text` encoded for the client (closing text, AYT banner); cut when the buffer is full.
void out_append_text(std::string_view text)
{
  telnet_socket::append_encoded(s_out, s_nvt, text);
}

// Accepts a waiting connection: aborted (closed at once, nothing sent) when a client exists or telnet logging is
// off; otherwise it becomes the client and gets the CLU option offers.  Grenton task.
void accept_client(const telnetlog::Queue &q)
{
  std::uint32_t ip = 0;
  std::uint16_t port = 0;
  const int new_fd = telnet_socket::accept_peer(s_listen_fd, ip, port, kTag);
  if (new_fd < 0)
  {
    return;
  }
  if (telnetlog::accept_decision(q.enabled(), s_client_fd >= 0) == telnetlog::AcceptDecision::Abort)
  {
    // The CLU aborts with RTCS_shutdown flag 0x10; lwIP of this SDK has no SO_LINGER, so the close is a normal
    // one (Z-177).
    close(new_fd);
    LOGD(kTag, "client refused fd %d", new_fd);
    return;
  }
  if (!telnet_socket::set_nonblock(new_fd))
  {
    LOGW(kTag, "client fcntl failed errno %d", errno);
    close(new_fd);
    return;
  }
  LOGI(kTag, "client %u.%u.%u.%u:%u fd %d", static_cast<unsigned>((ip >> 24) & 0xffu),
       static_cast<unsigned>((ip >> 16) & 0xffu), static_cast<unsigned>((ip >> 8) & 0xffu),
       static_cast<unsigned>(ip & 0xffu), static_cast<unsigned>(port), new_fd);
  close_client();
  s_client_fd = new_fd;
  std::uint8_t open_bytes[telnetlog::kOpenBytes];
  const std::size_t n = s_nvt.open(open_bytes, sizeof open_bytes);
  out_append(open_bytes, n);
}

// Handles one decoded input event: AYT queues the banner; a line with telnet logging off, or a failed read with no
// partial line, ends the log shell with its closing text.  Grenton task.
void handle_input_event(telnetlog::InputEvent ev, const telnetlog::Queue &q)
{
  const bool end_shell = ev == telnetlog::InputEvent::End || (ev == telnetlog::InputEvent::Line && !q.enabled());
  if (ev == telnetlog::InputEvent::Ayt)
  {
    out_append_text(telnetlog::kAytText);
  }
  else if (end_shell)
  {
    LOGI(kTag, "log shell ends (%s)", ev == telnetlog::InputEvent::End ? "read error" : "logging off");
    s_closing = true;
    out_append_text(telnetlog::kTerminateText);
  }
}

// Reads at most cfg::kGrentonTelnetRxPerStep bytes from the client and feeds them to the session; stops at the end
// of the log shell.  false (client closed, queue cleared, logged) when the client disconnected or the read failed.
// Grenton task.
bool read_client(telnetlog::Queue &q)
{
  std::uint8_t rbuf[64];
  std::size_t total = 0;
  while (!s_closing && total < cfg::kGrentonTelnetRxPerStep)
  {
    const ssize_t n = recv(s_client_fd, rbuf, sizeof rbuf, 0);
    if (n < 0 && (errno == EWOULDBLOCK || errno == EAGAIN))
    {
      return true;
    }
    if (n <= 0)
    {
      if (n == 0)
      {
        LOGI(kTag, "client disconnected");
      }
      else
      {
        LOGI(kTag, "client recv error errno %d", errno);
      }
      close_client();
      q.clear();
      return false;
    }
    total += static_cast<std::size_t>(n);
    for (ssize_t i = 0; i < n && !s_closing; ++i)
    {
      std::uint8_t reply[telnetlog::kReplyMax];
      std::size_t reply_len = 0;
      const telnetlog::InputEvent ev = s_nvt.feed(rbuf[i], reply, reply_len);
      // Replies and echo go straight to the socket in the CLU; a full buffer drops them.
      out_append(reply, reply_len);
      handle_input_event(ev, q);
    }
  }
  return true;
}

// Encodes queued log entries into the output buffer while it has room above kOutReserve; an entry is removed once
// all of it is encoded.  Nothing new after the log shell ended.  Grenton task.
void fill_from_queue(telnetlog::Queue &q)
{
  while (!s_closing)
  {
    s_out.compact();
    // encode() needs two free bytes below the reserve to make progress.
    if (s_out.free_space() < kOutReserve + 2)
    {
      return;
    }
    const std::string_view entry = q.front();
    if (entry.empty())
    {
      return;
    }
    s_out.commit(s_nvt.encode(entry, s_entry_pos, s_out.tail(), s_out.free_space() - kOutReserve));
    if (s_entry_pos >= entry.size())
    {
      q.pop();
      s_entry_pos = 0;
    }
  }
}

// Sends the output buffer until it is empty or the socket is full (the first refused send starts the send
// timeout).  false (client closed, queue cleared, logged) on a send error.  Grenton task.
bool flush_out(telnetlog::Queue &q, std::uint32_t now)
{
  if (s_out.flush(s_client_fd, now) != telnet_socket::OutBuf::Flush::Error)
  {
    return true;
  }
  LOGI(kTag, "client send error errno %d", errno);
  close_client();
  q.clear();
  return false;
}

// Closes the listener when open (a connection waiting in its backlog is reset by the stack).  Grenton task.
void close_listener()
{
  if (s_listen_fd >= 0)
  {
    close(s_listen_fd);
    s_listen_fd = -1;
    LOGD(kTag, "listener closed");
  }
  s_listen_failed = false;
}

// Opens the listener while the socket budget rule wants it (logging on, no client) and closes it otherwise; a failed
// open counts for the dashboard and is retried only once cfg::kGrentonTelnetListenRetryMs passed.  Grenton task.
void update_listener(std::uint32_t now, bool logging_on)
{
  if (!socket_budget::telnet_listener_wanted(logging_on, s_client_fd >= 0))
  {
    close_listener();
    return;
  }
  if (s_listen_fd >= 0)
  {
    return;
  }
  if (s_listen_failed && !ms_clock::reached(now, s_listen_retry_at))
  {
    return;
  }
  s_listen_fd = telnet_socket::open_listener(kTelnetPort, !s_listen_failed, kTag);
  s_listen_failed = s_listen_fd < 0;
  s_listen_retry_at = now + cfg::kGrentonTelnetListenRetryMs;
  if (s_listen_failed)
  {
    sockets::failed(sockets::Service::TelnetLog);
  }
}

} // namespace

// One pass of the telnet server from the grenton task loop: closes the client when logging was turned off, keeps the
// listener open only while logging is on and no client is connected, accepts a new client (then closes the
// listener), feeds received bytes to the session, sends the queued log entries, ends the session after the closing
// text, and drops a client that takes no data for kSendTimeoutMs.
void telnet_step(std::uint32_t now)
{
  Runtime &rt = runtime();
  telnetlog::Queue &q = rt.telnet;
  if (rt.work == nullptr)
  {
    return;
  }
  s_out.attach(rt.work->telnet_out, kOutCap);

  const bool logging_on = q.enabled();
  if (s_client_fd >= 0 && !logging_on)
  {
    LOGI(kTag, "logging off, client closed");
    close_client();
    q.clear();
  }
  update_listener(now, logging_on);
  if (s_listen_fd >= 0)
  {
    accept_client(q);
    // One socket per port: the listener closes while the client is served.
    if (s_client_fd >= 0)
    {
      close_listener();
    }
  }
  if (s_client_fd < 0)
  {
    // Without a client the log task of the CLU prints to nobody: the entries are dropped.
    q.clear();
    return;
  }

  if (!read_client(q))
  {
    return;
  }
  fill_from_queue(q);
  if (!flush_out(q, now))
  {
    return;
  }

  if (s_closing && !s_out.pending())
  {
    LOGI(kTag, "client closed after the log shell ended");
    close_client();
    q.clear();
    return;
  }

  // Send timeout: the client takes no data for kSendTimeoutMs.
  if (s_out.stall_at() != 0 && now - s_out.stall_at() >= telnetlog::kSendTimeoutMs)
  {
    LOGW(kTag, "client send timeout, dropping");
    q.clear();
    close_client();
    s_stalls += 1;
  }
}

// True while the listener is open (dashboard).
bool telnet_listening()
{
  return s_listen_fd >= 0;
}

// True while a client is connected (dashboard).
bool telnet_has_client()
{
  return s_client_fd >= 0;
}

// Clients dropped after the send timeout since start (dashboard).
std::uint32_t telnet_stalls()
{
  return s_stalls;
}

} // namespace grenton::internal

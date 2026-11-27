// Telnet server of the CLU service shell port 24: one session at a time like the production CLU (F-101), with one
// socket per port (operator 2026-10-15, lwIP socket budget in app_config.h, docs/odstepstwa.md I-21): the listener is
// open while no client is served and closed during a session, so a second client is refused by the TCP stack (the CLU
// keeps it in the listen backlog, F-101); after the session the listener reopens.  A new client gets the option
// offers and "Login:".  The session opens with the CLU option offers of the NVT layer (lib/proto/telnet_log
// telnet_nvt.h, F-85), and the received characters drive the login and the shell of lib/proto/telnet_shell
// (shell_session.h) with the command table of the CLU (data from shell_provider.h); every character is echoed, the
// password too (F-101).  The login and password come only from SECRET_TELNET_SHELL_LOGIN and
// SECRET_TELNET_SHELL_PASSWORD of src/app/grenton_secrets.h; without them every login is refused.  Input is fed one
// byte at a time, only while the output buffer has room for the longest one-call reply and no command streams its
// output; a streaming command runs at most cfg::kGrentonTelnetShellStepsPerPass steps per pass while the buffer has
// room for a step.  With `msg_debug on` the frames of the grenton task are printed into the session output while it
// has room for the whole block.  The session ends on a failed read (the CLU table has no `exit`) or when the client
// takes no data for kSendTimeoutMs (the send timeout of the CLU telnet server); there is no idle timeout and no login
// limit (F-101).  The session and its output buffer are one block of this module (PSRAM first), taken at the first
// pass, not part of the grenton workspace.  Grenton task only; the module state below is touched by the grenton task
// only.

#include "grenton/proto/telnet/telnet_shell_server.h"

#include "grenton/script/script.h"
#include "grenton/script/shell/shell_provider.h"
#include "grenton/proto/telnet/telnet_socket.h"
#include "shell_msg_debug.h"

#include <cerrno>
#include <new>
#include <string_view>
#include <sys/socket.h>
#include <unistd.h>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/sockets.h"
#include "socket_budget.h"
#include "shell_session.h"
#include "telnet_log.h"
#include "telnet_nvt.h"

// Grenton factory constants and the telnet port 24 login: src/app/grenton_secrets.h (in the repository, operator
// 2026-10-13).
#if __has_include("app/grenton_secrets.h")
#include "app/grenton_secrets.h"
#include "ms_clock.h"
#endif
#ifndef SECRET_TELNET_SHELL_LOGIN
#define SECRET_TELNET_SHELL_LOGIN ""
#endif
#ifndef SECRET_TELNET_SHELL_PASSWORD
#define SECRET_TELNET_SHELL_PASSWORD ""
#endif

namespace grenton::internal
{
namespace
{

// CLU 5.13.02 fact: the service shell port (telnet-commands.md, Telnetd_shell_template).
constexpr std::uint16_t kShellPort = 24;
constexpr const char *kTag = "telnet24";
// CLU 5.13.02 fact: TELNETSRV_task sets OPT_SEND_TIMEOUT (3) to 5000 ms on the listening socket (dump 0xc681c..
// 0xc6832, F-101); RTCS drops a connection whose send does not complete in that time.
constexpr std::uint32_t kSendTimeoutMs = 5000;
constexpr std::size_t kOutCap = cfg::kGrentonTelnetShellOutBytes;
// Free output room needed before the next input byte is fed: the longest one-call reply, each character at most
// doubled by the encoding, plus the prompt and the echo of a line end.
constexpr std::size_t kReadReserve = 2 * telnetshell::kSyncOutputMax + 2 * telnetshell::kPromptMax + 8;
// Free output room needed for one step of a streaming command (encoded).
constexpr std::size_t kStepReserve = 2 * telnetshell::kStepOutputMax + 2 * telnetshell::kPromptMax;
static_assert(kOutCap >= kReadReserve + kStepReserve, "port 24 output buffer below the reply bounds");
// Received bytes held until the session takes them (one recv() at a time).
constexpr std::size_t kRxHold = 64;

constexpr telnetshell::Credentials kCredentials{SECRET_TELNET_SHELL_LOGIN, SECRET_TELNET_SHELL_PASSWORD};

int s_listen_fd = -1;
int s_client_fd = -1;
// A failed listener open is logged once and retried after cfg::kGrentonTelnetListenRetryMs.
bool s_listen_failed = false;
std::uint32_t s_listen_retry_at = 0;
// The missing credentials are logged once per start (the dashboard shows the state).
bool s_creds_reported = false;
// `msg_debug` switch (UDPs_debug of the CLU): off at start.
bool s_msg_debug = false;

// Session state and its output (raw replies and encoded text waiting for send()): one block, PSRAM first.
struct ShellWork
{
  std::uint8_t out[kOutCap]{};
  telnetshell::Session session{};
};
ShellWork *s_work = nullptr;
// The block could not be allocated (logged once; the next pass tries again).
bool s_work_failed = false;

telnetlog::Nvt s_nvt;
telnet_socket::OutBuf s_out;
// Session in s_work, set by telnet_shell_step before any other function here runs.
telnetshell::Session *s_session = nullptr;
// Bytes received and not yet fed to the session ([s_rx_pos, s_rx_len) of s_rx).
std::uint8_t s_rx[kRxHold];
std::size_t s_rx_len = 0;
std::size_t s_rx_pos = 0;

// Output writer of the session: the text goes through the NVT encoding into the output buffer, one CLU write per
// byte (the CLU shell prints through MQX printf, so every CR goes out as CR NUL; telnetlog::WriteUnit).
void write_text(void *, std::string_view text)
{
  telnet_socket::append_encoded(s_out, s_nvt, text, telnetlog::WriteUnit::Byte);
}

// Closes the client socket (if any), the session, its output and the held input.
void close_client()
{
  s_session->close();
  s_rx_len = 0;
  s_rx_pos = 0;
  if (s_client_fd >= 0)
  {
    close(s_client_fd);
    s_client_fd = -1;
  }
  s_out.reset();
}

// Accepts the waiting connection when no client is served; it becomes the client and gets the option offers and the
// "Login:" prompt.  Grenton task.
void accept_client()
{
  if (s_client_fd >= 0)
  {
    return;
  }
  std::uint32_t ip = 0;
  std::uint16_t port = 0;
  const int new_fd = telnet_socket::accept_peer(s_listen_fd, ip, port, kTag);
  if (new_fd < 0)
  {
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
  s_out.append(open_bytes, n);
  s_session->open(kCredentials, telnetshell::Output{write_text, nullptr});
}

// Feeds one received byte: negotiation replies and the echo go out raw (the password is echoed too, F-101); the
// delivered character, AYT and failed reads go to the session.  Grenton task.
void feed_byte(std::uint8_t byte)
{
  std::uint8_t reply[telnetlog::kReplyMax];
  std::size_t reply_len = 0;
  const telnetlog::InputEvent ev = s_nvt.feed(byte, reply, reply_len);
  std::uint8_t c = 0;
  const bool has_char = s_nvt.delivered(c);
  const bool line_end = has_char && (c == '\r' || c == '\n');
  s_out.append(reply, reply_len);
  if (line_end)
  {
    s_session->on_line_end();
  }
  else if (has_char)
  {
    s_session->on_char(c);
  }
  else if (ev == telnetlog::InputEvent::Ayt)
  {
    write_text(nullptr, telnetlog::kAytText);
  }
  else if (ev == telnetlog::InputEvent::Line || ev == telnetlog::InputEvent::End)
  {
    s_session->on_read_failed();
  }
}

// True when the session may take the next input byte: it is open, no command streams and the output has room
// for the longest reply.
bool can_feed()
{
  s_out.compact();
  return !s_session->closed() && !s_session->busy() && s_out.free_space() >= kReadReserve;
}

// Feeds held bytes while can_feed() allows; returns the number fed.  Grenton task.
std::size_t feed_held()
{
  std::size_t fed = 0;
  while (s_rx_pos < s_rx_len && can_feed())
  {
    feed_byte(s_rx[s_rx_pos++]);
    fed += 1;
  }
  return fed;
}

// Feeds the held bytes, then receives more while the session takes them, at most cfg::kGrentonTelnetRxPerStep bytes
// per pass.  false (client closed, logged) when the client disconnected or the read failed.  Grenton task.
bool read_client()
{
  std::size_t total = 0;
  feed_held();
  while (s_rx_pos >= s_rx_len && total < cfg::kGrentonTelnetRxPerStep && can_feed())
  {
    const ssize_t n = recv(s_client_fd, s_rx, sizeof s_rx, 0);
    if (n < 0 && (errno == EWOULDBLOCK || errno == EAGAIN))
    {
      return true;
    }
    if (n <= 0)
    {
      LOGI(kTag, n == 0 ? "client disconnected" : "client recv error");
      close_client();
      return false;
    }
    s_rx_len = static_cast<std::size_t>(n);
    s_rx_pos = 0;
    total += s_rx_len;
    feed_held();
  }
  return true;
}

// Runs steps of a streaming command while the output has room for a step, at most
// cfg::kGrentonTelnetShellStepsPerPass per pass.  Grenton task.
void pump_session()
{
  for (std::size_t i = 0; i < cfg::kGrentonTelnetShellStepsPerPass && s_session->busy(); ++i)
  {
    s_out.compact();
    if (s_out.free_space() < kStepReserve)
    {
      return;
    }
    s_session->pump();
  }
}

// Closes the listener when open.  Grenton task.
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

// Opens the listener while no client is served and closes it during a session (one socket per port); a failed open
// counts for the dashboard and is retried only once cfg::kGrentonTelnetListenRetryMs passed.  Grenton task.
void update_listener(std::uint32_t now)
{
  if (!socket_budget::telnet_listener_wanted(true, s_client_fd >= 0))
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
  s_listen_fd = telnet_socket::open_listener(kShellPort, !s_listen_failed, kTag);
  s_listen_failed = s_listen_fd < 0;
  s_listen_retry_at = now + cfg::kGrentonTelnetListenRetryMs;
  if (s_listen_failed)
  {
    sockets::failed(sockets::Service::TelnetShell);
  }
}

// Logs once per start that logins are refused because the credentials are not set.
void report_credentials()
{
  if (!s_creds_reported && !kCredentials.configured())
  {
    LOGW(kTag, "login data not set in the image, every login refused");
  }
  s_creds_reported = true;
}

// Ends the session when it closed and its output was sent, or when the client took no data for the send timeout.
// Grenton task.
void check_session_end(std::uint32_t now)
{
  if (s_session->closed() && !s_out.pending())
  {
    LOGI(kTag, "shell ended, client closed");
    close_client();
    return;
  }
  if (s_out.stall_at() != 0 && now - s_out.stall_at() >= kSendTimeoutMs)
  {
    LOGW(kTag, "client send timeout, dropping");
    close_client();
  }
}

// Takes the session block at the first pass (PSRAM first, listed on the memory page); true when it exists.  A failed
// allocation is logged once per episode and leaves port 24 closed until a later pass gets the block.  Grenton task.
bool ensure_work()
{
  if (s_work != nullptr)
  {
    return true;
  }
  void *mem = psram::allocate(sizeof(ShellWork), "telnet shell", kTag);
  if (mem == nullptr)
  {
    if (!s_work_failed)
    {
      LOGE(kTag, "session block alloc failed (%u B): port 24 closed", static_cast<unsigned>(sizeof(ShellWork)));
      s_work_failed = true;
    }
    return false;
  }
  s_work = new (mem) ShellWork{};
  s_work_failed = false;
  return true;
}

} // namespace

// One pass of the port 24 server from the grenton task loop: keeps the listener open while no client is served,
// accepts the next client (then closes the listener), feeds received bytes to the session, runs steps of a streaming
// command, sends the output and ends the session when due.  Every socket call is non-blocking; the read and the steps
// are bounded per pass.  Nothing runs before the workspace and the session block exist.
void telnet_shell_step(std::uint32_t now)
{
  // The data provider reads the module list of the workspace.
  if (runtime().work == nullptr || !ensure_work())
  {
    return;
  }
  s_out.attach(s_work->out, kOutCap);
  s_session = &s_work->session;
  s_session->set_provider(&shell_provider());
  // One MFS current directory per volume for the shell and the TFTP names (P-43): the file store's table.
  if (runtime().files != nullptr)
  {
    s_session->share_mfs(&runtime().files->mfs_dirs());
  }
  report_credentials();

  update_listener(now);
  if (s_listen_fd >= 0)
  {
    accept_client();
    if (s_client_fd >= 0)
    {
      close_listener();
    }
  }
  if (s_client_fd < 0)
  {
    return;
  }
  if (!read_client())
  {
    return;
  }
  pump_session();
  if (s_out.flush(s_client_fd, now) == telnet_socket::OutBuf::Flush::Error)
  {
    LOGI(kTag, "client send error errno %d", errno);
    close_client();
    return;
  }
  check_session_end(now);
}

// Sets the frame debug switch.
void telnet_shell_set_msg_debug(bool on)
{
  s_msg_debug = on;
}

// The block goes through the NVT encoding (each character at most doubled), so it needs twice its size of room.
void telnet_shell_frame_debug(bool sent, const std::uint8_t *data, std::size_t len)
{
  if (!s_msg_debug || s_client_fd < 0 || s_session == nullptr || s_session->stage() != telnetshell::Stage::Shell ||
      data == nullptr)
  {
    return;
  }
  s_out.compact();
  if (s_out.free_space() < 2 * telnetshell::msg_debug_size(data, len))
  {
    return;
  }
  telnetshell::msg_debug_write(telnetshell::Output{write_text, nullptr}, sent, data, len);
}

// State of port 24 for the status snapshot.
TelnetShellState telnet_shell_state()
{
  TelnetShellState st;
  st.listening = s_listen_fd >= 0;
  st.client = s_client_fd >= 0;
  st.credentials = kCredentials.configured();
  return st;
}

} // namespace grenton::internal

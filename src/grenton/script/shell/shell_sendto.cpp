// UDP test socket of the port 24 `sendto` (see shell_sendto.h): the budget check, the PSRAM buffer with the CLU
// pattern, a non-blocking socket bound to port 0, the datagrams and the close.  Grenton task only; the state below
// is touched by that task only and lives only during one command.

#include "grenton/script/shell/shell_sendto.h"

// Arduino first: its IPAddress.h declares INADDR_NONE, which lwIP's netinet/in.h defines as a macro.
#include <Arduino.h>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/sockets.h"
#include "socket_budget.h"

namespace grenton::internal
{
namespace
{

constexpr const char *kTag = "telnet24";

int s_fd = -1;
std::uint8_t *s_buf = nullptr;
std::uint32_t s_len = 0;

} // namespace

// Limits, budget, buffer, socket, non-blocking mode and bind, in that order; every failure releases what was taken.
telnetshell::SendtoOpen shell_udp_open(std::uint32_t length, std::uint32_t count)
{
  shell_udp_close();
  const bool allowed = socket_budget::shell_udp_allowed(sockets::used(sockets::Service::ModbusTcp),
                                                         cfg::kModbusTcpSocketsMax);
  if (length == 0 || length > cfg::kShellSendtoMaxLength || count > telnetshell::kSendtoCountMax || !allowed)
  {
    LOGI(kTag, "sendto refused: length %u count %u, socket %s", static_cast<unsigned>(length),
         static_cast<unsigned>(count), allowed ? "free" : "not free");
    return telnetshell::SendtoOpen::NoResources;
  }
  s_buf = static_cast<std::uint8_t *>(psram::allocate(length));
  s_fd = s_buf != nullptr ? socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP) : -1;
  if (s_fd < 0)
  {
    LOGW(kTag, "sendto: no %s (errno %d)", s_buf == nullptr ? "buffer" : "socket", errno);
    sockets::failed(sockets::Service::TelnetShell);
    shell_udp_close();
    return telnetshell::SendtoOpen::NoResources;
  }
  sockets::opened(sockets::Service::TelnetShell);
  telnetshell::sendto_payload(s_buf, length);
  s_len = length;
  sockaddr_in local{};
  local.sin_family = AF_INET;
  local.sin_port = 0;
  local.sin_addr.s_addr = htonl(INADDR_ANY);
  const int flags = fcntl(s_fd, F_GETFL, 0);
  if (flags < 0 || fcntl(s_fd, F_SETFL, flags | O_NONBLOCK) < 0 ||
      bind(s_fd, reinterpret_cast<const sockaddr *>(&local), sizeof local) != 0)
  {
    LOGW(kTag, "sendto: bind failed errno %d", errno);
    shell_udp_close();
    return telnetshell::SendtoOpen::BindFailed;
  }
  return telnetshell::SendtoOpen::Ok;
}

// Non-blocking sendto(); a full queue or another error drops the datagram (the CLU ignores the result too).
void shell_udp_send(std::uint32_t ip, std::uint16_t port)
{
  if (s_fd < 0 || s_buf == nullptr)
  {
    return;
  }
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_port = htons(port);
  to.sin_addr.s_addr = htonl(ip);
  sendto(s_fd, s_buf, s_len, 0, reinterpret_cast<const sockaddr *>(&to), sizeof to);
}

// Socket first, then the buffer.
void shell_udp_close()
{
  if (s_fd >= 0)
  {
    close(s_fd);
    s_fd = -1;
    sockets::closed(sockets::Service::TelnetShell);
  }
  psram::release(s_buf);
  s_buf = nullptr;
  s_len = 0;
}

} // namespace grenton::internal

// UDP socket helpers of the grenton module (grenton task only): opening the non-blocking sockets of the Grenton
// protocol and TFTP, sealing a frame with the current key and IV (UDPs_WrapCryptedSend), sending it on the route of its
// request (UDP, or the TCP channel through grenton/proto/tcp), the own-address rule of req:/resp: frames, tracing the
// peer of a received datagram and the `msg_debug` print of every sealed frame.  The frame handlers in
// src/grenton/proto/udp/ and the task loop use them.

#include "grenton/internal/runtime.h"

#include <Arduino.h>
#include <esp_heap_caps.h>

#include <cerrno>
#include <cstring>
#include <arpa/inet.h>
#include <fcntl.h>
#include <optional>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "core/heap_timing.h"
#include "core/log.h"
#include "core/psram.h"
#include "grenton/proto/tcp/tcp.h"
#include "grenton/proto/telnet/telnet_shell_server.h"
#include "tcp_channel.h"
#include "udp_dispatch.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";

// Sets one int socket option to 1; a failure is logged with errno (the socket stays usable, only that
// option is missing).  Grenton task.
void enable_option(int fd, std::uint16_t port, int option, const char *name)
{
  const int yes = 1;
  if (setsockopt(fd, SOL_SOCKET, option, &yes, sizeof yes) != 0)
  {
    LOGW(kTag, "socket %u: %s failed errno %d", static_cast<unsigned>(port), name, errno);
  }
}

// Switches `fd` to non-blocking mode.  false (logged with errno) when the flags cannot be read or set:
// a blocking socket would stop the grenton task in recvfrom() until a datagram came (Z-103).
bool set_non_blocking(int fd, std::uint16_t port)
{
  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
  {
    LOGE(kTag, "socket %u: non-blocking mode failed errno %d", static_cast<unsigned>(port), errno);
    return false;
  }
  return true;
}
} // namespace

// Seals `plain` with the current key and IV into `out` (`cap` bytes).  true with `len` = ciphertext bytes;
// false when there is no key store or the crypto layer refuses (buffer too small, AES error), `len` then unchanged.
// With `msg_debug on` the plain frame goes to the port 24 session first, like UDPs_WrapCryptedSend prints it before
// it encrypts.  Grenton task.
bool seal_bytes(std::span<const std::uint8_t> plain, std::uint8_t *out, std::size_t cap, std::size_t &len)
{
  Runtime &rt = runtime();
  if (rt.keys == nullptr)
  {
    return false;
  }
  // The port 24 console exists only with Lua (scripts/build/features.py "lua").
  if constexpr (board::kFeatures.lua)
  {
    telnet_shell_frame_debug(true, plain.data(), plain.size());
  }
  const proto::CryptResult sealed = rt.keys->seal(rt.aes, plain, std::span<std::uint8_t>(out, cap));
  if (sealed.status != proto::CryptStatus::Ok)
  {
    return false;
  }
  len = sealed.size;
  return true;
}

// Opens a non-blocking UDP socket bound to `port` on every interface, with address reuse and broadcast.
// Returns the descriptor, or -1 when the socket, the non-blocking mode or the bind fails (a failed socket() or bind()
// is logged only with `log_failure`, so a caller that retries logs once); the caller shows -1 on the dashboard (udp /
// tftp_listen false).  Grenton task: UDP at start, TFTP when its window opens.
int open_udp(std::uint16_t port, bool log_failure)
{
  const int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (fd < 0)
  {
    if (log_failure)
    {
      LOGW(kTag, "socket %u failed errno %d", static_cast<unsigned>(port), errno);
    }
    return -1;
  }
  enable_option(fd, port, SO_REUSEADDR, "SO_REUSEADDR");
  enable_option(fd, port, SO_BROADCAST, "SO_BROADCAST");
  // A socket that stayed blocking is closed and reported, never used (Z-103).
  if (!set_non_blocking(fd, port))
  {
    close(fd);
    return -1;
  }
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) != 0)
  {
    if (log_failure)
    {
      LOGW(kTag, "bind %u failed errno %d", static_cast<unsigned>(port), errno);
    }
    close(fd);
    return -1;
  }
  return fd;
}

// Sends `len` bytes of `data` to `to`.  true only when the whole datagram went out; errno tells the
// cause otherwise (kept for the caller).  Every result goes to the failed-send counter of the workspace
// (dashboard udp_send_failed): the first failure of a burst is logged with errno and the internal RAM figures
// (errno 12 = no Wi-Fi TX buffer in internal RAM, 0.2.6 board log), the end of a burst once with its size, so a
// burst of failures never floods the log (CLAUDE.md 5).  ENOMEM (full Wi-Fi TX queue) is retried up to
// cfg::kUdpSendRetries times, cfg::kUdpSendRetryDelayMs apart, before the send counts; only the final result is
// counted and logged, never a single retry (0.2.11).  Grenton task.
bool send_to(int fd, const sockaddr_in &to, const std::uint8_t *data, std::size_t len)
{
  bool ok = false;
  int err = 0;
  for (std::uint8_t retries = 0;; ++retries)
  {
    const ssize_t n = sendto(fd, data, len, 0, reinterpret_cast<const sockaddr *>(&to), sizeof to);
    ok = n >= 0 && static_cast<std::size_t>(n) == len;
    err = errno;
    if (ok || !task_loop::should_retry_send(err, retries, cfg::kUdpSendRetries))
    {
      break;
    }
    // The Wi-Fi task drains its TX queue within a few ms; waiting lets it make room for this datagram.
    vTaskDelay(pdMS_TO_TICKS(cfg::kUdpSendRetryDelayMs));
  }
  // Timed walk of the internal heap for the failure log (heap_timing.h).
  static heap_timing::Site s_site{"udp send"};
  Runtime &rt = runtime();
  if (rt.work == nullptr)
  {
    return ok;
  }
  switch (rt.work->udp_send.on_send(ok))
  {
  case task_loop::SendNote::FirstFailure:
    LOGW(kTag, "udp send failed errno %d (%u B); internal free %u B, largest %u B", err, static_cast<unsigned>(len),
         static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
         static_cast<unsigned>(heap_timing::largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, s_site)));
    break;
  case task_loop::SendNote::Recovered:
    LOGI(kTag, "udp send recovered after %lu failures", static_cast<unsigned long>(rt.work->udp_send.burst()));
    break;
  case task_loop::SendNote::None:
    break;
  }
  // The log call may change errno; the caller still reads the cause of this send.
  errno = err;
  return ok;
}

// Sends sealed bytes on the route.  UDP: from the Grenton socket to the peer (counted by send_to); nothing to
// 0.0.0.0, the sender a TCP frame leaves (the CLU sends there and the frame is lost).  TcpIn: to the client of the
// slot without blocking (a refused answer is dropped and counted, I-22).  TcpOut: nothing, the CLU answers a frame of
// its outgoing link through tcp_send_req(ip 0), which ends in UDP to 0.0.0.0.  false when nothing went out.  Grenton
// task.
bool send_route(const Route &route, const std::uint8_t *data, std::size_t len)
{
  if (route.kind == RouteKind::TcpIn)
  {
    return tcp::send_incoming(route.slot, data, len);
  }
  if (route.kind == RouteKind::TcpOut || proto::tcp::udp_destination_lost(ntohl(route.peer.sin_addr.s_addr)))
  {
    LOGT(kTag, "answer to 0.0.0.0 not sent");
    return false;
  }
  const int fd = runtime().udp_fd;
  if (fd < 0)
  {
    return false;
  }
  return send_to(fd, route.peer, data, len);
}

// Seals `text` with the current key and IV and sends it on `route`; a seal failure is traced, a send failure
// counted by send_to() (the protocol has no answer to a lost frame).  Grenton task.
void send_frame(const Route &route, std::string_view text)
{
  std::uint8_t cipher[256];
  std::size_t len = 0;
  const auto bytes = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t *>(text.data()), text.size());
  if (!seal_bytes(bytes, cipher, sizeof cipher, len))
  {
    LOGT(kTag, "seal failed");
    return;
  }
  send_route(route, cipher, len);
}

// The panel's current address in host order (rt.ip); 0 while it has none.  Grenton task.
std::uint32_t own_ip()
{
  in_addr addr{};
  return inet_aton(runtime().ip, &addr) != 0 ? ntohl(addr.s_addr) : 0u;
}

// UDPs_SendResp / UDPs_SendReq: a req: or resp: frame to the panel's own address is neither sent nor executed.
// true when `route` points there (traced).  Grenton task.
bool to_own_address(const Route &route)
{
  if (!proto::own_address(ntohl(route.peer.sin_addr.s_addr), own_ip()))
  {
    return false;
  }
  LOGT(kTag, "req/resp to own address not sent");
  return true;
}

// Seals the resp:/req: frame `plain` into `cipher` (`cap` bytes) and sends it on `route`, unless the route is the
// panel's own address.  Grenton task.
void send_resp_bytes(const Route &route, std::span<const std::uint8_t> plain, std::uint8_t *cipher, std::size_t cap)
{
  if (to_own_address(route))
  {
    return;
  }
  std::size_t len = 0;
  if (seal_bytes(plain, cipher, cap, len))
  {
    send_route(route, cipher, len);
  }
}

// Block of one frame (PSRAM first); a refused block is counted and logged once per burst with the free internal RAM.
std::uint8_t *take_frame_block(std::size_t bytes, const char *what)
{
  auto *block = static_cast<std::uint8_t *>(psram::allocate(bytes));
  Runtime &rt = runtime();
  if (rt.work == nullptr)
  {
    return block;
  }
  switch (rt.work->frame_memory.on_send(block != nullptr))
  {
  case task_loop::SendNote::FirstFailure:
    LOGW(kTag, "no memory for %s (%u B); internal free %u B", what, static_cast<unsigned>(bytes),
         static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
    break;
  case task_loop::SendNote::Recovered:
    LOGI(kTag, "frame memory available again after %lu refusals",
         static_cast<unsigned long>(rt.work->frame_memory.burst()));
    break;
  case task_loop::SendNote::None:
    break;
  }
  return block;
}

// "resp:<panel ip>:<session>:<result>" in a block of this answer only (Z-515: no workspace buffer), sent by
// send_resp_bytes(); nothing when the frame does not fit or there is no block (counted).  Grenton task.
void send_resp(const Route &route, std::uint32_t session, std::string_view result)
{
  if (runtime().work == nullptr)
  {
    return;
  }
  // The frame holds the value of at most kReqResultCap (F-32) plus the "resp:<ip>:<session>:" head.
  constexpr std::size_t kHead = kRespFrameCap - engine::kReqResultCap;
  const std::size_t plain_cap = (result.size() < engine::kReqResultCap ? result.size() : engine::kReqResultCap) + kHead;
  const std::size_t cipher_cap = plain_cap + proto::kAesBlock;
  const psram::Array<std::uint8_t> block(take_frame_block(plain_cap + cipher_cap, "a resp: answer"));
  if (!block)
  {
    return;
  }
  std::uint8_t *plain = block.get();
  std::uint8_t *cipher = plain + plain_cap;
  const std::optional<std::size_t> n =
      proto::build_resp(runtime().ip, session, result, std::span<std::uint8_t>(plain, plain_cap));
  if (!n)
  {
    return;
  }
  send_resp_bytes(route, std::span<const std::uint8_t>(plain, *n), cipher, cipher_cap);
}

// Traces a received datagram: `what` (socket kind), its size and the sender address and port.  Grenton task.
void log_peer(const char *what, const sockaddr_in &from, int bytes)
{
  const std::uint32_t ip = ntohl(from.sin_addr.s_addr);
  LOGT(kTag, "%s %d B from %u.%u.%u.%u:%u", what, bytes, static_cast<unsigned>((ip >> 24) & 0xffu),
       static_cast<unsigned>((ip >> 16) & 0xffu), static_cast<unsigned>((ip >> 8) & 0xffu),
       static_cast<unsigned>(ip & 0xffu), static_cast<unsigned>(ntohs(from.sin_port)));
}

} // namespace grenton::internal

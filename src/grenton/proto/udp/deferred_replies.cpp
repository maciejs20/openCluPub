// Delayed Grenton UDP answers (grenton task only): the discovery answer armed by req_discovery_clu and
// resp_refresh_modules armed by req_refresh_modules, sent from the task loop when due to the shared control target.
// Before each the CLU runs create_config_file, so CONFIG.JSON and CONFIG.TXT are written first (F-102).  The
// discovery answer is printed to the port 24 session with `msg_debug on` (its plain text before it is sealed).

#include "grenton/internal/runtime.h"

#include <cerrno>
#include <netinet/in.h>
#include <optional>

#include "core/log.h"
#include "grenton/proto/telnet/telnet_shell_server.h"
#include "udp_dispatch.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";

// msg_debug of the discovery answer: its plain text before it is sealed (proto::PlainHook).  Grenton task.
void debug_sent(void *, std::span<const std::uint8_t> plain)
{
  // The port 24 console exists only with Lua (scripts/build/features.py "lua").
  if constexpr (board::kFeatures.lua)
  {
    telnet_shell_frame_debug(true, plain.data(), plain.size());
  }
}

} // namespace

// Writes the config files, then builds the discovery answer (Grenton key, IV of this moment), sends it to the
// control target and switches to the private key and discovery IV whether or not the send worked, like the CLU,
// which ignores the send result (FUN_000c3438, N:144959).  Grenton task, when rt.pending is due.
void flush_discovery()
{
  Runtime &rt = runtime();
  if (!rt.pending.armed)
  {
    return;
  }
  rt.pending.armed = false;
  if (rt.keys == nullptr)
  {
    return;
  }
  write_config_files();
  std::uint8_t packet[proto::kDiscoveryResponseCipher];
  const std::optional<std::size_t> len =
      rt.keys->discovery_answer(rt.aes, rt.sn, rt.report_mac, packet, proto::PlainHook{&debug_sent, nullptr});
  // No prepared answer only when the key store was rebuilt (new Secret Key) after the request: nothing to send and
  // no key switch.
  if (!len)
  {
    return;
  }
  const Route route{RouteKind::Udp, -1, rt.control_peer};
  if (send_route(route, packet, *len))
  {
    const std::uint32_t ip = ntohl(rt.control_peer.sin_addr.s_addr);
    LOGT(kTag, "discovery sent %u B to %u.%u.%u.%u:%u", static_cast<unsigned>(*len), static_cast<unsigned>(ip >> 24),
         static_cast<unsigned>((ip >> 16) & 0xffu), static_cast<unsigned>((ip >> 8) & 0xffu),
         static_cast<unsigned>(ip & 0xffu), static_cast<unsigned>(ntohs(rt.control_peer.sin_port)));
  }
  else
  {
    LOGW(kTag, "discovery send failed errno %d", errno);
  }
  rt.keys->after_discovery_sent();
  publish_status();
}

// Writes the config files, then sends resp_refresh_modules with the current openClu address and session 0, sealed
// with the current key, as a broadcast to 255.255.255.255 and the port of the control target (FUN_000c34d4,
// N:144996).  Grenton task, when rt.refresh_modules fires.
void flush_refresh_modules()
{
  Runtime &rt = runtime();
  if (rt.keys == nullptr)
  {
    return;
  }
  write_config_files();
  char text[proto::kRefreshReplyText];
  proto::format_refresh_modules_reply(text, sizeof text, rt.ip);
  Route route{RouteKind::Udp, -1, rt.control_peer};
  route.peer.sin_addr.s_addr = htonl(INADDR_BROADCAST);
  send_frame(route, text);
  LOGT(kTag, "refresh_modules reply");
}

} // namespace grenton::internal

// Remote call to another CLU, the same for both engines (UDPs_SendReq, F-33): "req:<ip>:<session>:<body>" framed by
// the shared core (clu_engine_core remote_call.h), sealed with the current key and sent over the QoS link when the
// CLU object's QoS allows it, else by UDP; not sent to the panel's own address.  Grenton task only.

#include "grenton/internal/runtime.h"

#include <arpa/inet.h>

#include <span>

#include "grenton_frames.h"
#include "remote_call.h"

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "grenton/proto/tcp/tcp.h"

namespace grenton::internal
{

namespace
{
constexpr const char *kTag = "clu";

// Counts a remote request that did not fit the frame (saturating); logs only the first one.
void count_remote_too_long(Runtime &rt, unsigned bytes)
{
  const bool first = rt.remote_too_long == 0;
  if (rt.remote_too_long < 0xFFFFu)
  {
    rt.remote_too_long = static_cast<std::uint16_t>(rt.remote_too_long + 1u);
  }
  if (first)
  {
    LOGW(kTag, "remote req too long (%u B)", bytes);
  }
}

} // namespace

// Sends "req:<ip>:<session>:<body>" sealed with the current key to `ip`, over the QoS link when `qos` is 1 and the
// link takes it at once, else by UDP.  A call to the panel's own address is not sent and nothing runs it; true is
// returned like the CLU returns the session, so the caller's wait ends by session life (OnNoResponse, rule of
// UDPs_SendReq).  False when nothing could be sent (no socket or key store, frame too long, no block for the frame).
bool send_remote_call(std::uint32_t ip, std::uint32_t session, const char *body, std::uint8_t qos)
{
  Runtime &rt = runtime();
  if (rt.udp_fd < 0 || body == nullptr || rt.keys == nullptr || rt.work == nullptr)
  {
    return false;
  }
  Route route{};
  route.peer.sin_family = AF_INET;
  route.peer.sin_port = htons(cfg::kGrentonUdpPort);
  route.peer.sin_addr.s_addr = htonl(ip);
  if (to_own_address(route))
  {
    return true;
  }
  // The frame text and its ciphertext (one datagram each) are one block of this send only (Z-515); without it the call
  // is not sent and counted (take_frame_block).
  const psram::Array<std::uint8_t> block(take_frame_block(2 * kDatagram, "an execute to another CLU"));
  if (!block)
  {
    return false;
  }
  char *text = reinterpret_cast<char *>(block.get());
  std::uint8_t *cipher = block.get() + kDatagram;
  // One limit for the text: the longest plain text whose padded ciphertext still fits one datagram.
  constexpr std::size_t kPlainMax = proto::max_sealable_plain(kDatagram);
  const runtime::remote_call::Framed framed = runtime::remote_call::frame_req(rt.ip, session, body, text, kDatagram,
                                                                             kPlainMax);
  if (!framed.fits)
  {
    count_remote_too_long(rt, static_cast<unsigned>(framed.len));
    return false;
  }
  std::size_t len = 0;
  const auto plain = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t *>(text), framed.len);
  // The length fits, so a refusal here is a missing key store or an AES error, not a too long call.
  if (!seal_bytes(plain, cipher, kDatagram, len))
  {
    return false;
  }
  // UDPs_SendReq: with QoS 1 and the link to that CLU up the call goes over TCP; otherwise, or when the link does not
  // take it at once (I-22), by UDP.  A failed UDP send is counted and logged once per burst by send_to() (dashboard
  // udp_send_failed).
  if (tcp::send_qos(ip, qos, cipher, len))
  {
    return true;
  }
  send_route(route, cipher, len);
  return true;
}

} // namespace grenton::internal

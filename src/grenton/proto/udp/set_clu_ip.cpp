// Handler of req_set_clu_ip (grenton task only, called by handle_frame()): OM sets the panel address.
// The decision (apply in "clu" mode, reject otherwise - A-25) is grenton_ip::om_ip_logic (D-06, F-68, R17); this
// file parses the frame like the CLU (FUN_0008e622 type 8), makes the sender the shared control target, reads the
// network state and, like the CLU (N:144560-144610, R18), binds first: the net task binds the address while the UDP
// frames wait, then the settings are saved and resp_set_clu_ip goes to the control target with the bound address;
// a failed or late bind saves nothing and answers with the current address.

#include "copy_bounded.h"
#include "grenton/internal/runtime.h"

#include <Arduino.h>

#include <cerrno>
#include <cstring>
#include <optional>

#include "core/config_store.h"
#include "core/log.h"
#include "core/psram.h"
#include "grenton/proto/udp/frame_handlers.h"
#include "grenton_ip.h"
#include "net/net.h"
#include "net/volatile_bind.h"
#include "udp_dispatch.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";

// Logged once per run without an address; cleared when an address is there again. Grenton task only.
bool s_logged_no_ip = false;

// Returns the DHCP lease of the station from `net_st`; invalid without a usable mask.
grenton_ip::Lease lease_from(const net::Status &net_st)
{
  grenton_ip::Lease lease;
  lease.valid = proto::set_clu_ip_lease_valid(net_st.uplink_up, net_st.mask);
  if (lease.valid)
  {
    core_text::copy_bounded(lease.addr, net_st.ip, sizeof(lease.addr) - 1);
    core_text::copy_bounded(lease.mask, net_st.mask, sizeof(lease.mask) - 1);
    core_text::copy_bounded(lease.gw, net_st.gw, sizeof(lease.gw) - 1);
    core_text::copy_bounded(lease.dns1, net_st.dns1, sizeof(lease.dns1) - 1);
    core_text::copy_bounded(lease.dns2, net_st.dns2, sizeof(lease.dns2) - 1);
  }
  return lease;
}

// Saves a bound address (only ip_mode and om_ip_*) to the settings like IParams_Write after the CLU bind and tells
// PendingIp; a failed save turns rt.om_ip_result into StoreFailed (the address stays bound).  Grenton task.
void store_applied(const grenton_ip::OmIpDecision &decision)
{
  Runtime &rt = runtime();
  JsonDocument patch(psram::json());
  patch["ip_mode"] = settings::kIpModeClu;
  patch["om_ip_addr"] = static_cast<const char *>(decision.patch_om_ip_addr);
  patch["om_ip_mask"] = static_cast<const char *>(decision.patch_om_ip_mask);
  patch["om_ip_gw"] = static_cast<const char *>(decision.patch_om_ip_gw);
  patch["om_ip_dns1"] = static_cast<const char *>(decision.patch_om_ip_dns1);
  patch["om_ip_dns2"] = static_cast<const char *>(decision.patch_om_ip_dns2);
  const auto store_result = config_store::update(patch.as<JsonObjectConst>(),
                                                   settings::SaveSource::Automatic);
  if (!store_result.ok())
  {
    LOGE(kTag, "set_clu_ip: config_store::update failed: %s", settings::error_message(store_result.validation.error));
    rt.om_ip_result = grenton_ip::OmIpResult::StoreFailed;
    rt.pending_ip.on_result(grenton_ip::OmIpResult::StoreFailed, nullptr, static_cast<uint32_t>(millis()));
    return;
  }
  // PendingIp now waits for the net task to confirm the address.
  rt.pending_ip.on_result(grenton_ip::OmIpResult::Applied, decision.patch_om_ip_addr, static_cast<uint32_t>(millis()));
  std::snprintf(rt.ip, sizeof rt.ip, "%s", rt.pending_ip.ip());
  LOGI(kTag, "set_clu_ip: OM address bound and saved");
}

// Host-order value of the address text `text` (0 when it does not parse).
std::uint32_t host_addr(const char *text)
{
  std::uint32_t value = 0;
  return settings::parse_ipv4(text, value) ? value : 0;
}

// Records the decision in the runtime; an applied address goes to the net task for the bind (true: the answer waits
// for it), a rejection is logged.  A bind the net task cannot take (one still running) counts as a failed bind.
// Grenton task.
bool start_decision(const grenton_ip::OmIpDecision &decision, std::uint32_t now)
{
  Runtime &rt = runtime();
  rt.om_ip_result = decision.result;
  rt.om_ip_result_set = true;
  if (decision.result != grenton_ip::OmIpResult::Applied)
  {
    // A rejection clears PendingIp's wait.
    rt.pending_ip.on_result(decision.result, nullptr, now);
    LOGW(kTag, "set_clu_ip rejected: %s", proto::om_ip_reject_reason(decision.result));
    return false;
  }
  if (!net::request_om_bind(host_addr(decision.patch_om_ip_addr), host_addr(decision.patch_om_ip_mask),
                            host_addr(decision.patch_om_ip_gw)))
  {
    rt.om_ip_result = grenton_ip::OmIpResult::BindFailed;
    rt.pending_ip.on_result(rt.om_ip_result, nullptr, now);
    LOGW(kTag, "set_clu_ip: net bind busy");
    return false;
  }
  rt.work->set_clu_ip = decision;
  rt.work->set_clu_ip_wait.start(now);
  LOGI(kTag, "set_clu_ip: binding %s", decision.patch_om_ip_addr);
  return true;
}

// Current address of the panel from a fresh network snapshot (station, else AP, else rt.ip).  Grenton task.
const char *current_address(net::Status &net_st)
{
  net_st = net::status();
  return proto::set_clu_ip_current_ip(net_st.uplink_up, net_st.ip, net_st.ap_active, net_st.ap_ip,
                                      runtime().ip);
}

// true – a reply address exists; without one the miss is logged once per run. Grenton task.
bool have_reply_address(const char *reply_addr)
{
  if (reply_addr == nullptr || reply_addr[0] == '\0')
  {
    if (!s_logged_no_ip)
    {
      s_logged_no_ip = true;
      LOGW(kTag, "set_clu_ip: no IP address available for reply frame");
    }
    return false;
  }
  s_logged_no_ip = false;
  return true;
}

// Builds, seals with the current key and sends resp_set_clu_ip with `reply_addr` to the control target
// (FUN_000c3618).  A seal failure and a send failure are logged apart (Z-102: errno only means something after
// sendto).  Nothing is sent when the frame cannot be built.  The status is published by the caller.  Grenton task.
void send_reply(const char *reply_addr)
{
  Runtime &rt = runtime();
  std::uint8_t built[80];
  const std::optional<std::size_t> n = proto::build_resp_set_clu_ip(rt.sn, reply_addr, built);
  if (!n)
  {
    return;
  }
  std::uint8_t out[128];
  std::size_t len = 0;
  if (!seal_bytes(std::span<const std::uint8_t>(built, *n), out, sizeof out, len))
  {
    LOGW(kTag, "set_clu_ip reply not sealed");
    return;
  }
  if (!send_route(Route{RouteKind::Udp, -1, rt.control_peer}, out, len))
  {
    LOGW(kTag, "set_clu_ip reply failed errno %d", errno);
    return;
  }
  LOGT(kTag, "set_clu_ip reply with %s", reply_addr);
}

} // namespace

// Handles req_set_clu_ip: every parsed frame makes its sender the control target, also one for another serial number
// (the CLU sets DiscoveryIP/Port before the SN check, N:144500-144560); only a frame with this panel's serial number
// goes on.  Grenton task, from handle_frame().
void handle_set_clu_ip(const FrameContext &ctx)
{
  Runtime &rt = runtime();
  const std::optional<proto::SetCluIpRequest> parsed = proto::parse_set_clu_ip(ctx.text);
  if (!parsed)
  {
    LOGT(kTag, "set_clu_ip ignored");
    return;
  }
  rt.control_peer = ctx.route.peer;
  if (parsed->sn != rt.sn)
  {
    LOGT(kTag, "set_clu_ip for %08lx ignored", static_cast<unsigned long>(parsed->sn));
    return;
  }
  char ip[proto::kIpv4TextCap];
  char gateway[proto::kIpv4TextCap] = {};
  proto::format_ipv4(parsed->ip, ip);
  // A gateway of 0 (none in the frame) leaves the gateway to the lease (D-06).
  if (parsed->gateway != 0)
  {
    proto::format_ipv4(parsed->gateway, gateway);
  }
  LOGT(kTag, "set_clu_ip -> %s (gw %s)", ip, gateway[0] != '\0' ? gateway : "-");
  // The requested address is kept for the dashboard (F-68).
  std::snprintf(rt.om_req_ip, sizeof rt.om_req_ip, "%s", ip);
  net::Status net_st;
  const char *cur_ip = current_address(net_st);
  const grenton_ip::Lease lease = lease_from(net_st);
  const settings::Settings cfg = config_store::get();
  const bool waits = start_decision(grenton_ip::om_ip_logic(ip, gateway, lease, cfg), millis());
  // The decision changed the dashboard state: publish it on every path, also when no reply can be sent (Z-101).
  publish_status();
  if (waits)
  {
    return;
  }
  // F-68: a rejection answers at once with the current address.
  const char *reply_addr = grenton_ip::reply_ip(rt.om_ip_result, ip, cur_ip);
  if (have_reply_address(reply_addr))
  {
    send_reply(reply_addr);
  }
}

// Answers the waiting req_set_clu_ip with the current address (after a bind or a failure), when there is one.
// Grenton task.
static void reply_current()
{
  net::Status net_st;
  const char *cur_ip = current_address(net_st);
  if (have_reply_address(cur_ip))
  {
    send_reply(cur_ip);
  }
}

// Follows the bind of an applied req_set_clu_ip: Bound saves the settings and answers with the bound address,
// Failed and TimedOut answer with the current address (nothing saved), a late bind is saved without an answer.
// Grenton task, every loop pass.
void step_set_clu_ip_bind(std::uint32_t now)
{
  Runtime &rt = runtime();
  if (rt.work == nullptr || !rt.work->set_clu_ip_wait.active())
  {
    return;
  }
  grenton_ip::BindProgress progress = grenton_ip::BindProgress::Running;
  const net::OmBindProgress net_progress = net::om_bind_progress();
  if (net_progress == net::OmBindProgress::Done)
  {
    progress = grenton_ip::BindProgress::Done;
  }
  else if (net_progress == net::OmBindProgress::Failed || net_progress == net::OmBindProgress::Idle)
  {
    progress = grenton_ip::BindProgress::Failed;
  }
  const grenton_ip::BindStep step = rt.work->set_clu_ip_wait.step(progress, now);
  if (step == grenton_ip::BindStep::Wait || step == grenton_ip::BindStep::LateFailed)
  {
    return;
  }
  if (step == grenton_ip::BindStep::Bound || step == grenton_ip::BindStep::LateBound)
  {
    rt.om_ip_result = grenton_ip::OmIpResult::Applied;
    store_applied(rt.work->set_clu_ip);
  }
  else
  {
    rt.om_ip_result = grenton_ip::OmIpResult::BindFailed;
    rt.pending_ip.on_result(rt.om_ip_result, nullptr, now);
    LOGW(kTag, "set_clu_ip: bind %s", step == grenton_ip::BindStep::TimedOut ? "timed out" : "failed");
  }
  publish_status();
  if (step != grenton_ip::BindStep::LateBound)
  {
    reply_current();
  }
}

// True while a req_set_clu_ip holds the UDP frames for its bind.  Grenton task.
bool set_clu_ip_holds_frames()
{
  const Runtime &rt = runtime();
  return rt.work != nullptr && rt.work->set_clu_ip_wait.holds_frames();
}

} // namespace grenton::internal

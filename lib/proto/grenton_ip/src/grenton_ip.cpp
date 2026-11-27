// IP address from Object Manager (req_set_clu_ip, D-06, F-68): the apply/reject decision, the reply address, the wait
// for the bind, the pending-address state machine and the comparison with the address in om.lua (see grenton_ip.h).
// Pure logic, tested natively.

#include "grenton_ip.h"

#include <cstdio>
#include <cstring>

namespace grenton_ip
{

namespace
{

// Copies `src` into `dst` (cut to the array size, always terminated); null gives an empty text.
template <size_t N> void copy_ip(char (&dst)[N], const char *src)
{
  if (src == nullptr)
  {
    dst[0] = '\0';
    return;
  }
  std::strncpy(dst, src, N - 1);
  dst[N - 1] = '\0';
}

// Gateway text of `ip_text` the CLU uses when the frame has none: x.y.z.1 (`(ip & 0xffffff00) + 1`, N:144570); empty
// when the address does not parse.
void default_gateway(const char *ip_text, char (&dst)[16])
{
  uint32_t ip = 0;
  dst[0] = '\0';
  if (!settings::parse_ipv4(ip_text, ip))
  {
    return;
  }
  const uint32_t gw = (ip & 0xffffff00u) + 1u;
  std::snprintf(dst, sizeof dst, "%u.%u.%u.%u", static_cast<unsigned>(gw >> 24),
                static_cast<unsigned>((gw >> 16) & 0xffu), static_cast<unsigned>((gw >> 8) & 0xffu),
                static_cast<unsigned>(gw & 0xffu));
}

// True when `ip_text` is the network or broadcast address of the mask `mask_text` (or either does not parse).
bool network_or_broadcast(const char *ip_text, const char *mask_text)
{
  uint32_t ip_num = 0;
  uint32_t mask_num = 0;
  if (!settings::parse_ipv4(ip_text, ip_num) || !settings::parse_ipv4(mask_text, mask_num))
  {
    return true;
  }
  const uint32_t host = ip_num & ~mask_num;
  return host == ~mask_num || host == 0;
}

} // namespace

// Decides what to do with the address OM sent: applied only in ip_mode "clu" with a valid lease and a valid
// address (A-25); returns the result and the settings patch (address, current mask, frame gateway or x.y.z.1, lease
// DNS servers).
OmIpDecision om_ip_logic(const char *ip_from_frame, const char *gw_from_frame, const Lease &lease,
                         const settings::Settings &cfg)
{
  OmIpDecision d;
  if (std::strcmp(cfg.ip_mode, settings::kIpModeClu) != 0)
  {
    d.result = OmIpResult::IgnoredMode;
    return d;
  }
  // Without the current mask the address cannot be bound (A-25).
  if (!lease.valid)
  {
    d.result = OmIpResult::NoLease;
    return d;
  }
  if (!settings::ipv4_valid(ip_from_frame, settings::Ipv4Check::StrictAddr, false) ||
      network_or_broadcast(ip_from_frame, lease.mask))
  {
    d.result = OmIpResult::Invalid;
    return d;
  }
  copy_ip(d.patch_om_ip_addr, ip_from_frame);
  copy_ip(d.patch_om_ip_mask, lease.mask);
  if (gw_from_frame != nullptr && gw_from_frame[0] != '\0')
  {
    copy_ip(d.patch_om_ip_gw, gw_from_frame);
  }
  else
  {
    default_gateway(ip_from_frame, d.patch_om_ip_gw);
  }
  copy_ip(d.patch_om_ip_dns1, lease.dns1);
  // A second DNS of 0.0.0.0 in the lease is stored as an empty text.
  if (lease.dns2[0] != '\0' && std::strcmp(lease.dns2, "0.0.0.0") != 0)
  {
    copy_ip(d.patch_om_ip_dns2, lease.dns2);
  }
  d.result = OmIpResult::Applied;
  return d;
}

// Address of resp_set_clu_ip: the new address when applied, otherwise the current one (F-68); never null.
const char *reply_ip(OmIpResult result, const char *new_ip, const char *current_ip)
{
  if (result == OmIpResult::Applied)
  {
    return (new_ip != nullptr) ? new_ip : "";
  }
  return (current_ip != nullptr) ? current_ip : "";
}

// Follows the net bind of an applied req_set_clu_ip (transition table in grenton_ip.h).
BindStep OmBindWait::step(BindProgress p, uint32_t now_ms)
{
  if (state_ == State::Idle)
  {
    return BindStep::Wait;
  }
  const bool late = state_ == State::Late;
  if (p == BindProgress::Done)
  {
    state_ = State::Idle;
    return late ? BindStep::LateBound : BindStep::Bound;
  }
  if (p == BindProgress::Failed)
  {
    state_ = State::Idle;
    return late ? BindStep::LateFailed : BindStep::Failed;
  }
  if (!late && now_ms - started_at_ >= timeout_ms_)
  {
    state_ = State::Late;
    return BindStep::TimedOut;
  }
  return BindStep::Wait;
}

// Result of req_set_clu_ip: Applied starts waiting for net to show `new_ip`; any other result ends a wait and leaves
// the announced address as it is.
void PendingIp::on_result(OmIpResult result, const char *new_ip, uint32_t now_ms)
{
  mismatch_ = IpMismatch::None;
  if (result == OmIpResult::Applied)
  {
    copy_ip(ip_, new_ip);
    copy_ip(pending_ip_, new_ip);
    state_ = PendingIpState::Waiting;
    started_at_ = now_ms;
  }
  else
  {
    // The announced address stays; on_net_ip() brings the current one.
    state_ = PendingIpState::Idle;
    pending_ip_[0] = '\0';
  }
}

// Feeds the address the network now has: confirms a waiting address when it matches, reports a timeout
// (with or without a network address) after the wait; while idle copies the network address.
void PendingIp::on_net_ip(const char *net_ip, uint32_t now_ms)
{
  if (state_ == PendingIpState::Waiting)
  {
    if (net_ip != nullptr && net_ip[0] != '\0' && std::strcmp(net_ip, pending_ip_) == 0)
    {
      state_ = PendingIpState::Idle;
      pending_ip_[0] = '\0';
      mismatch_ = IpMismatch::None;
      return;
    }
    if (now_ms - started_at_ >= timeout_ms_)
    {
      const bool has_net = net_ip != nullptr && net_ip[0] != '\0';
      mismatch_ = has_net ? IpMismatch::Timeout : IpMismatch::TimeoutNoNet;
      state_ = PendingIpState::Idle;
      pending_ip_[0] = '\0';
      // Without a net address the announced one stays as it was.
      if (has_net)
      {
        copy_ip(ip_, net_ip);
      }
      return;
    }
    return;
  }
  if (net_ip != nullptr && net_ip[0] != '\0')
  {
    copy_ip(ip_, net_ip);
  }
}

// Integration switched off: forgets the waiting and confirmed address and the mismatch.
void PendingIp::on_disable()
{
  state_ = PendingIpState::Idle;
  pending_ip_[0] = '\0';
  ip_[0] = '\0';
  mismatch_ = IpMismatch::None;
}

// Compares the address of OBJECT:new(0, ip, ...) with openClu's address: no CLU address, no openClu address, equal or
// different.
CluIpCompare compare_clu_ip(const char *clu_ip, const char *panel_ip)
{
  if (clu_ip == nullptr || clu_ip[0] == '\0')
  {
    return CluIpCompare::NoCluIp;
  }
  if (panel_ip == nullptr || panel_ip[0] == '\0' || std::strcmp(panel_ip, "0.0.0.0") == 0)
  {
    return CluIpCompare::PanelUnknown;
  }
  return std::strcmp(clu_ip, panel_ip) == 0 ? CluIpCompare::Match : CluIpCompare::Differ;
}

// Which log line a change of the comparison needs: a new mismatch, a restored match, or none.
CluIpLog clu_ip_log(CluIpCompare prev, CluIpCompare next)
{
  if (next == prev)
  {
    return CluIpLog::None;
  }
  if (next == CluIpCompare::Differ)
  {
    return CluIpLog::Mismatch;
  }
  // A match after the start (without an earlier mismatch) is not worth a line.
  if (prev == CluIpCompare::Differ && next == CluIpCompare::Match)
  {
    return CluIpLog::Restored;
  }
  return CluIpLog::None;
}

} // namespace grenton_ip

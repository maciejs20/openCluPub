// Pure decisions of the Grenton UDP frame handler (see udp_dispatch.h): datagram gate, frame kind →
// handler table, log labels, silence rules and reply texts. Mirrors the decisions firmware makes in
// src/grenton/proto/udp/ so they are covered by native tests.

#include "udp_dispatch.h"

#include <cstdio>
#include <cstring>

#include "ms_clock.h"

namespace grenton::proto
{
namespace
{

// One row of the frame kind table: handler and log label.
struct FrameRow
{
  FrameType type;
  FrameHandler handler;
  const char *label;
};

// Frame kinds openClu handles; every other kind has no handler and the label "other".
constexpr FrameRow kFrames[] = {
    {FrameType::Resp, FrameHandler::Resp, "resp"},
    {FrameType::ReqDiscoveryClu, FrameHandler::Discovery, "discovery"},
    {FrameType::ReqSetCluIp, FrameHandler::SetCluIp, "set_clu_ip"},
    {FrameType::ReqSetKey, FrameHandler::SetKey, "set_key"},
    {FrameType::ReqStartFtp, FrameHandler::StartFtp, "start_ftp"},
    {FrameType::ReqTftpStop, FrameHandler::TftpStop, "tftp_stop"},
    {FrameType::ReqReset, FrameHandler::Reset, "reset"},
    {FrameType::ReqRefreshModules, FrameHandler::RefreshModules, "refresh_modules"},
    {FrameType::ReqRefreshConfig, FrameHandler::RefreshConfig, "refresh_config"},
    {FrameType::ReqDiagnosticRefresh, FrameHandler::DiagnosticRefresh, "diagnostic"},
    {FrameType::ReqCheckAlive, FrameHandler::CheckAlive, "check_alive"},
    {FrameType::Req, FrameHandler::Req, "req"},
    {FrameType::ReqGetMeasurementKey, FrameHandler::MeasurementKey, "get_measurementkey"},
    {FrameType::ReqDiagnosticPack, FrameHandler::DiagnosticPack, "diagnostic_pack"},
};

// Returns the table row of `type`, nullptr when the kind is not in the table.
const FrameRow *find_row(FrameType type)
{
  for (const FrameRow &row : kFrames)
  {
    if (row.type == type)
    {
      return &row;
    }
  }
  return nullptr;
}

// true – `text` is non-null and non-empty.
bool has_text(const char *text)
{
  return text != nullptr && text[0] != '\0';
}

} // namespace

// Checks in order: integration on with keys, workspace, opened, allowed by phase, not ignored.
FrameGate gate_frame(const GateInput &in)
{
  if (!in.enabled || !in.has_keys)
  {
    return FrameGate::IntegrationOff;
  }
  if (!in.has_workspace)
  {
    return FrameGate::NoWorkspace;
  }
  if (!in.opened)
  {
    return FrameGate::NotOpened;
  }
  if (in.rejected)
  {
    return FrameGate::Rejected;
  }
  if (in.ignored)
  {
    return FrameGate::Ignored;
  }
  return FrameGate::Handle;
}

// Looks the kind up in the frame table.
FrameHandler handler_for(FrameType type)
{
  const FrameRow *row = find_row(type);
  return row != nullptr ? row->handler : FrameHandler::None;
}

// Looks the kind up in the frame table.
const char *frame_label(FrameType type)
{
  const FrameRow *row = find_row(type);
  return row != nullptr ? row->label : "other";
}

// Plain comparison with the current address, as the CLU compares with UDPS_MYIPADDR.
bool own_address(std::uint32_t dest, std::uint32_t own)
{
  return dest == own;
}

// Station, then AP, then openClu's address (F-68).
const char *set_clu_ip_current_ip(bool uplink_up, const char *sta_ip, bool ap_active, const char *ap_ip,
                                  const char *panel_ip)
{
  const char *cur = uplink_up ? sta_ip : (ap_active ? ap_ip : nullptr);
  if (has_text(cur))
  {
    return cur;
  }
  return (has_text(panel_ip) && std::strcmp(panel_ip, "0.0.0.0") != 0) ? panel_ip : nullptr;
}

// Connected with a real mask.
bool set_clu_ip_lease_valid(bool uplink_up, const char *mask)
{
  return uplink_up && has_text(mask) && std::strcmp(mask, "0.0.0.0") != 0;
}

// Fixed log words per result.
const char *om_ip_reject_reason(grenton_ip::OmIpResult result)
{
  switch (result)
  {
  case grenton_ip::OmIpResult::IgnoredMode:
    return "mode not clu";
  case grenton_ip::OmIpResult::NoLease:
    return "no DHCP lease";
  case grenton_ip::OmIpResult::Invalid:
    return "invalid address";
  default:
    return "store failed";
  }
}

// Only a pair that differs from the NVS copy is written (flash wear); the CLU writes it every time.
StartFtpStep start_ftp_step(PersistNeed need)
{
  return need == PersistNeed::Needed ? StartFtpStep::StoreThenStart : StartFtpStep::Start;
}

// The flag follows the last write attempt.
bool key_store_failed_after(StartFtpStep step, bool stored, bool was_failed)
{
  return step == StartFtpStep::StoreThenStart ? !stored : was_failed;
}

// UDPs_SendStartFtpResponse with 1 or 0.
const char *tftp_stop_reply(bool running)
{
  return running ? "resp:OK" : "resp:ERROR";
}

// OK only once the TFTP socket listens; OM sends its RRQ about 1 ms after the reply.
const char *start_ftp_reply(bool socket_open)
{
  return socket_open ? "resp:OK" : "resp:ERROR";
}

// A start_ftp while the server runs does not restart the count (F-71).
bool tftp_clock_starts(bool tftp_active)
{
  return !tftp_active;
}

// Writes "resp_reset:<ip>".
void format_reset_reply(char *out, std::size_t cap, const char *ip)
{
  std::snprintf(out, cap, "resp_reset:%s", ip);
}

// Writes "resp_refresh_modules:<ip>:00000000" (session 0).
void format_refresh_modules_reply(char *out, std::size_t cap, const char *ip)
{
  std::snprintf(out, cap, "resp_refresh_modules:%s:00000000", ip);
}

// Writes "resp_refresh_config:<ip>:00000000" (session 0).
void format_refresh_config_reply(char *out, std::size_t cap, const char *ip)
{
  std::snprintf(out, cap, "resp_refresh_config:%s:00000000", ip);
}

// Writes "resp_diagnostic_refresh:<session>:SUCCESS", or "ERROR:2" when the file was not written.
void format_diagnostic_reply(char *out, std::size_t cap, std::uint32_t session, bool written)
{
  std::snprintf(out, cap, "resp_diagnostic_refresh:%08lx:%s", static_cast<unsigned long>(session),
                written ? "SUCCESS" : "ERROR:2");
}

// Writes "resp_check_alive:<session>".
void format_check_alive_reply(char *out, std::size_t cap, std::uint32_t session)
{
  std::snprintf(out, cap, "resp_check_alive:%08lx", static_cast<unsigned long>(session));
}

// Writes "resp_diagnostic_pack:<session>:" (empty body like the CLU).
void format_diagnostic_pack_reply(char *out, std::size_t cap, std::uint32_t session)
{
  std::snprintf(out, cap, "resp_diagnostic_pack:%08lx:", static_cast<unsigned long>(session));
}

// Writes "resp_get_measurementkey:<session>:<key or nil>".
void format_measurement_key_reply(char *out, std::size_t cap, std::uint32_t session, const char *key)
{
  std::snprintf(out, cap, "resp_get_measurementkey:%08lx:%s", static_cast<unsigned long>(session),
                has_text(key) ? key : "nil");
}

// Parse, scripts, workspace, then the VM state: an open VM evaluates only once ready (OnInit confirmed, F-43).
ReqRoute route_req(bool parsed, bool scripts_loaded, bool has_workspace, bool lua_open, bool vm_ready)
{
  if (!parsed || !scripts_loaded || !has_workspace)
  {
    return ReqRoute::Drop;
  }
  if (lua_open)
  {
    return vm_ready ? ReqRoute::Eval : ReqRoute::Drop;
  }
  return ReqRoute::Fallback;
}

// Exact "checkAlive()" only.
void req_fallback_result(std::string_view body, std::uint32_t sn, char *out, std::size_t cap)
{
  if (body == "checkAlive()")
  {
    std::snprintf(out, cap, "%08lx", static_cast<unsigned long>(sn));
  }
  else
  {
    std::snprintf(out, cap, "nil");
  }
}

// Pending wins over value.
ReqOutcome req_outcome(bool pending, bool value)
{
  if (pending)
  {
    return ReqOutcome::Defer;
  }
  return value ? ReqOutcome::Answer : ReqOutcome::Reject;
}

// Changes only to a different text.
bool req_note_changes_on_reject(const char *note, const char *diag)
{
  return std::strcmp(note, diag) != 0;
}

// Clears only a non-empty note.
bool req_note_clears_on_answer(const char *note)
{
  return note[0] != '\0';
}

// Reopen when closed and the retry time is reached.
bool udp_reopen_due(bool open, std::uint32_t now, std::uint32_t retry_at)
{
  return !open && ms_clock::reached(now, retry_at);
}

// NotOpened and Rejected only.
FrameDrop frame_drop_counter(FrameGate fate)
{
  switch (fate)
  {
  case FrameGate::NotOpened:
    return FrameDrop::NotOpened;
  case FrameGate::Rejected:
    return FrameDrop::Rejected;
  default:
    return FrameDrop::None;
  }
}

// Defer while a slot is free.
ReqDefer req_defer_step(bool free_slot)
{
  return free_slot ? ReqDefer::Defer : ReqDefer::QueueFull;
}

} // namespace grenton::proto

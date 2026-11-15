#pragma once

// Pure decisions of the Grenton UDP frame handler (port 1234): whether an opened datagram is handled
// at all, which handler a frame kind goes to, which reply text is built and when the panel stays
// silent. Firmware (src/grenton/proto/udp/) reads its state, calls these functions and performs the
// socket, crypto, Lua and settings calls itself. No hardware, no logging; any thread, no shared state.

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "grenton_frames.h"
#include "grenton_ip.h"
#include "grenton_keys.h"

namespace grenton::proto
{

// Reply text buffer sizes of the frame handlers (the snprintf targets; a longer text is truncated).
constexpr std::size_t kResetReplyText = 40;
constexpr std::size_t kRefreshReplyText = 48;
constexpr std::size_t kDiagnosticReplyText = 48;
constexpr std::size_t kCheckAliveReplyText = 32;
// "resp_get_measurementkey:" (24) + 8-digit session + ":" + 32-character key + NUL.
constexpr std::size_t kMeasurementKeyReplyText = 72;
// "resp_diagnostic_pack:" (21) + 8-digit session + ":" + NUL.
constexpr std::size_t kDiagnosticPackReplyText = 32;

// What happens to a received datagram before its frame kind is looked at.
enum class FrameGate : std::uint8_t
{
  IntegrationOff = 0, // integration disabled or no key store: logged, dropped
  NoWorkspace,        // no work buffers: dropped silently
  NotOpened,          // no key opens the datagram: logged, dropped
  Rejected,           // the key phase forbids this frame kind: logged, dropped
  Ignored,            // the frame is marked ignored by the parser: logged, dropped
  Handle,             // goes to the handler of its kind
};

// Inputs of gate_frame(); later fields are read only when the earlier checks pass.
struct GateInput
{
  bool enabled = false;
  bool has_keys = false;
  bool has_workspace = false;
  bool opened = false;
  bool rejected = false;
  bool ignored = false;
};

// Returns the fate of a datagram, checked in the order of GateInput fields.
FrameGate gate_frame(const GateInput &in);

// Handler of an opened, accepted frame.
enum class FrameHandler : std::uint8_t
{
  None = 0, // no handler: dropped silently
  Resp,
  Discovery,
  SetCluIp,
  SetKey,
  StartFtp,
  TftpStop,
  Reset,
  RefreshModules,
  RefreshConfig,
  DiagnosticRefresh,
  CheckAlive,
  Req,
  MeasurementKey,
  DiagnosticPack,
  Count,
};

// Returns the handler of a frame kind (None for kinds the panel does not answer).
FrameHandler handler_for(FrameType type);

// Returns the short English name of a frame kind for the log ("other" for unnamed kinds).
const char *frame_label(FrameType type);

// true: `dest` is the panel's own current address (both host order): like UDPs_SendReq / UDPs_SendResp
// (5.15.24 N:145179, N:145252) a req: or resp: frame to it is not sent and nothing executes it (useful-source.c:11539).
bool own_address(std::uint32_t dest, std::uint32_t own);

// Address the set_clu_ip handler reports when OM's address is not applied: the station address when
// connected, else the AP address when active, else the panel address unless it is empty or
// "0.0.0.0"; nullptr when none. An empty station/AP address falls back to the panel address too.
const char *set_clu_ip_current_ip(bool uplink_up, const char *sta_ip, bool ap_active, const char *ap_ip,
                                  const char *panel_ip);

// true – the station has a DHCP lease usable for OM's address: connected and a mask that is neither
// empty nor "0.0.0.0".
bool set_clu_ip_lease_valid(bool uplink_up, const char *mask);

// Log reason of a rejected set_clu_ip ("store failed" for every other result).
const char *om_ip_reject_reason(grenton_ip::OmIpResult result);

// What req_start_ftp does with the key before it starts TFTP and answers resp:OK.
enum class StartFtpStep : std::uint8_t
{
  Start = 0,     // nothing to store (the current key is not the project key, or NVS holds the pair already)
  StoreThenStart, // the pair goes to NVS first; a failed write is logged and shown, TFTP starts anyway
};

// Returns the start_ftp step for the key store's persistence need.
StartFtpStep start_ftp_step(PersistNeed need);

// New value of the dashboard flag "the project key could not be stored": unchanged when nothing was stored,
// otherwise true exactly when the write failed.
bool key_store_failed_after(StartFtpStep step, bool stored, bool was_failed);

// Answer of req_tftp_stop: "resp:OK" when TFTP ran (TFTPSRV_stop 0), "resp:ERROR" when it did not (0x1141,
// N:144470-144490).
const char *tftp_stop_reply(bool running);

// Reply to req_start_ftp after the TFTP server start: "resp:OK" when its socket is open, "resp:ERROR" when not – the
// CLU answers after TFTPSRV_init (UDPs_SendStartFtpResponse(false) on failure).
const char *start_ftp_reply(bool socket_open);

// true – the TFTP 120 s count starts now: only when the server is not running already (F-71).
bool tftp_clock_starts(bool tftp_active);

// Reply texts; each writes a NUL-terminated (possibly truncated) text into `out` of `cap` bytes.
// "resp_reset:<ip>"
void format_reset_reply(char *out, std::size_t cap, const char *ip);
// "resp_refresh_modules:<ip>:00000000"
void format_refresh_modules_reply(char *out, std::size_t cap, const char *ip);
// "resp_refresh_config:<ip>:00000000"
void format_refresh_config_reply(char *out, std::size_t cap, const char *ip);
// "resp_diagnostic_refresh:<session %08lx>:SUCCESS", or ":ERROR:2" when m:DIAGNOSTIC_PACK.JSON could not be
// written (diagnosticPackRefresh dump:387256, F-102).
void format_diagnostic_reply(char *out, std::size_t cap, std::uint32_t session, bool written);
// "resp_check_alive:<session %08lx>"
void format_check_alive_reply(char *out, std::size_t cap, std::uint32_t session);
// "resp_get_measurementkey:<session %08lx>:<key>", or "nil" in place of an empty or null key
// (FUN_000c2606, 5.15.24 N:144308; text "nil" img:0xc26b4).
void format_measurement_key_reply(char *out, std::size_t cap, std::uint32_t session, const char *key);
// "resp_diagnostic_pack:<session %08lx>:" with an empty body: diagnosticPackReq builds the JSON but sends a fresh
// zeroed message buffer (5.13.02 useful-source.c:13753-13780, 5.15.24 N:157262-157300; operator 2026-10-14 N4).
void format_diagnostic_pack_reply(char *out, std::size_t cap, std::uint32_t session);

// Route of a req: frame.
enum class ReqRoute : std::uint8_t
{
  Drop = 0, // unparsable, scripts not loaded, no workspace or VM not ready (before ONINIT_CFM): silence, no log
  Fallback, // Lua VM missing or closed: fixed answer from req_fallback_result()
  Eval,     // body runs in the Lua VM
};

// Returns the route of a req: frame, checked in argument order.  vm_ready (OnInit confirmed, F-43) counts only
// with lua_open: an open VM before ONINIT_CFM drops the frame ("CLU is not ready. Skip UDP call", dump:377033).
ReqRoute route_req(bool parsed, bool scripts_loaded, bool has_workspace, bool lua_open, bool vm_ready);

// Answer without a Lua VM: the serial number as %08lx for exactly "checkAlive()", "nil" otherwise.
void req_fallback_result(std::string_view body, std::uint32_t sn, char *out, std::size_t cap);

// What happens after a Lua evaluation.
enum class ReqOutcome : std::uint8_t
{
  Defer = 0, // the function waits: the answer goes out later from a deferred slot
  Reject,    // error or result that does not fit: no answer (F-31)
  Answer,    // value: answer now
};

// Returns the outcome for an evaluation result that is pending or a value (neither = error).
ReqOutcome req_outcome(bool pending, bool value);

// true – the Grenton UDP socket (port 1234) is opened again at `now`: it is not open and the retry time `retry_at`
// has come (Z-862, audit A3-10: a failed open at start no longer leaves the protocol off until a restart).  Clock
// wraps are handled by signed difference.
bool udp_reopen_due(bool open, std::uint32_t now, std::uint32_t retry_at);

// true – the dashboard note changes on a rejected req (it differs from `diag`).
bool req_note_changes_on_reject(const char *note, const char *diag);

// true – the dashboard note is cleared on an answered req (it is not empty).
bool req_note_clears_on_answer(const char *note);

// Dashboard counter a dropped frame goes to (Z-864, audit A3-02): a datagram no key opens, or a frame the key phase
// forbids; every other gate result counts nothing (integration off, no workspace, a frame the parser ignores, a
// handled frame).
enum class FrameDrop : std::uint8_t
{
  None = 0,
  NotOpened,
  Rejected,
};

// Returns the counter of the gate result `fate`.
FrameDrop frame_drop_counter(FrameGate fate);

// Dashboard note of a req: whose answer found every deferred slot used (Z-864, audit A3-08).
constexpr const char *kReqQueueFullDiag = "kolejka odpowiedzi pełna";

// What happens to a req: whose evaluation waits (Z-864, audit A3-08).
enum class ReqDefer : std::uint8_t
{
  Defer = 0, // a free slot takes the answer
  QueueFull, // no free slot: the answer is lost, counted and noted on the dashboard
};

// Returns the step for a waiting evaluation; `free_slot` true when a deferred slot is unused.
ReqDefer req_defer_step(bool free_slot);

} // namespace grenton::proto

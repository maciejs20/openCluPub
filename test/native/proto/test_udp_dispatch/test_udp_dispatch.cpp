// Tests pinning the decisions of the Grenton UDP frame handler (lib/proto/grenton_proto/udp_dispatch.h):
// datagram gate, frame kind → handler table and log labels, silence rules per frame kind, exact reply
// texts, the own-address rule of req:/resp:, req_tftp_stop and req_start_ftp, and the req: path (route, fallback
// answer, outcome, dashboard note).
// Written against the behaviour of the single handle_udp function before it was split (Z-100).
// Run: bash .claude/skills/openclu-coding/test.sh test_udp_dispatch

#include <unity.h>

#include <cstring>

#include "udp_dispatch.h"

using namespace grenton::proto;

// Unity hooks: nothing to set up.
void setUp()
{
}

// Unity hooks: nothing to tear down.
void tearDown()
{
}

// ---- gate ----------------------------------------------------------------------------------------

// Returns a gate input that passes every check.
GateInput all_pass()
{
  GateInput in;
  in.enabled = true;
  in.has_keys = true;
  in.has_workspace = true;
  in.opened = true;
  return in;
}

// Integration off or no key store: dropped first, whatever else is true.
void test_gate_integration_off()
{
  GateInput in = all_pass();
  in.enabled = false;
  TEST_ASSERT_EQUAL(FrameGate::IntegrationOff, gate_frame(in));
  in = all_pass();
  in.has_keys = false;
  in.has_workspace = false;
  TEST_ASSERT_EQUAL(FrameGate::IntegrationOff, gate_frame(in));
}

// No workspace is checked before opening.
void test_gate_no_workspace()
{
  GateInput in = all_pass();
  in.has_workspace = false;
  in.opened = false;
  TEST_ASSERT_EQUAL(FrameGate::NoWorkspace, gate_frame(in));
}

// Not opened wins over rejected and ignored.
void test_gate_not_opened()
{
  GateInput in = all_pass();
  in.opened = false;
  in.rejected = true;
  in.ignored = true;
  TEST_ASSERT_EQUAL(FrameGate::NotOpened, gate_frame(in));
}

// Rejected by phase wins over ignored.
void test_gate_rejected_before_ignored()
{
  GateInput in = all_pass();
  in.rejected = true;
  in.ignored = true;
  TEST_ASSERT_EQUAL(FrameGate::Rejected, gate_frame(in));
  in.rejected = false;
  TEST_ASSERT_EQUAL(FrameGate::Ignored, gate_frame(in));
}

// Everything passes: handled.
void test_gate_handle()
{
  TEST_ASSERT_EQUAL(FrameGate::Handle, gate_frame(all_pass()));
}

// ---- table ---------------------------------------------------------------------------------------

// Every handled kind maps to its own handler and the label used in the log.
void test_table_handled_kinds()
{
  struct Row
  {
    FrameType type;
    FrameHandler handler;
    const char *label;
  };
  const Row rows[] = {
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
      {FrameType::ReqDiagnosticPack, FrameHandler::DiagnosticPack, "diagnostic_pack"},
  };
  for (const Row &row : rows)
  {
    TEST_ASSERT_EQUAL(row.handler, handler_for(row.type));
    TEST_ASSERT_EQUAL_STRING(row.label, frame_label(row.type));
  }
}

// Kinds without a handler (answers, certificates, firmware upgrade, none) are dropped as "other".
void test_table_unhandled_kinds()
{
  const FrameType kinds[] = {FrameType::None,          FrameType::RespDiscoveryClu,  FrameType::RespSetCluIp,
                             FrameType::RespReset,     FrameType::RespCheckAlive,    FrameType::RespRefreshModules,
                             FrameType::RespRefreshConfig, FrameType::ReqCertGen,    FrameType::MonitorReqControl,
                             FrameType::ReqStartFwUpgrade, FrameType::ReqFwUpgrade,  FrameType::ReqFwUpgradeStatus};
  for (const FrameType type : kinds)
  {
    TEST_ASSERT_EQUAL(FrameHandler::None, handler_for(type));
    TEST_ASSERT_EQUAL_STRING("other", frame_label(type));
  }
}

// resp_diagnostic_pack: the session as 8 hex digits and an empty body after the last ':' (N4); truncated, still
// terminated, in a short buffer.
void test_diagnostic_pack_reply()
{
  char out[kDiagnosticPackReplyText];
  format_diagnostic_pack_reply(out, sizeof out, 0xabcdu);
  TEST_ASSERT_EQUAL_STRING("resp_diagnostic_pack:0000abcd:", out);
  format_diagnostic_pack_reply(out, sizeof out, 0xffffffffu);
  TEST_ASSERT_EQUAL_STRING("resp_diagnostic_pack:ffffffff:", out);
  char small[8];
  format_diagnostic_pack_reply(small, sizeof small, 1u);
  TEST_ASSERT_EQUAL_STRING("resp_di", small);
}

// ---- own address ---------------------------------------------------------------------------------

// A req:/resp: frame to the panel's own current address is not sent (UDPs_SendReq / UDPs_SendResp); any other
// address is.
void test_own_address()
{
  TEST_ASSERT_TRUE(own_address(0x0A000002u, 0x0A000002u));
  TEST_ASSERT_FALSE(own_address(0x0A000003u, 0x0A000002u));
  TEST_ASSERT_FALSE(own_address(0xFFFFFFFFu, 0x0A000002u));
  // Without an address of its own the CLU compares with 0 too.
  TEST_ASSERT_TRUE(own_address(0u, 0u));
}

// ---- set_clu_ip ----------------------------------------------------------------------------------

// Current address: station first, then AP, then the panel address.
void test_set_clu_ip_current_order()
{
  TEST_ASSERT_EQUAL_STRING("10.0.0.5", set_clu_ip_current_ip(true, "10.0.0.5", true, "192.168.4.1", "1.2.3.4"));
  TEST_ASSERT_EQUAL_STRING("192.168.4.1", set_clu_ip_current_ip(false, "10.0.0.5", true, "192.168.4.1", "1.2.3.4"));
  TEST_ASSERT_EQUAL_STRING("1.2.3.4", set_clu_ip_current_ip(false, "10.0.0.5", false, "192.168.4.1", "1.2.3.4"));
}

// An empty station or AP address falls back to the panel address; empty or 0.0.0.0 panel = none.
void test_set_clu_ip_current_fallback()
{
  TEST_ASSERT_EQUAL_STRING("1.2.3.4", set_clu_ip_current_ip(true, "", false, "", "1.2.3.4"));
  TEST_ASSERT_EQUAL_STRING("1.2.3.4", set_clu_ip_current_ip(false, "", true, "", "1.2.3.4"));
  TEST_ASSERT_NULL(set_clu_ip_current_ip(false, "", false, "", "0.0.0.0"));
  TEST_ASSERT_NULL(set_clu_ip_current_ip(false, "", false, "", ""));
}

// Lease: connected with a mask that is not empty and not 0.0.0.0.
void test_set_clu_ip_lease()
{
  TEST_ASSERT_TRUE(set_clu_ip_lease_valid(true, "255.255.255.0"));
  TEST_ASSERT_FALSE(set_clu_ip_lease_valid(false, "255.255.255.0"));
  TEST_ASSERT_FALSE(set_clu_ip_lease_valid(true, ""));
  TEST_ASSERT_FALSE(set_clu_ip_lease_valid(true, "0.0.0.0"));
}

// Rejection reasons as logged.
void test_set_clu_ip_reject_reason()
{
  using grenton_ip::OmIpResult;
  TEST_ASSERT_EQUAL_STRING("mode not clu", om_ip_reject_reason(OmIpResult::IgnoredMode));
  TEST_ASSERT_EQUAL_STRING("no DHCP lease", om_ip_reject_reason(OmIpResult::NoLease));
  TEST_ASSERT_EQUAL_STRING("invalid address", om_ip_reject_reason(OmIpResult::Invalid));
  TEST_ASSERT_EQUAL_STRING("store failed", om_ip_reject_reason(OmIpResult::StoreFailed));
}

// ---- start_ftp -----------------------------------------------------------------------------------

// Only a pair that differs from NVS is written; every step starts TFTP (the CLU never stays silent).
void test_start_ftp_steps()
{
  TEST_ASSERT_EQUAL(StartFtpStep::Start, start_ftp_step(PersistNeed::NotProject));
  TEST_ASSERT_EQUAL(StartFtpStep::Start, start_ftp_step(PersistNeed::Stored));
  TEST_ASSERT_EQUAL(StartFtpStep::StoreThenStart, start_ftp_step(PersistNeed::Needed));
}

// The dashboard flag follows the last write: a failure sets it and start_ftp continues, a success clears it,
// no write keeps it.
void test_key_store_failed_flag()
{
  TEST_ASSERT_TRUE(key_store_failed_after(StartFtpStep::StoreThenStart, false, false));
  TEST_ASSERT_FALSE(key_store_failed_after(StartFtpStep::StoreThenStart, true, true));
  TEST_ASSERT_TRUE(key_store_failed_after(StartFtpStep::Start, false, true));
  TEST_ASSERT_FALSE(key_store_failed_after(StartFtpStep::Start, false, false));
}

// req_tftp_stop: resp:OK when the server ran, resp:ERROR when it did not (TFTPSRV_stop 0x1141).
// req_start_ftp answers OK only with the TFTP socket open, like the CLU after TFTPSRV_init.
void test_start_ftp_reply()
{
  TEST_ASSERT_EQUAL_STRING("resp:OK", start_ftp_reply(true));
  TEST_ASSERT_EQUAL_STRING("resp:ERROR", start_ftp_reply(false));
}

// req_tftp_stop answers OK only while the server ran, ERROR otherwise (TFTPSRV_stop 0x1141).
void test_tftp_stop_reply()
{
  TEST_ASSERT_EQUAL_STRING("resp:OK", tftp_stop_reply(true));
  TEST_ASSERT_EQUAL_STRING("resp:ERROR", tftp_stop_reply(false));
}

// The 120 s count starts only when the server is not already running (F-71).
void test_tftp_clock()
{
  TEST_ASSERT_TRUE(tftp_clock_starts(false));
  TEST_ASSERT_FALSE(tftp_clock_starts(true));
}

// ---- reply texts ---------------------------------------------------------------------------------

// Exact texts in the handler buffer sizes.
void test_reply_texts()
{
  char reset[kResetReplyText];
  format_reset_reply(reset, sizeof reset, "192.168.1.20");
  TEST_ASSERT_EQUAL_STRING("resp_reset:192.168.1.20", reset);
  char modules[kRefreshReplyText];
  format_refresh_modules_reply(modules, sizeof modules, "192.168.1.20");
  TEST_ASSERT_EQUAL_STRING("resp_refresh_modules:192.168.1.20:00000000", modules);
  char config[kRefreshReplyText];
  format_refresh_config_reply(config, sizeof config, "192.168.1.20");
  TEST_ASSERT_EQUAL_STRING("resp_refresh_config:192.168.1.20:00000000", config);
  char diag[kDiagnosticReplyText];
  format_diagnostic_reply(diag, sizeof diag, 0x00ab12cdu, true);
  TEST_ASSERT_EQUAL_STRING("resp_diagnostic_refresh:00ab12cd:SUCCESS", diag);
  format_diagnostic_reply(diag, sizeof diag, 0xffffffffu, false);
  TEST_ASSERT_EQUAL_STRING("resp_diagnostic_refresh:ffffffff:ERROR:2", diag);
  char alive[kCheckAliveReplyText];
  format_check_alive_reply(alive, sizeof alive, 0xdeadbeefu);
  TEST_ASSERT_EQUAL_STRING("resp_check_alive:deadbeef", alive);
}

// The longest address (15 characters) fits every buffer without truncation.
void test_reply_texts_longest_ip()
{
  char reset[kResetReplyText];
  format_reset_reply(reset, sizeof reset, "255.255.255.255");
  TEST_ASSERT_EQUAL_STRING("resp_reset:255.255.255.255", reset);
  char modules[kRefreshReplyText];
  format_refresh_modules_reply(modules, sizeof modules, "255.255.255.255");
  TEST_ASSERT_EQUAL_STRING("resp_refresh_modules:255.255.255.255:00000000", modules);
  char config[kRefreshReplyText];
  format_refresh_config_reply(config, sizeof config, "255.255.255.255");
  TEST_ASSERT_EQUAL_STRING("resp_refresh_config:255.255.255.255:00000000", config);
}

// ---- req: ----------------------------------------------------------------------------------------

// Drop on parse, scripts or workspace; otherwise Lua state picks eval or fallback; an open VM before
// ONINIT_CFM drops (F-43).
void test_req_route()
{
  TEST_ASSERT_EQUAL(ReqRoute::Drop, route_req(false, true, true, true, true));
  TEST_ASSERT_EQUAL(ReqRoute::Drop, route_req(true, false, true, true, true));
  TEST_ASSERT_EQUAL(ReqRoute::Drop, route_req(true, true, false, true, true));
  TEST_ASSERT_EQUAL(ReqRoute::Fallback, route_req(true, true, true, false, false));
  TEST_ASSERT_EQUAL(ReqRoute::Eval, route_req(true, true, true, true, true));
  TEST_ASSERT_EQUAL(ReqRoute::Drop, route_req(true, true, true, true, false));
}

// Without Lua: serial number for exactly "checkAlive()", "nil" for anything else.
void test_req_fallback()
{
  char out[32];
  req_fallback_result("checkAlive()", 0x0fc66a28u, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("0fc66a28", out);
  req_fallback_result("checkAlive( )", 0x0fc66a28u, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("nil", out);
  req_fallback_result("", 1u, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("nil", out);
}

// Pending defers, value answers, anything else is rejected without an answer.
void test_req_outcome()
{
  TEST_ASSERT_EQUAL(ReqOutcome::Defer, req_outcome(true, false));
  TEST_ASSERT_EQUAL(ReqOutcome::Answer, req_outcome(false, true));
  TEST_ASSERT_EQUAL(ReqOutcome::Reject, req_outcome(false, false));
}

// Note: set on reject only when different; cleared on answer only when not empty.
void test_req_note()
{
  TEST_ASSERT_TRUE(req_note_changes_on_reject("", "lua error"));
  TEST_ASSERT_FALSE(req_note_changes_on_reject("lua error", "lua error"));
  TEST_ASSERT_TRUE(req_note_changes_on_reject("lua error", "too long"));
  TEST_ASSERT_TRUE(req_note_clears_on_answer("lua error"));
  TEST_ASSERT_FALSE(req_note_clears_on_answer(""));
}

// Z-862 (A3-10): the UDP socket reopens only while closed and from the retry time on (before, at, after; clock wrap).
void test_udp_reopen_due()
{
  TEST_ASSERT_FALSE(udp_reopen_due(true, 5000, 1000));
  TEST_ASSERT_FALSE(udp_reopen_due(false, 999, 1000));
  TEST_ASSERT_TRUE(udp_reopen_due(false, 1000, 1000));
  TEST_ASSERT_TRUE(udp_reopen_due(false, 1001, 1000));
  TEST_ASSERT_TRUE(udp_reopen_due(false, 5, 0xfffffff0u));
  TEST_ASSERT_FALSE(udp_reopen_due(false, 0xfffffff0u, 5));
}

// A3-02: only a datagram no key opens and a frame the key phase forbids are counted, each in its own counter.
void test_frame_drop_counter()
{
  TEST_ASSERT_EQUAL(static_cast<int>(FrameDrop::NotOpened), static_cast<int>(frame_drop_counter(FrameGate::NotOpened)));
  TEST_ASSERT_EQUAL(static_cast<int>(FrameDrop::Rejected), static_cast<int>(frame_drop_counter(FrameGate::Rejected)));
  const FrameGate others[] = {FrameGate::IntegrationOff, FrameGate::NoWorkspace, FrameGate::Ignored, FrameGate::Handle};
  for (FrameGate g : others)
  {
    TEST_ASSERT_EQUAL(static_cast<int>(FrameDrop::None), static_cast<int>(frame_drop_counter(g)));
  }
}

// A3-08: a free slot defers the answer, none loses it (counted, noted with the fixed diag text).
void test_req_defer_step()
{
  TEST_ASSERT_EQUAL(static_cast<int>(ReqDefer::Defer), static_cast<int>(req_defer_step(true)));
  TEST_ASSERT_EQUAL(static_cast<int>(ReqDefer::QueueFull), static_cast<int>(req_defer_step(false)));
  TEST_ASSERT_EQUAL_STRING("kolejka odpowiedzi pełna", kReqQueueFullDiag);
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_gate_integration_off);
  RUN_TEST(test_gate_no_workspace);
  RUN_TEST(test_gate_not_opened);
  RUN_TEST(test_gate_rejected_before_ignored);
  RUN_TEST(test_gate_handle);
  RUN_TEST(test_table_handled_kinds);
  RUN_TEST(test_table_unhandled_kinds);
  RUN_TEST(test_own_address);
  RUN_TEST(test_set_clu_ip_current_order);
  RUN_TEST(test_set_clu_ip_current_fallback);
  RUN_TEST(test_set_clu_ip_lease);
  RUN_TEST(test_set_clu_ip_reject_reason);
  RUN_TEST(test_start_ftp_steps);
  RUN_TEST(test_key_store_failed_flag);
  RUN_TEST(test_start_ftp_reply);
  RUN_TEST(test_tftp_stop_reply);
  RUN_TEST(test_tftp_clock);
  RUN_TEST(test_reply_texts);
  RUN_TEST(test_reply_texts_longest_ip);
  RUN_TEST(test_req_route);
  RUN_TEST(test_req_fallback);
  RUN_TEST(test_req_outcome);
  RUN_TEST(test_req_note);
  RUN_TEST(test_udp_reopen_due);
  RUN_TEST(test_diagnostic_pack_reply);
  RUN_TEST(test_frame_drop_counter);
  RUN_TEST(test_req_defer_step);
  return UNITY_END();
}

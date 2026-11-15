// Native tests of the Object Manager address logic (lib/proto/grenton_ip): om_ip_logic, reply_ip, OmBindWait,
// PendingIp and the om.lua address comparison.  pio test -e native
#include <unity.h>

#include <cstring>

#include "grenton_ip.h"

using grenton_ip::IpMismatch;
using grenton_ip::Lease;
using grenton_ip::OmIpDecision;
using grenton_ip::OmIpResult;
using grenton_ip::PendingIp;
using grenton_ip::PendingIpState;

namespace
{

// Settings with the given ip_mode and the other fields valid.
settings::Settings make_cfg(const char *ip_mode)
{
  settings::Settings s;
  std::strncpy(s.hostname, "panel", sizeof(s.hostname) - 1);
  std::strncpy(s.ntp_server, "pool.ntp.org", sizeof(s.ntp_server) - 1);
  std::snprintf(s.ip_mode, sizeof(s.ip_mode), "%s", ip_mode);
  return s;
}

// Valid current address parameters (lease) with the given texts.
Lease make_lease(const char *addr = "10.77.12.50", const char *mask = "255.255.255.0",
                 const char *gw = "10.77.12.1", const char *dns1 = "8.8.8.8",
                 const char *dns2 = "")
{
  Lease l;
  l.valid = true;
  std::strncpy(l.addr, addr, sizeof(l.addr) - 1);
  std::strncpy(l.mask, mask, sizeof(l.mask) - 1);
  std::strncpy(l.gw, gw, sizeof(l.gw) - 1);
  std::strncpy(l.dns1, dns1, sizeof(l.dns1) - 1);
  std::strncpy(l.dns2, dns2, sizeof(l.dns2) - 1);
  return l;
}

} // namespace

// Nothing to prepare before a test.
void setUp() {}
// Nothing to clean after a test.
void tearDown() {}

// -------------------------------------------------------------------------
// om_ip_logic: modes, address checks, gateway and DNS

// Checks: om ip grenton with lease applied.
void test_om_ip_grenton_with_lease_applied()
{
  const settings::Settings cfg = make_cfg("clu");
  const Lease lease = make_lease();
  const OmIpDecision d = grenton_ip::om_ip_logic("10.77.12.100", "10.77.12.1", lease, cfg);
  TEST_ASSERT_EQUAL(OmIpResult::Applied, d.result);
  TEST_ASSERT_EQUAL_STRING("10.77.12.100", d.patch_om_ip_addr);
  TEST_ASSERT_EQUAL_STRING("255.255.255.0", d.patch_om_ip_mask);
}

// Checks: om ip gw from frame takes priority over lease gw.
void test_om_ip_gw_from_frame_takes_priority_over_lease_gw()
{
  const settings::Settings cfg = make_cfg("clu");
  Lease lease = make_lease("10.77.12.50", "255.255.255.0", "10.77.12.1");
  const OmIpDecision d =
      grenton_ip::om_ip_logic("10.77.12.100", "10.77.12.254", lease, cfg);
  TEST_ASSERT_EQUAL(OmIpResult::Applied, d.result);
  // Brama z ramki ma pierwszeństwo
  TEST_ASSERT_EQUAL_STRING("10.77.12.254", d.patch_om_ip_gw);
}

// Checks: om ip gw from lease when frame gw empty.
void test_om_ip_gw_from_lease_when_frame_gw_empty()
{
  const settings::Settings cfg = make_cfg("clu");
  const Lease lease = make_lease("10.77.12.50", "255.255.255.0", "10.77.12.1");
  const OmIpDecision d =
      grenton_ip::om_ip_logic("10.77.12.100", /*gw_from_frame=*/"", lease, cfg);
  TEST_ASSERT_EQUAL(OmIpResult::Applied, d.result);
  // x.y.z.1 of the address (CLU rule), here the same as the lease gateway.
  TEST_ASSERT_EQUAL_STRING("10.77.12.1", d.patch_om_ip_gw);
}

// Checks: om ip static mode ignored.
void test_om_ip_static_mode_ignored()
{
  settings::Settings cfg = make_cfg("static");
  std::strncpy(cfg.ip_addr, "192.168.1.5", sizeof(cfg.ip_addr) - 1);
  std::strncpy(cfg.ip_mask, "255.255.255.0", sizeof(cfg.ip_mask) - 1);
  const Lease lease = make_lease();
  const OmIpDecision d = grenton_ip::om_ip_logic("10.77.12.100", "", lease, cfg);
  TEST_ASSERT_EQUAL(OmIpResult::IgnoredMode, d.result);
}

// Checks: om ip no lease returns no lease.
void test_om_ip_no_lease_returns_no_lease()
{
  const settings::Settings cfg = make_cfg("clu");
  Lease lease;
  lease.valid = false;
  const OmIpDecision d = grenton_ip::om_ip_logic("10.77.12.100", "", lease, cfg);
  TEST_ASSERT_EQUAL(OmIpResult::NoLease, d.result);
}

// Checks: om ip zero addr invalid.
void test_om_ip_zero_addr_invalid()
{
  const settings::Settings cfg = make_cfg("clu");
  const Lease lease = make_lease();
  const OmIpDecision d = grenton_ip::om_ip_logic("0.0.0.0", "", lease, cfg);
  TEST_ASSERT_EQUAL(OmIpResult::Invalid, d.result);
}

// Checks: om ip broadcast addr invalid.
void test_om_ip_broadcast_addr_invalid()
{
  const settings::Settings cfg = make_cfg("clu");
  const Lease lease = make_lease();
  const OmIpDecision d = grenton_ip::om_ip_logic("255.255.255.255", "", lease, cfg);
  TEST_ASSERT_EQUAL(OmIpResult::Invalid, d.result);
}

// Checks: om ip leading zeros invalid.
void test_om_ip_leading_zeros_invalid()
{
  const settings::Settings cfg = make_cfg("clu");
  const Lease lease = make_lease();
  const OmIpDecision d = grenton_ip::om_ip_logic("010.77.12.100", "", lease, cfg);
  TEST_ASSERT_EQUAL(OmIpResult::Invalid, d.result);
}

// Checks: om ip address host in slash 16 accepted.
void test_om_ip_address_host_in_slash_16_accepted()
{
  // 10.77.0.255 w masce 255.255.0.0 (/16) to poprawny adres hosta (nie rozgłoszeniowy)
  const settings::Settings cfg = make_cfg("clu");
  const Lease lease = make_lease("10.77.0.1", "255.255.0.0", "10.77.0.1");
  const OmIpDecision d = grenton_ip::om_ip_logic("10.77.0.255", "", lease, cfg);
  TEST_ASSERT_EQUAL(OmIpResult::Applied, d.result);
  TEST_ASSERT_EQUAL_STRING("10.77.0.255", d.patch_om_ip_addr);
}

// Checks: om ip broadcast in slash 24 rejected.
void test_om_ip_broadcast_in_slash_24_rejected()
{
  // 192.168.1.255 w masce 255.255.255.0 (/24) to adres rozgłoszeniowy
  const settings::Settings cfg = make_cfg("clu");
  const Lease lease = make_lease("192.168.1.10", "255.255.255.0", "192.168.1.1");
  const OmIpDecision d = grenton_ip::om_ip_logic("192.168.1.255", "", lease, cfg);
  TEST_ASSERT_EQUAL(OmIpResult::Invalid, d.result);
}

// Checks: om ip network addr in slash 24 rejected.
void test_om_ip_network_addr_in_slash_24_rejected()
{
  // 192.168.1.0 w masce 255.255.255.0 to adres sieci
  const settings::Settings cfg = make_cfg("clu");
  const Lease lease = make_lease("192.168.1.10", "255.255.255.0", "192.168.1.1");
  const OmIpDecision d = grenton_ip::om_ip_logic("192.168.1.0", "", lease, cfg);
  TEST_ASSERT_EQUAL(OmIpResult::Invalid, d.result);
}

// Checks: om ip empty dns2 stays empty.
void test_om_ip_empty_dns2_stays_empty()
{
  const settings::Settings cfg = make_cfg("clu");
  // DNS2 z dzierżawy jest puste
  const Lease lease = make_lease("10.77.12.50", "255.255.255.0", "10.77.12.1", "8.8.8.8", "");
  const OmIpDecision d =
      grenton_ip::om_ip_logic("10.77.12.100", "", lease, cfg);
  TEST_ASSERT_EQUAL(OmIpResult::Applied, d.result);
  TEST_ASSERT_EQUAL_STRING("", d.patch_om_ip_dns2);
}

// Checks: om ip zero dns2 stays empty.
void test_om_ip_zero_dns2_stays_empty()
{
  const settings::Settings cfg = make_cfg("clu");
  const Lease lease = make_lease("10.77.12.50", "255.255.255.0", "10.77.12.1", "8.8.8.8", "0.0.0.0");
  const OmIpDecision d =
      grenton_ip::om_ip_logic("10.77.12.100", "", lease, cfg);
  TEST_ASSERT_EQUAL(OmIpResult::Applied, d.result);
  TEST_ASSERT_EQUAL_STRING("", d.patch_om_ip_dns2);
}

// Checks: reply ip applied.
void test_reply_ip_applied()
{
  TEST_ASSERT_EQUAL_STRING("10.77.12.100", grenton_ip::reply_ip(OmIpResult::Applied, "10.77.12.100", "10.77.12.50"));
}

// Checks: reply ip store failed.
void test_reply_ip_store_failed()
{
  TEST_ASSERT_EQUAL_STRING("10.77.12.50", grenton_ip::reply_ip(OmIpResult::StoreFailed, "10.77.12.100", "10.77.12.50"));
}

// Checks: reply ip ignored mode.
void test_reply_ip_ignored_mode()
{
  TEST_ASSERT_EQUAL_STRING("10.77.12.50", grenton_ip::reply_ip(OmIpResult::IgnoredMode, "10.77.12.100", "10.77.12.50"));
}

// Checks: reply ip no lease.
void test_reply_ip_no_lease()
{
  TEST_ASSERT_EQUAL_STRING("192.168.4.1", grenton_ip::reply_ip(OmIpResult::NoLease, "10.77.12.100", "192.168.4.1"));
}

// Checks: reply ip invalid.
void test_reply_ip_invalid()
{
  TEST_ASSERT_EQUAL_STRING("10.77.12.50", grenton_ip::reply_ip(OmIpResult::Invalid, "invalid", "10.77.12.50"));
}

// Checks: om ip empty current ip produces empty reply.
void test_om_ip_empty_current_ip_produces_empty_reply()
{
  TEST_ASSERT_EQUAL_STRING("", grenton_ip::reply_ip(OmIpResult::StoreFailed, "10.77.12.100", ""));
  TEST_ASSERT_EQUAL_STRING("", grenton_ip::reply_ip(OmIpResult::Invalid, "10.77.12.100", nullptr));
}

// -------------------------------------------------------------------------
// PendingIp: state machine

// Checks: pending ip rejection does not set waiting.
void test_pending_ip_rejection_does_not_set_waiting()
{
  PendingIp p(5000);
  p.on_result(OmIpResult::NoLease, "", 1000);
  TEST_ASSERT_EQUAL(PendingIpState::Idle, p.state());
  TEST_ASSERT_EQUAL(IpMismatch::None, p.mismatch());
}

// Checks: pending ip applied sets waiting.
void test_pending_ip_applied_sets_waiting()
{
  PendingIp p(5000);
  p.on_result(OmIpResult::Applied, "10.77.12.100", 1000);
  TEST_ASSERT_EQUAL(PendingIpState::Waiting, p.state());
  TEST_ASSERT_EQUAL_STRING("10.77.12.100", p.ip());
}

// Checks: pending ip confirmed before timeout.
void test_pending_ip_confirmed_before_timeout()
{
  PendingIp p(5000);
  p.on_result(OmIpResult::Applied, "10.77.12.100", 0);
  p.on_net_ip("10.77.12.100", 3000); // przed limitem czasu
  TEST_ASSERT_EQUAL(PendingIpState::Idle, p.state());
  TEST_ASSERT_EQUAL(IpMismatch::None, p.mismatch());
  TEST_ASSERT_EQUAL_STRING("10.77.12.100", p.ip());
}

// Checks: pending ip timeout with net addr.
void test_pending_ip_timeout_with_net_addr()
{
  PendingIp p(5000);
  p.on_result(OmIpResult::Applied, "10.77.12.100", 0);
  // Tuż przed limitem – oczekiwanie nadal
  p.on_net_ip("10.77.12.50", 4999);
  TEST_ASSERT_EQUAL(PendingIpState::Waiting, p.state());
  // Dokładnie na limicie – timeout
  p.on_net_ip("10.77.12.50", 5000);
  TEST_ASSERT_EQUAL(PendingIpState::Idle, p.state());
  TEST_ASSERT_EQUAL(IpMismatch::Timeout, p.mismatch());
  // ip_ przechodzi na adres z net
  TEST_ASSERT_EQUAL_STRING("10.77.12.50", p.ip());
}

// Checks: pending ip timeout without net addr.
void test_pending_ip_timeout_without_net_addr()
{
  PendingIp p(5000);
  p.on_result(OmIpResult::Applied, "10.77.12.100", 0);
  p.on_net_ip(nullptr, 5001);
  TEST_ASSERT_EQUAL(PendingIpState::Idle, p.state());
  TEST_ASSERT_EQUAL(IpMismatch::TimeoutNoNet, p.mismatch());
}

// Checks: pending ip rejection then timeout no overwrite.
void test_pending_ip_rejection_then_timeout_no_overwrite()
{
  // Odrzucenie nie ustawia oczekiwania – późniejszy timeout nie może nadpisać przyczyny
  PendingIp p(5000);
  p.on_result(OmIpResult::NoLease, "", 0);
  TEST_ASSERT_EQUAL(PendingIpState::Idle, p.state());
  p.on_net_ip("10.77.12.50", 5001); // no waiting -> normalna aktualizacja
  TEST_ASSERT_EQUAL(PendingIpState::Idle, p.state());
  TEST_ASSERT_EQUAL(IpMismatch::None, p.mismatch());
  TEST_ASSERT_EQUAL_STRING("10.77.12.50", p.ip());
}

// Checks: pending ip disable clears state.
void test_pending_ip_disable_clears_state()
{
  PendingIp p(5000);
  p.on_result(OmIpResult::Applied, "10.77.12.100", 0);
  p.on_disable();
  TEST_ASSERT_EQUAL(PendingIpState::Idle, p.state());
  TEST_ASSERT_EQUAL(IpMismatch::None, p.mismatch());
  TEST_ASSERT_EQUAL_STRING("", p.ip());
}

// Checks: pending ip idle updates ip from net.
void test_pending_ip_idle_updates_ip_from_net()
{
  PendingIp p(5000);
  p.on_net_ip("10.77.12.50", 0);
  TEST_ASSERT_EQUAL_STRING("10.77.12.50", p.ip());
  p.on_net_ip("10.77.12.60", 100);
  TEST_ASSERT_EQUAL_STRING("10.77.12.60", p.ip());
}

// Checks: pending ip timeout after on limit.
void test_pending_ip_timeout_after_on_limit()
{
  // Dokładnie na granicy timeout_ms
  PendingIp p(5000);
  p.on_result(OmIpResult::Applied, "10.77.12.100", 1000);
  p.on_net_ip("10.77.12.50", 1000 + 4999); // przed granicą
  TEST_ASSERT_EQUAL(PendingIpState::Waiting, p.state());
  p.on_net_ip("10.77.12.50", 1000 + 5000); // na granicy = timeout
  TEST_ASSERT_EQUAL(PendingIpState::Idle, p.state());
  TEST_ASSERT_EQUAL(IpMismatch::Timeout, p.mismatch());
}

// -------------------------------------------------------------------------
// compare_clu_ip / clu_ip_log

// Checks: compare clu ip no clu ip.
void test_compare_clu_ip_no_clu_ip()
{
  TEST_ASSERT_EQUAL(grenton_ip::CluIpCompare::NoCluIp, grenton_ip::compare_clu_ip("", "10.77.11.47"));
  TEST_ASSERT_EQUAL(grenton_ip::CluIpCompare::NoCluIp, grenton_ip::compare_clu_ip(nullptr, "10.77.11.47"));
}

// Checks: compare clu ip panel zero is unknown.
void test_compare_clu_ip_panel_zero_is_unknown()
{
  TEST_ASSERT_EQUAL(grenton_ip::CluIpCompare::PanelUnknown, grenton_ip::compare_clu_ip("10.77.11.47", "0.0.0.0"));
}

// Checks: compare clu ip panel empty is unknown.
void test_compare_clu_ip_panel_empty_is_unknown()
{
  TEST_ASSERT_EQUAL(grenton_ip::CluIpCompare::PanelUnknown, grenton_ip::compare_clu_ip("10.77.11.47", ""));
  TEST_ASSERT_EQUAL(grenton_ip::CluIpCompare::PanelUnknown, grenton_ip::compare_clu_ip("10.77.11.47", nullptr));
}

// Checks: compare clu ip match.
void test_compare_clu_ip_match()
{
  TEST_ASSERT_EQUAL(grenton_ip::CluIpCompare::Match, grenton_ip::compare_clu_ip("10.77.11.47", "10.77.11.47"));
}

// Checks: compare clu ip differ.
void test_compare_clu_ip_differ()
{
  TEST_ASSERT_EQUAL(grenton_ip::CluIpCompare::Differ, grenton_ip::compare_clu_ip("10.77.11.47", "10.77.11.46"));
}

// Checks: clu ip log mismatch once.
void test_clu_ip_log_mismatch_once()
{
  using grenton_ip::CluIpCompare;
  using grenton_ip::CluIpLog;
  TEST_ASSERT_EQUAL(CluIpLog::Mismatch, grenton_ip::clu_ip_log(CluIpCompare::PanelUnknown, CluIpCompare::Differ));
  TEST_ASSERT_EQUAL(CluIpLog::Mismatch, grenton_ip::clu_ip_log(CluIpCompare::Match, CluIpCompare::Differ));
  TEST_ASSERT_EQUAL(CluIpLog::None, grenton_ip::clu_ip_log(CluIpCompare::Differ, CluIpCompare::Differ));
}

// Checks: clu ip log restored after mismatch.
void test_clu_ip_log_restored_after_mismatch()
{
  using grenton_ip::CluIpCompare;
  using grenton_ip::CluIpLog;
  TEST_ASSERT_EQUAL(CluIpLog::Restored, grenton_ip::clu_ip_log(CluIpCompare::Differ, CluIpCompare::Match));
}

// Checks: clu ip log silent without mismatch.
void test_clu_ip_log_silent_without_mismatch()
{
  using grenton_ip::CluIpCompare;
  using grenton_ip::CluIpLog;
  TEST_ASSERT_EQUAL(CluIpLog::None, grenton_ip::clu_ip_log(CluIpCompare::NoCluIp, CluIpCompare::PanelUnknown));
  TEST_ASSERT_EQUAL(CluIpLog::None, grenton_ip::clu_ip_log(CluIpCompare::PanelUnknown, CluIpCompare::Match));
  TEST_ASSERT_EQUAL(CluIpLog::None, grenton_ip::clu_ip_log(CluIpCompare::Differ, CluIpCompare::PanelUnknown));
  TEST_ASSERT_EQUAL(CluIpLog::None, grenton_ip::clu_ip_log(CluIpCompare::Differ, CluIpCompare::NoCluIp));
}

// R17: without a gateway in the frame the CLU binds x.y.z.1 of the new address, not the lease gateway; with a /16 mask
// it is still x.y.z.1 (the CLU masks with 0xffffff00).
void test_om_ip_default_gateway_like_clu()
{
  const settings::Settings cfg = make_cfg("clu");
  const Lease lease = make_lease("10.77.12.50", "255.255.255.0", "10.77.12.254");
  OmIpDecision d = grenton_ip::om_ip_logic("10.77.12.100", "", lease, cfg);
  TEST_ASSERT_EQUAL(OmIpResult::Applied, d.result);
  TEST_ASSERT_EQUAL_STRING("10.77.12.1", d.patch_om_ip_gw);
  const Lease wide = make_lease("10.77.0.1", "255.255.0.0", "10.77.0.254");
  d = grenton_ip::om_ip_logic("10.77.7.9", nullptr, wide, cfg);
  TEST_ASSERT_EQUAL_STRING("10.77.7.1", d.patch_om_ip_gw);
  TEST_ASSERT_EQUAL_STRING("255.255.0.0", d.patch_om_ip_mask);
}

// BindFailed answers with the current address like every rejection.
void test_reply_ip_bind_failed()
{
  TEST_ASSERT_EQUAL_STRING("10.77.12.50", grenton_ip::reply_ip(OmIpResult::BindFailed, "10.77.12.100", "10.77.12.50"));
}

// OmBindWait: Done while holding -> Bound; Failed -> Failed; frames are held only while holding.
void test_bind_wait_done_and_failed()
{
  using grenton_ip::BindProgress;
  using grenton_ip::BindStep;
  grenton_ip::OmBindWait w(4000);
  TEST_ASSERT_FALSE(w.active());
  TEST_ASSERT_EQUAL(BindStep::Wait, w.step(BindProgress::Done, 0));
  w.start(100);
  TEST_ASSERT_TRUE(w.holds_frames());
  TEST_ASSERT_EQUAL(BindStep::Wait, w.step(BindProgress::Running, 600));
  TEST_ASSERT_EQUAL(BindStep::Bound, w.step(BindProgress::Done, 700));
  TEST_ASSERT_FALSE(w.active());
  TEST_ASSERT_FALSE(w.holds_frames());
  w.start(800);
  TEST_ASSERT_EQUAL(BindStep::Failed, w.step(BindProgress::Failed, 900));
  TEST_ASSERT_FALSE(w.active());
}

// OmBindWait timeout: one ms before the limit it still holds, at the limit TimedOut frees the frames; a late Done is
// LateBound (save without an answer), a late Failed LateFailed.
void test_bind_wait_timeout_and_late()
{
  using grenton_ip::BindProgress;
  using grenton_ip::BindStep;
  grenton_ip::OmBindWait w(4000);
  w.start(0xfffff000u);
  TEST_ASSERT_EQUAL(BindStep::Wait, w.step(BindProgress::Running, 0xfffff000u + 3999u));
  TEST_ASSERT_EQUAL(BindStep::TimedOut, w.step(BindProgress::Running, 0xfffff000u + 4000u));
  TEST_ASSERT_TRUE(w.active());
  TEST_ASSERT_FALSE(w.holds_frames());
  TEST_ASSERT_EQUAL(BindStep::Wait, w.step(BindProgress::Running, 0xfffff000u + 9000u));
  TEST_ASSERT_EQUAL(BindStep::LateBound, w.step(BindProgress::Done, 0xfffff000u + 9100u));
  TEST_ASSERT_FALSE(w.active());
  w.start(0);
  w.step(BindProgress::Running, 4000);
  TEST_ASSERT_EQUAL(BindStep::LateFailed, w.step(BindProgress::Failed, 4100));
  TEST_ASSERT_FALSE(w.active());
}

// Runs the grenton_ip tests.
int main(int, char **)
{
  UNITY_BEGIN();
  // om_ip_logic
  RUN_TEST(test_om_ip_grenton_with_lease_applied);
  RUN_TEST(test_om_ip_gw_from_frame_takes_priority_over_lease_gw);
  RUN_TEST(test_om_ip_gw_from_lease_when_frame_gw_empty);
  RUN_TEST(test_om_ip_static_mode_ignored);
  RUN_TEST(test_om_ip_no_lease_returns_no_lease);
  RUN_TEST(test_om_ip_zero_addr_invalid);
  RUN_TEST(test_om_ip_broadcast_addr_invalid);
  RUN_TEST(test_om_ip_leading_zeros_invalid);
  RUN_TEST(test_om_ip_address_host_in_slash_16_accepted);
  RUN_TEST(test_om_ip_broadcast_in_slash_24_rejected);
  RUN_TEST(test_om_ip_network_addr_in_slash_24_rejected);
  RUN_TEST(test_om_ip_empty_dns2_stays_empty);
  RUN_TEST(test_om_ip_zero_dns2_stays_empty);
  // reply_ip
  RUN_TEST(test_reply_ip_applied);
  RUN_TEST(test_reply_ip_store_failed);
  RUN_TEST(test_reply_ip_ignored_mode);
  RUN_TEST(test_reply_ip_no_lease);
  RUN_TEST(test_reply_ip_invalid);
  RUN_TEST(test_om_ip_empty_current_ip_produces_empty_reply);
  // PendingIp
  RUN_TEST(test_pending_ip_rejection_does_not_set_waiting);
  RUN_TEST(test_pending_ip_applied_sets_waiting);
  RUN_TEST(test_pending_ip_confirmed_before_timeout);
  RUN_TEST(test_pending_ip_timeout_with_net_addr);
  RUN_TEST(test_pending_ip_timeout_without_net_addr);
  RUN_TEST(test_pending_ip_rejection_then_timeout_no_overwrite);
  RUN_TEST(test_pending_ip_disable_clears_state);
  // compare_clu_ip / clu_ip_log
  RUN_TEST(test_compare_clu_ip_no_clu_ip);
  RUN_TEST(test_compare_clu_ip_panel_zero_is_unknown);
  RUN_TEST(test_compare_clu_ip_panel_empty_is_unknown);
  RUN_TEST(test_compare_clu_ip_match);
  RUN_TEST(test_compare_clu_ip_differ);
  RUN_TEST(test_clu_ip_log_mismatch_once);
  RUN_TEST(test_clu_ip_log_restored_after_mismatch);
  RUN_TEST(test_clu_ip_log_silent_without_mismatch);
  RUN_TEST(test_pending_ip_idle_updates_ip_from_net);
  RUN_TEST(test_pending_ip_timeout_after_on_limit);
  RUN_TEST(test_om_ip_default_gateway_like_clu);
  RUN_TEST(test_reply_ip_bind_failed);
  RUN_TEST(test_bind_wait_done_and_failed);
  RUN_TEST(test_bind_wait_timeout_and_late);
  return UNITY_END();
}

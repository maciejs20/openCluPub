#pragma once

// IP address from Object Manager (req_set_clu_ip, F-68, D-06, R17-R19): pure logic without hardware, tested natively.
//
// Parts:
//  1. om_ip_logic(): what to do with req_set_clu_ip in the current address mode (A-25 gate) and which address, mask
//     and gateway to bind; the gateway is the frame's, or x.y.z.1 of the new address when the frame has none or 0
//     (CLU N:144560-144575: `(ip & 0xffffff00) + 1`); the mask is the current one (the CLU binds with its current
//     mask).
//  2. OmBindWait: the wait for the net task to bind the address before the answer (the CLU binds first and saves and
//     answers after the bind, N:144575-144610); frames are held while it waits.
//  3. PendingIp: the address the panel announces after an applied req_set_clu_ip and its confirmation by net.
//  4. compare_clu_ip() / clu_ip_log(): the address of OBJECT:new(0, ip, …) in om.lua against the panel address.
//
// Threads: the grenton task only (D-06).  No shared state.

#include <cstdint>
#include <cstring>

#include "settings_model.h"

namespace grenton_ip
{

// Result of req_set_clu_ip for the dashboard (codes 0-5 in the API; F-68, D-06).
enum class OmIpResult : uint8_t
{
  Applied = 0,  // bound and saved in om_*, answered with the new address
  IgnoredMode,  // mode static: address skipped, answered with the current address (A-25)
  NoLease,      // no DHCP lease (panel in AP mode or offline, A-25)
  Invalid,      // bad address (0.0.0.0, network or broadcast address of the current mask)
  StoreFailed,  // bound, but the settings could not be saved
  BindFailed,   // the bind failed (address in use, refused) or did not finish in time: old address, nothing saved
};

// Current address parameters of the station interface from net::Status (input of om_ip_logic).
struct Lease
{
  bool valid = false; // true when connected with a non-empty mask other than 0.0.0.0
  char addr[16] = {};
  char mask[16] = {};
  char gw[16] = {};
  char dns1[16] = {};
  char dns2[16] = {};
};

// Decision of om_ip_logic: the result and, for Applied, the settings patch (also the bind parameters).
struct OmIpDecision
{
  OmIpResult result = OmIpResult::Invalid;
  char patch_om_ip_addr[16] = {};
  char patch_om_ip_mask[16] = {};
  char patch_om_ip_gw[16] = {};
  char patch_om_ip_dns1[16] = {};
  char patch_om_ip_dns2[16] = {};
};

// Decides req_set_clu_ip without hardware.  `ip_from_frame`: the address of the frame as text; `gw_from_frame`: its
// gateway as text, empty when the frame has none or 0 (then x.y.z.1 of the address); `lease`: the current address
// parameters; `cfg`: the settings.  Applied only in mode "clu" with a valid lease and an address that is not the
// network or broadcast address of the current mask; DNS servers are copied from the lease.
OmIpDecision om_ip_logic(const char *ip_from_frame, const char *gw_from_frame, const Lease &lease,
                         const settings::Settings &cfg);

// Address of resp_set_clu_ip: `new_ip` for Applied, `current_ip` for every other result; "" when it is null (never
// returns null).
const char *reply_ip(OmIpResult result, const char *new_ip, const char *current_ip);

// -------------------------------------------------------------------------
// Wait for the bind of an applied req_set_clu_ip (R18).
//
//   Event                       | State before | State after / step
//   ----------------------------|--------------|-----------------------------------------------
//   start()                     | any          | Holding (frames held)
//   step(Done)                  | Holding      | Idle, Bound  (save, answer with the bound address)
//   step(Failed)                | Holding      | Idle, Failed (answer with the current address)
//   step(Running), >= timeout   | Holding      | Late, TimedOut (answer with the current address, frames free)
//   step(Done)                  | Late         | Idle, LateBound (save, no answer)
//   step(Failed)                | Late         | Idle, LateFailed (nothing)
//   step(Running) / no wait     | any          | unchanged, Wait

// Progress of the net bind as the wait sees it.
enum class BindProgress : uint8_t
{
  Running,
  Done,
  Failed,
};

// What the caller does after one step().
enum class BindStep : uint8_t
{
  Wait,
  Bound,
  Failed,
  TimedOut,
  LateBound,
  LateFailed,
};

class OmBindWait
{
public:
  // `timeout_ms`: how long frames are held and the answer waits (cfg::kGrentonPendingIpTimeoutMs).
  explicit OmBindWait(uint32_t timeout_ms) : timeout_ms_(timeout_ms) {}

  // A bind was requested at `now_ms`: frames are held until it ends or times out.
  void start(uint32_t now_ms)
  {
    state_ = State::Holding;
    started_at_ = now_ms;
  }

  // Follows the bind progress `p` at `now_ms` (transition table above).
  BindStep step(BindProgress p, uint32_t now_ms);

  // True while frames are held (before the answer).
  bool holds_frames() const
  {
    return state_ == State::Holding;
  }

  // True while a bind is followed (holding or late).
  bool active() const
  {
    return state_ != State::Idle;
  }

private:
  enum class State : uint8_t
  {
    Idle,
    Holding,
    Late,
  };

  uint32_t timeout_ms_;
  State state_ = State::Idle;
  uint32_t started_at_ = 0;
};

// -------------------------------------------------------------------------
// Address the panel announces after req_set_clu_ip (D-06).
//
//   Event                 | State before | State after / effect
//   ----------------------|--------------|-----------------------------------------
//   on_result(Applied)    | any          | Waiting; ip = new address
//   on_result(!Applied)   | any          | Idle; ip unchanged
//   on_net_ip(same)       | Waiting      | Idle (confirmed)
//   on_net_ip(other)      | Waiting      | unchanged until the time limit
//   on_net_ip(*)          | Idle         | ip = net address
//   on_disable()          | any          | Idle; ip cleared
//   time limit passed     | Waiting      | Idle; mismatch reported
//   restart               | = on_disable | start state

enum class PendingIpState : uint8_t
{
  Idle = 0, // ip follows net
  Waiting,  // waiting for net to show the new address
};

// Cause of a mismatch for the dashboard (an enum, the page picks the text).
enum class IpMismatch : uint8_t
{
  None = 0,
  Timeout,      // time limit without confirmation by net
  TimeoutNoNet, // time limit and the panel has no network address
};

class PendingIp
{
public:
  // `timeout_ms`: time limit of the confirmation by net (cfg::kGrentonPendingIpTimeoutMs).
  explicit PendingIp(uint32_t timeout_ms) : timeout_ms_(timeout_ms) {}

  // Result of req_set_clu_ip at `now_ms`; Applied starts waiting for `new_ip`.
  void on_result(OmIpResult result, const char *new_ip, uint32_t now_ms);

  // Address of net::status() (null or empty = no station address), called every pass from identity.cpp.
  void on_net_ip(const char *net_ip, uint32_t now_ms);

  // Integration switched off or restarted.
  void on_disable();

  // Address to announce (rt.ip): the new one while waiting, the net one while idle.
  const char *ip() const
  {
    return ip_;
  }

  // State and mismatch for the dashboard.
  PendingIpState state() const
  {
    return state_;
  }
  IpMismatch mismatch() const
  {
    return mismatch_;
  }

private:
  uint32_t timeout_ms_;
  PendingIpState state_ = PendingIpState::Idle;
  IpMismatch mismatch_ = IpMismatch::None;
  char ip_[16] = {};
  char pending_ip_[16] = {};
  uint32_t started_at_ = 0;
};

// -------------------------------------------------------------------------
// Address of OBJECT:new(0, ip, …) in om.lua against the current panel address (D-06).  The scripts load before Wi-Fi
// connects, so the panel address may still be unknown ("0.0.0.0"); there is no mismatch then - the comparison comes
// back when the panel gets an address.

enum class CluIpCompare : uint8_t
{
  NoCluIp = 0,  // om.lua gave no address (empty text)
  PanelUnknown, // the panel has no address yet (empty or "0.0.0.0")
  Match,        // equal
  Differ,       // different
};

// `clu_ip`: address of om.lua as text ("" = none); `panel_ip`: current panel address.
CluIpCompare compare_clu_ip(const char *clu_ip, const char *panel_ip);

// Log line on a change of the comparison (only on a change of state, CLAUDE.md §5).
enum class CluIpLog : uint8_t
{
  None = 0, // no line
  Mismatch, // a mismatch starts - W line
  Restored, // back from a mismatch to a match - I line
};

// Which log line the change from `prev` to `next` needs.
CluIpLog clu_ip_log(CluIpCompare prev, CluIpCompare next);

} // namespace grenton_ip

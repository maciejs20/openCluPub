#pragma once

// Product part of the net task (Z-927): its own fields of the task state (Ctx::product), the hooks the net task calls
// on every pass and at address changes, and the product's answers to what the shared net code asks.  Another product
// supplies this header under the same name, with inline no-ops for the hooks.  openClu: the binding of the port 24
// shell and of Object Manager (net/volatile_bind.cpp), the TCP connect service (net/connect_requests.cpp).  Fields and
// hooks keep the order and the code they had inside the shared code, so the shell and Object Manager behave as before.
//
// Threads: net task only, except the atomics and what the comment names.

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <cstdint>

#include "bsp/board.h"
#include "net/product_status.h"
#include "net/volatile_bind.h"
#include "net_bind.h"

namespace net::internal
{

// The periodic read of the PHY registers in every snapshot (about once a second) only where its one reader exists:
// `ipconfig phyinfo` of the port 24 shell, built with the Lua engine (scripts/build/features.py "lua").  A board
// without the shell does no periodic MDIO reads (Z-724).
inline constexpr bool kPhyPeriodicRead = board::kFeatures.lua;
// Only deep sleep shuts the network down (power/deep_sleep/): without the feature the branch, the request flag and the
// confirmation semaphore are not built (op. 2026-10-23).
inline constexpr bool kNetShutdown = board::kFeatures.deep_sleep;

// Shell binding (volatile_bind.cpp): the request copied under s_mutex, its flag, the progress and the DNS request.
extern VolatileBindRequest s_vb_req;
extern std::atomic<bool> s_vb_req_flag;
extern std::atomic<uint8_t> s_vb_progress;
extern std::atomic<uint32_t> s_vb_dns;
extern std::atomic<bool> s_vb_dns_flag;
// Object Manager bind (req_set_clu_ip, volatile_bind.cpp): the request copied under s_mutex, its flag and the progress.
extern net_bind::OmBound s_om_req;
extern std::atomic<bool> s_om_req_flag;
extern std::atomic<uint8_t> s_om_progress;

// The fields of the shell and Object Manager binding in Ctx.  They start 4-byte aligned, so Ctx keeps its size and the
// offset of each field.
struct ProductCtx
{
  // Binding of the port 24 shell until a restart: what `ipconfig` reports, whether the DHCP client provides the
  // address (lease or waiting), the static address otherwise; a running `dhcp` wait; the DNS server of `dns add/del`.
  VolatileAddr vb_addr = VolatileAddr::None;
  bool vb_from_dhcp = false;
  uint32_t vb_ip = 0;
  uint32_t vb_mask = 0;
  uint32_t vb_gw = 0;
  bool vb_dhcp_wait = false;
  bool vb_dhcp_fallback = false;
  bool vb_dns_set = false;
  uint32_t vb_dns = 0;
  // ARP probe before a static or fallback bind (RTCS_if_probe_and_bind, F-103), stepped every pass; the gateway to
  // add on success and whether the result is the `dhcp` fallback (state "dhcp") rather than `staticip`.
  net_bind::Probe vb_probe;
  uint32_t vb_probe_gw = 0;
  bool vb_probe_fallback = false;
  // The running probe belongs to an Object Manager bind (req_set_clu_ip); the binding in effect before it (restored
  // when the bind fails, like the CLU rebinding its old address); the address the last OM bind put on the interface
  // (the saved settings that follow it are not bound again).
  bool vb_probe_om = false;
  VolatileAddr om_prev_addr = VolatileAddr::None;
  bool om_prev_from_dhcp = false;
  uint32_t om_prev_ip = 0;
  uint32_t om_prev_mask = 0;
  uint32_t om_prev_gw = 0;
  net_bind::OmBound om_bound;
};

// Copies the product's fields into the snapshot: no shell binding is shown while the network is off.
[[gnu::always_inline]] inline void product_status_fill(ProductStatus &out, const ProductCtx &ctx, bool off)
{
  out.volatile_addr = off ? VolatileAddr::None : ctx.vb_addr;
}

// Shell binding (volatile_bind.cpp, net task only): applies the requests other tasks posted and ends a `dhcp` wait
// when the lease comes; re-applies the binding in effect (after WiFi.begin(), which restarts DHCP, or a reconnect);
// drops it when the saved settings change; whether one is in effect.
void volatile_step(uint32_t now);
void volatile_reapply();
void volatile_drop();
bool volatile_active();
// True (once) when the saved settings now in s_ctx.cfg are the address the last Object Manager bind already put on the
// interface; the caller then skips binding them again.  Net task only.
bool om_bind_covers_saved();
// True while a shell `ipconfig unbind` is in force (no address until a restart or a later bind; not a `dhcp` wait).
bool volatile_unbound();

// Waits `period_ms` from now and runs the posted connect requests at once and whenever request_connect() wakes the
// task meanwhile (connect_requests.cpp, net task only).
void wait_running_connects(uint32_t period_ms);

// The wait at the end of a net task pass.  The CLU emulation posts its TCP connects to this task (Z-878,
// net::request_connect); the wait runs them at once.  Without the emulation nothing posts: the plain wait, and the
// connect code is not linked.
[[gnu::always_inline]] inline void net_task_wait(uint32_t period_ms)
{
  if constexpr (board::kFeatures.clu)
  {
    wait_running_connects(period_ms);
  }
  else
  {
    vTaskDelay(pdMS_TO_TICKS(period_ms));
  }
}

} // namespace net::internal

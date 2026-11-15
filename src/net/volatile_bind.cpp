// Binding of the port 24 shell on the uplink interface (the station on Wi-Fi boards): `ipconfig staticip`, `dhcp`,
// `unbind`, `dns add/del`: the public requests of net/volatile_bind.h (any task) and their execution in the net task.
// Like the CLU (ipcfg_bind_staticip, ipcfg_bind_dhcp_wait, ipcfg_unbind write no IParams, F-102) the binding is kept
// only in the net task state: a restart, or a change of the saved network settings, brings the saved address back.
// The interface is driven through esp_netif directly: WiFi.config() would swap its arguments for a mask that does not
// start with 255 and restarts DHCP for a zero address, which an unbind must not do.  A static or fallback address is
// bound only after an ARP probe like RTCS_if_probe_and_bind (net_bind::Probe, stepped every pass of the net task, so
// the 500 ms wait and up to 256 fallback tries never block it).  The same probe binds the address of an Object
// Manager `req_set_clu_ip` (request_om_bind, R18): unlike a shell binding it is followed by a save of the settings,
// and a failed bind restores the binding in effect before it.

#include "net/internal/state.h"
#include "net/link/link.h"

#include <WiFi.h>
#include <esp_netif.h>
#include <esp_netif_net_stack.h>
#include <lwip/dns.h>
#include <lwip/etharp.h>
#include <lwip/tcpip.h>

#include "app/app_config.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/rtos_lock.h"

namespace net
{
namespace internal
{

// Requests of other tasks (net/product_state.h).
VolatileBindRequest s_vb_req;
std::atomic<bool> s_vb_req_flag{false};
std::atomic<uint8_t> s_vb_progress{static_cast<uint8_t>(VolatileBindProgress::Idle)};
std::atomic<uint32_t> s_vb_dns{0};
std::atomic<bool> s_vb_dns_flag{false};
net_bind::OmBound s_om_req;
std::atomic<bool> s_om_req_flag{false};
std::atomic<uint8_t> s_om_progress{static_cast<uint8_t>(OmBindProgress::Idle)};

namespace
{

// Host-order address (first octet in the top byte) to the network order of esp_ip4_addr_t; the ESP32-S3 is
// little-endian.
uint32_t to_net(uint32_t host)
{
  return __builtin_bswap32(host);
}

// The uplink interface (the CLU has one interface; the uplink is that interface): the station until the uplink is
// decided and on Wi-Fi boards; nullptr while it does not exist (Wi-Fi off).  Net task.
esp_netif_t *uplink_netif()
{
  const Link l = s_up.actions.decided ? s_up.actions.uplink : Link::WifiSta;
  const link::Driver *drv = link::find(l);
  return drv != nullptr ? drv->netif() : nullptr;
}

// Sets the main DNS server (0 clears it); a refusal is logged.  esp_netif refuses a zero address
// (ESP_ERR_ESP_NETIF_INVALID_PARAMS, Z-571), so a clear goes to lwIP directly: dns_setserver(0, nullptr) sets the
// server to "any" (lwIP's empty entry), under the TCP/IP core lock (CONFIG_LWIP_TCPIP_CORE_LOCKING).  lwIP keeps one
// DNS table for every interface, like the one interface of the CLU.  Net task.
void set_main_dns(esp_netif_t *netif, uint32_t dns)
{
  if (dns == 0)
  {
    LOCK_TCPIP_CORE();
    dns_setserver(0, nullptr);
    UNLOCK_TCPIP_CORE();
    return;
  }
  esp_netif_dns_info_t info{};
  info.ip.type = ESP_IPADDR_TYPE_V4;
  info.ip.u_addr.ip4.addr = to_net(dns);
  const esp_err_t err = esp_netif_set_dns_info(netif, ESP_NETIF_DNS_MAIN, &info);
  if (err != ESP_OK)
  {
    LOGW(kTag, "shell DNS not set: %s", esp_err_to_name(err));
  }
}

// ipcfg_unbind_internal_actual (dump 0x834cc): stops the DHCP client and removes the address, gateway and mask.  With
// `clear_lease_dns` a DNS server the DHCP lease gave is cleared too (0x83510..0x83528 clears it only when it is the
// lease's; a server `dns add` set stays).  False when the stack refuses.  Net task.
bool netif_unbind(esp_netif_t *netif, bool clear_lease_dns)
{
  esp_netif_dhcp_status_t dhcp = ESP_NETIF_DHCP_INIT;
  const bool from_lease = esp_netif_dhcpc_get_status(netif, &dhcp) == ESP_OK && dhcp == ESP_NETIF_DHCP_STARTED;
  esp_err_t err = esp_netif_dhcpc_stop(netif);
  if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED)
  {
    LOGW(kTag, "unbind: DHCP client not stopped: %s", esp_err_to_name(err));
    return false;
  }
  if (clear_lease_dns && from_lease && !s_ctx.product.vb_dns_set)
  {
    set_main_dns(netif, 0);
  }
  const esp_netif_ip_info_t none{};
  err = esp_netif_set_ip_info(netif, &none);
  if (err != ESP_OK)
  {
    LOGW(kTag, "unbind: address not removed: %s", esp_err_to_name(err));
    return false;
  }
  return true;
}

// RTCS_if_probe_and_bind and RTCS_gate_add of ipcfg_bind_staticip_internal (0x835c4..0x835fc): the static address;
// gateway 0 = none.  The DHCP client must be stopped (netif_unbind first).  False when the stack refuses.  Net task.
bool netif_static(esp_netif_t *netif, uint32_t ip, uint32_t mask, uint32_t gw)
{
  esp_netif_ip_info_t info{};
  info.ip.addr = to_net(ip);
  info.netmask.addr = to_net(mask);
  info.gw.addr = to_net(gw);
  const esp_err_t err = esp_netif_set_ip_info(netif, &info);
  if (err != ESP_OK)
  {
    LOGW(kTag, "static bind refused: %s", esp_err_to_name(err));
    return false;
  }
  return true;
}

// Starts the DHCP client; false when it does not start (RTCS_if_bind_DHCP failed).  Net task.
bool netif_dhcp_start(esp_netif_t *netif)
{
  const esp_err_t err = esp_netif_dhcpc_start(netif);
  if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED)
  {
    LOGW(kTag, "DHCP client not started: %s", esp_err_to_name(err));
    return false;
  }
  return true;
}

// ARP work in the lwIP thread (etharp is not thread safe): a query for `ip` (creates a pending ARP entry and sends a
// request; an answer makes it complete) or a lookup of a complete entry (`found`).
struct ArpCall
{
  esp_netif_t *netif;
  uint32_t ip; // network order
  bool query;
  bool sent;
  bool found;
};

// Runs one ArpCall in the lwIP thread (esp_netif_tcpip_exec); always ESP_OK, the result is in the call.
esp_err_t arp_in_tcpip(void *ctx)
{
  auto *call = static_cast<ArpCall *>(ctx);
  auto *nif = static_cast<struct netif *>(esp_netif_get_netif_impl(call->netif));
  if (nif == nullptr)
  {
    return ESP_OK;
  }
  ip4_addr_t addr;
  addr.addr = call->ip;
  if (call->query)
  {
    call->sent = etharp_query(nif, &addr, nullptr) == ERR_OK;
  }
  else
  {
    struct eth_addr *eth = nullptr;
    const ip4_addr_t *found_ip = nullptr;
    call->found = etharp_find_addr(nif, &addr, &eth, &found_ip) >= 0;
  }
  return ESP_OK;
}

// IPIF_bind's ARP_request: asks who has `ip` (the interface is unbound, so the request goes out as an RFC 5227
// probe with sender address 0).  A refused send is logged; the probe then binds when nobody answered.  Net task.
void arp_send(esp_netif_t *netif, uint32_t ip)
{
  ArpCall call{netif, to_net(ip), true, false, false};
  const esp_err_t err = esp_netif_tcpip_exec(arp_in_tcpip, &call);
  if (err != ESP_OK || !call.sent)
  {
    LOGW(kTag, "ARP probe not sent: %s", err != ESP_OK ? esp_err_to_name(err) : "lwIP refused");
  }
}

// IPIF_bind_finish's ARP_is_complete: true when someone answered for `ip` (a complete ARP entry).  Net task.
bool arp_in_use(esp_netif_t *netif, uint32_t ip)
{
  ArpCall call{netif, to_net(ip), false, false, false};
  const esp_err_t err = esp_netif_tcpip_exec(arp_in_tcpip, &call);
  if (err != ESP_OK)
  {
    LOGW(kTag, "ARP probe check failed: %s", esp_err_to_name(err));
  }
  return call.found;
}

// Logs an address as a.b.c.d with a prefix and a result word.
void log_addr(const char *what, uint32_t ip, const char *result)
{
  LOGI(kTag, "%s %u.%u.%u.%u - %s", what, static_cast<unsigned>(ip >> 24), static_cast<unsigned>((ip >> 16) & 0xffu),
       static_cast<unsigned>((ip >> 8) & 0xffu), static_cast<unsigned>(ip & 0xffu), result);
}

// True when the interface has an address (the lease a `dhcp` waits for came).  Net task.
bool netif_has_address(esp_netif_t *netif)
{
  esp_netif_ip_info_t info{};
  return esp_netif_get_ip_info(netif, &info) == ESP_OK && info.ip.addr != 0;
}

// Stores the binding in effect: what `ipconfig` reports, whether the DHCP client gives the address, the static
// address.  Net task.
void note_binding(VolatileAddr addr, bool from_dhcp, uint32_t ip, uint32_t mask, uint32_t gw)
{
  s_ctx.product.vb_addr = addr;
  s_ctx.product.vb_from_dhcp = from_dhcp;
  s_ctx.product.vb_ip = ip;
  s_ctx.product.vb_mask = mask;
  s_ctx.product.vb_gw = gw;
}

// Ends a binding: the snapshot first (an `ipconfig` right after the text shows the new state), then the progress the
// shell waits for.  Net task.
void finish(uint32_t now, bool ok)
{
  update_snapshot(now);
  s_vb_progress.store(static_cast<uint8_t>(ok ? VolatileBindProgress::Done : VolatileBindProgress::Failed));
}

// Starts the ARP probe of `tries` addresses from req.ip on the unbound interface; step_probe() binds the result.  Net
// task.
void start_probe(const VolatileBindRequest &req, uint16_t tries, bool fallback)
{
  note_binding(VolatileAddr::Unbound, false, 0, 0, 0);
  s_ctx.product.vb_probe_gw = req.gw;
  s_ctx.product.vb_probe_fallback = fallback;
  s_ctx.product.vb_probe.start(req.ip, req.mask, tries);
}

// ipcfg_bind_staticip_internal: unbind, then the probe of the one address (the CLU unbinds first too, 0x835ba); a
// refusal leaves the interface unbound.  Net task.
void bind_static(esp_netif_t *netif, const VolatileBindRequest &req, uint32_t now)
{
  s_ctx.product.vb_dhcp_wait = false;
  if (!netif_unbind(netif, true))
  {
    note_binding(VolatileAddr::Unbound, false, 0, 0, 0);
    log_addr("shell static bind", req.ip, "FAILED");
    finish(now, false);
    return;
  }
  start_probe(req, net_bind::kStaticTries, false);
  update_snapshot(now);
}

// ipcfg_bind_dhcp_internal: unbind and start the DHCP client; the shell then waits for the lease (the progress stays
// Running until step_dhcp_wait ends it, or end_superseded_shell_bind when an OM bind or a settings save comes first).
// A client that does not start binds the fallback address like ipcfg_bind_autoip_internal_actual (state "dhcp") when
// there is one, else fails (0x1d04).  Net task.
void bind_dhcp(esp_netif_t *netif, const VolatileBindRequest &req, uint32_t now)
{
  s_ctx.product.vb_dhcp_wait = false;
  if (!netif_unbind(netif, true))
  {
    note_binding(VolatileAddr::Unbound, false, 0, 0, 0);
    finish(now, false);
    return;
  }
  if (netif_dhcp_start(netif))
  {
    note_binding(VolatileAddr::Unbound, true, 0, 0, 0);
    s_ctx.product.vb_dhcp_wait = true;
    s_ctx.product.vb_dhcp_fallback = req.fallback;
    update_snapshot(now);
    LOGI(kTag, "shell DHCP bind: waiting for a lease");
    return;
  }
  // ipcfg_bind_autoip_internal_actual: the fallback address after an ARP probe, up to 256 addresses.
  if (req.fallback)
  {
    LOGW(kTag, "shell DHCP bind: client failed, probing the fallback address");
    start_probe(req, net_bind::kFallbackTries, true);
    update_snapshot(now);
    return;
  }
  note_binding(VolatileAddr::Unbound, false, 0, 0, 0);
  LOGW(kTag, "shell DHCP bind: client failed, no address");
  finish(now, false);
}

// A shell `dhcp` wait superseded by an OM bind or a saved-settings change ends as Done (operator 2026-10-17): the
// interface gets the address of OM or of the settings, and the CLU's wait (ipcfg_bind_dhcp_wait 0x838e8) ends when
// the interface has an address, so the shell reports success.  No-op without a wait.  Net task.
void end_superseded_shell_bind()
{
  if (!s_ctx.product.vb_dhcp_wait)
  {
    return;
  }
  s_ctx.product.vb_dhcp_wait = false;
  LOGI(kTag, "shell bind superseded");
  s_vb_progress.store(static_cast<uint8_t>(VolatileBindProgress::Done));
}

// Ends an Object Manager bind: the snapshot, then the progress the grenton task waits for.  Net task.
void om_finish(uint32_t now, bool ok)
{
  update_snapshot(now);
  s_om_progress.store(static_cast<uint8_t>(ok ? OmBindProgress::Done : OmBindProgress::Failed));
}

// A failed Object Manager bind: like the CLU (ipcfg_bind_staticip of the old parameters, N:144590-144600) the binding
// in effect before it comes back - the shell binding, else the saved address.  Net task.
void om_restore(uint32_t now)
{
  note_binding(s_ctx.product.om_prev_addr, s_ctx.product.om_prev_from_dhcp, s_ctx.product.om_prev_ip,
               s_ctx.product.om_prev_mask, s_ctx.product.om_prev_gw);
  apply_ip_config(now);
  LOGW(kTag, "OM bind failed - previous address bound again");
  om_finish(now, false);
}

// Starts the bind of an Object Manager address: keeps the binding in effect, unbinds the station like
// ipcfg_bind_staticip (a DNS server the DHCP lease gave is cleared, as for the shell `staticip`) and probes the address
// once; step_probe() ends it.  Net task.
void start_om_bind(const net_bind::OmBound &req, uint32_t now)
{
  esp_netif_t *netif = uplink_netif();
  if (netif == nullptr)
  {
    om_finish(now, false);
    return;
  }
  s_ctx.product.om_prev_addr = s_ctx.product.vb_addr;
  s_ctx.product.om_prev_from_dhcp = s_ctx.product.vb_from_dhcp;
  s_ctx.product.om_prev_ip = s_ctx.product.vb_ip;
  s_ctx.product.om_prev_mask = s_ctx.product.vb_mask;
  s_ctx.product.om_prev_gw = s_ctx.product.vb_gw;
  s_ctx.product.om_bound.valid = false;
  end_superseded_shell_bind();
  if (!netif_unbind(netif, true))
  {
    om_restore(now);
    return;
  }
  VolatileBindRequest probe_req;
  probe_req.kind = VolatileBindKind::Static;
  probe_req.ip = req.ip;
  probe_req.mask = req.mask;
  probe_req.gw = req.gw;
  start_probe(probe_req, net_bind::kStaticTries, false);
  s_ctx.product.vb_probe_om = true;
  update_snapshot(now);
}

// Result of a finished probe: an OM bind becomes the address of the saved settings to come (no shell binding) or
// restores the previous one; a shell bind records its binding and reports its progress.  Net task.
void probe_end(uint32_t now, bool ok, uint32_t ip, uint32_t mask)
{
  if (s_ctx.product.vb_probe_om)
  {
    s_ctx.product.vb_probe_om = false;
    if (!ok)
    {
      om_restore(now);
      return;
    }
    note_binding(VolatileAddr::None, false, 0, 0, 0);
    s_ctx.product.om_bound = net_bind::OmBound{true, ip, mask, s_ctx.product.vb_probe_gw};
    log_addr("OM bind", ip, "ok");
    om_finish(now, true);
    return;
  }
  if (ok)
  {
    note_binding(s_ctx.product.vb_probe_fallback ? VolatileAddr::Dhcp : VolatileAddr::Static, false, ip, mask,
                 s_ctx.product.vb_probe_gw);
  }
  finish(now, ok);
}

// One pass of a running ARP probe: sends the request, checks the ARP cache after the wait, binds the free address
// (state "staticip", or "dhcp" for the fallback; gateway 0 = none) or fails with the interface unbound (0x1d04).
// Without the station interface the probe ends as a failure.  Net task.
void step_probe(uint32_t now)
{
  net_bind::Probe &probe = s_ctx.product.vb_probe;
  if (!probe.active())
  {
    return;
  }
  esp_netif_t *netif = uplink_netif();
  if (netif == nullptr)
  {
    probe.cancel();
    note_binding(VolatileAddr::Unbound, false, 0, 0, 0);
    probe_end(now, false, 0, 0);
    return;
  }
  net_bind::ProbeAction act = probe.step(now);
  if (act == net_bind::ProbeAction::Send)
  {
    arp_send(netif, probe.address());
    return;
  }
  if (act == net_bind::ProbeAction::Check)
  {
    act = probe.verdict(arp_in_use(netif, probe.address()));
  }
  const char *what = s_ctx.product.vb_probe_fallback ? "shell DHCP fallback bind" : "shell static bind";
  if (act == net_bind::ProbeAction::Bind)
  {
    const uint32_t ip = probe.address();
    const bool ok = netif_static(netif, ip, probe.mask(), s_ctx.product.vb_probe_gw);
    if (!s_ctx.product.vb_probe_om)
    {
      log_addr(what, ip, ok ? "ok" : "FAILED");
    }
    probe_end(now, ok, ip, probe.mask());
  }
  else if (act == net_bind::ProbeAction::Fail)
  {
    LOGW(kTag, "%s: address in use or invalid after %u tries - interface unbound",
         s_ctx.product.vb_probe_om ? "OM bind" : what, static_cast<unsigned>(probe.tried()));
    probe_end(now, false, 0, 0);
  }
}

// ipcfg_unbind: no address until a restart or a later bind; the Wi-Fi link stays.  Net task.
void bind_none(esp_netif_t *netif, uint32_t now)
{
  s_ctx.product.vb_dhcp_wait = false;
  const bool ok = netif_unbind(netif, true);
  note_binding(VolatileAddr::Unbound, false, 0, 0, 0);
  LOGI(kTag, "shell unbind - %s", ok ? "ok" : "FAILED");
  finish(now, ok);
}

// Applies one request of the shell.  Without the station interface (Wi-Fi off) it fails.  Net task.
void apply_request(const VolatileBindRequest &req, uint32_t now)
{
  esp_netif_t *netif = uplink_netif();
  if (netif == nullptr)
  {
    finish(now, false);
    return;
  }
  switch (req.kind)
  {
  case VolatileBindKind::Static:
    bind_static(netif, req, now);
    break;
  case VolatileBindKind::Dhcp:
    bind_dhcp(netif, req, now);
    break;
  case VolatileBindKind::Unbind:
    bind_none(netif, now);
    break;
  }
}

// A `dhcp` wait ends when the interface has an address: "dhcp" with a fallback address, "dhcpnoauto" without
// (ipcfg_poll_dhcp_internal 0x838b6); the lease's DNS server replaces the one of `dns add` (0x8387c..0x8388c).  The
// CLU waits without a time limit of its own (ipcfg_bind_dhcp_wait 0x838e8).  Net task.
void step_dhcp_wait(uint32_t now)
{
  esp_netif_t *netif = uplink_netif();
  if (!s_ctx.product.vb_dhcp_wait || netif == nullptr || !netif_has_address(netif))
  {
    return;
  }
  s_ctx.product.vb_dhcp_wait = false;
  if (s_ctx.product.vb_addr != VolatileAddr::None)
  {
    s_ctx.product.vb_addr = s_ctx.product.vb_dhcp_fallback ? VolatileAddr::Dhcp : VolatileAddr::DhcpNoAuto;
  }
  s_ctx.product.vb_dns_set = false;
  LOGI(kTag, "shell DHCP bind: lease received");
  finish(now, true);
}

} // namespace

// Takes the requests other tasks posted (the OM bind and the shell binding, copied under the lock; a busy lock or a
// running probe leaves them for the next pass), steps the probe, applies the DNS request and ends a `dhcp` wait.  Net
// task, every pass.
void volatile_step(uint32_t now)
{
  // An OM bind waits for a running shell probe, a shell request for a running OM probe (one probe at a time).
  if (s_om_req_flag.load() && !s_ctx.product.vb_probe.active())
  {
    net_bind::OmBound req;
    bool taken = false;
    {
      rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kNetVolatileLockWaitMs));
      if (lock.locked())
      {
        req = s_om_req;
        s_om_req_flag.store(false);
        taken = true;
      }
    }
    if (taken)
    {
      start_om_bind(req, now);
    }
  }
  if (s_vb_req_flag.load() && !(s_ctx.product.vb_probe.active() && s_ctx.product.vb_probe_om))
  {
    VolatileBindRequest req;
    bool taken = false;
    {
      rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kNetVolatileLockWaitMs));
      if (lock.locked())
      {
        req = s_vb_req;
        s_vb_req_flag.store(false);
        taken = true;
      }
    }
    if (taken)
    {
      apply_request(req, now);
    }
  }
  step_probe(now);
  if (s_vb_dns_flag.exchange(false))
  {
    s_ctx.product.vb_dns_set = true;
    s_ctx.product.vb_dns = s_vb_dns.load();
    esp_netif_t *netif = uplink_netif();
    if (netif != nullptr)
    {
      set_main_dns(netif, s_ctx.product.vb_dns);
      update_snapshot(now);
    }
  }
  step_dhcp_wait(now);
}

// Applies the binding in effect again (after WiFi.begin(), which starts the DHCP client unless Arduino set a static
// address itself, and after a reconnect): the DHCP client, no address, or the static address; then the DNS server of
// `dns add/del`.  Nothing without a binding.  Net task.
void volatile_reapply()
{
  esp_netif_t *netif = uplink_netif();
  if (netif == nullptr)
  {
    return;
  }
  if (s_ctx.product.vb_addr != VolatileAddr::None)
  {
    if (s_ctx.product.vb_from_dhcp)
    {
      netif_dhcp_start(netif);
    }
    else if (s_ctx.product.vb_addr == VolatileAddr::Unbound)
    {
      netif_unbind(netif, false);
    }
    else if (netif_unbind(netif, false))
    {
      netif_static(netif, s_ctx.product.vb_ip, s_ctx.product.vb_mask, s_ctx.product.vb_gw);
    }
  }
  if (s_ctx.product.vb_dns_set)
  {
    set_main_dns(netif, s_ctx.product.vb_dns);
  }
}

// The saved network settings changed (web page, Object Manager): they apply again and the shell binding ends; a
// running `dhcp` wait or shell probe is superseded and ends as Done (operator 2026-10-17/18).  Net task.
void volatile_drop()
{
  if (s_ctx.product.vb_addr != VolatileAddr::None || s_ctx.product.vb_dns_set)
  {
    LOGI(kTag, "shell binding dropped: network settings changed");
  }
  note_binding(VolatileAddr::None, false, 0, 0, 0);
  s_ctx.product.vb_dns_set = false;
  end_superseded_shell_bind();
  // A probe that is still running is cancelled: the saved address is applied instead of its result.  An OM probe
  // fails (OM is told); a shell probe is superseded and ends as Done.
  if (s_ctx.product.vb_probe.active())
  {
    s_ctx.product.vb_probe.cancel();
    if (s_ctx.product.vb_probe_om)
    {
      s_ctx.product.vb_probe_om = false;
      s_om_progress.store(static_cast<uint8_t>(OmBindProgress::Failed));
    }
    else
    {
      s_vb_progress.store(static_cast<uint8_t>(VolatileBindProgress::Done));
    }
  }
}

// True once when the saved settings now in s_ctx.cfg are the static address the last OM bind put on the interface
// (net_bind::om_bind_covers); the record is used up either way.  Net task.
bool om_bind_covers_saved()
{
  const net_bind::OmBound bound = s_ctx.product.om_bound;
  s_ctx.product.om_bound.valid = false;
  if (!bound.valid)
  {
    return false;
  }
  const settings::EffectiveIp eff = settings::effective_ip(s_ctx.cfg);
  uint32_t ip = 0;
  uint32_t mask = 0;
  uint32_t gw = 0;
  const bool parsed = settings::parse_ipv4(eff.addr, ip) && settings::parse_ipv4(eff.mask, mask) &&
                      (eff.gw[0] == '\0' || settings::parse_ipv4(eff.gw, gw));
  return parsed && net_bind::om_bind_covers(bound, eff.dhcp, ip, mask, gw);
}

// True while a shell binding replaces the saved address.  Net task.
bool volatile_active()
{
  return s_ctx.product.vb_addr != VolatileAddr::None;
}

// True while the shell left the interface without an address (unbind, a refused bind or a running probe); a `dhcp`
// wait is not counted (the DHCP client gives the address).  Net task.
bool volatile_unbound()
{
  return s_ctx.product.vb_addr == VolatileAddr::Unbound && !s_ctx.product.vb_from_dhcp;
}

} // namespace internal

// Hands a shell binding to the net task (see net/volatile_bind.h).  Any task.
bool request_volatile_bind(const VolatileBindRequest &req)
{
  rtos::MutexLock lock(internal::s_mutex, pdMS_TO_TICKS(cfg::kNetVolatileLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  const auto running = static_cast<uint8_t>(VolatileBindProgress::Running);
  if (internal::s_vb_progress.load() == running || internal::s_vb_req_flag.load())
  {
    return false;
  }
  internal::s_vb_req = req;
  internal::s_vb_progress.store(running);
  internal::s_vb_req_flag.store(true);
  return true;
}

// Progress of the binding requested last.  Any task.
VolatileBindProgress volatile_bind_progress()
{
  return static_cast<VolatileBindProgress>(internal::s_vb_progress.load());
}

// Posts the DNS server of `ipconfig dns add/del` to the net task.  Any task.
void request_volatile_dns(uint32_t dns)
{
  internal::s_vb_dns.store(dns);
  internal::s_vb_dns_flag.store(true);
}

// Hands an Object Manager bind to the net task (see net/volatile_bind.h).  Any task.
bool request_om_bind(uint32_t ip, uint32_t mask, uint32_t gw)
{
  rtos::MutexLock lock(internal::s_mutex, pdMS_TO_TICKS(cfg::kNetVolatileLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  const auto running = static_cast<uint8_t>(OmBindProgress::Running);
  if (internal::s_om_progress.load() == running || internal::s_om_req_flag.load())
  {
    return false;
  }
  internal::s_om_req = net_bind::OmBound{true, ip, mask, gw};
  internal::s_om_progress.store(running);
  internal::s_om_req_flag.store(true);
  return true;
}

// Progress of the OM bind requested last.  Any task.
OmBindProgress om_bind_progress()
{
  return static_cast<OmBindProgress>(internal::s_om_progress.load());
}

} // namespace net

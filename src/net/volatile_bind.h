#pragma once

// openClu's requests to the net task for the address of the uplink interface (Z-927): the bindings of the port 24 shell
// and the bind of an Object Manager `req_set_clu_ip`.  Callers: grenton/script/shell/shell_provider.cpp,
// grenton/proto/udp/set_clu_ip.cpp.  Defined in net/volatile_bind.cpp; the net task runs them through the hooks of
// net/product_state.h.
//
// Threads: any task (the lock is taken with a timeout, flags and progress are atomics).

#include <cstdint>

namespace net
{

// Binding of the port 24 shell (`ipconfig staticip`, `dhcp`, `unbind`) on the running station interface.  Like the
// CLU (ipcfg_bind_staticip, ipcfg_bind_dhcp_wait, ipcfg_unbind write no IParams, F-102) it holds only until a restart;
// the saved settings stay and apply again after the restart or after they change.
enum class VolatileBindKind : uint8_t
{
  Static,
  Dhcp,
  Unbind,
};

// One binding; addresses in host order (first octet in the top byte).  Static: gateway 0 = none.  Dhcp: `fallback`
// binds ip/mask/gw statically when the DHCP client cannot start (auto_ip of ipcfg_bind_dhcp_wait).
struct VolatileBindRequest
{
  VolatileBindKind kind = VolatileBindKind::Unbind;
  bool fallback = false;
  uint32_t ip = 0;
  uint32_t mask = 0;
  uint32_t gw = 0;
};

// Progress of the binding requested last.
enum class VolatileBindProgress : uint8_t
{
  Idle,
  Running,
  Done,
  Failed,
};

// Hands a binding of the port 24 shell to the net task (any task; the lock is taken with a timeout).  False, and
// nothing requested, while the binding requested before is still running or the lock is busy (the CLU ipcfg lock,
// 0x1d01).  The net task applies it within one period; volatile_bind_progress() follows it.
bool request_volatile_bind(const VolatileBindRequest &req);
// Progress of the binding requested last.  Any task.
VolatileBindProgress volatile_bind_progress();
// `ipconfig dns add/del`: the main DNS server of the station interface until a restart (0 clears it).  Any task
// (atomics); the net task applies it within one period.
void request_volatile_dns(uint32_t dns);

// Progress of the address bind requested last by Object Manager (req_set_clu_ip).
enum class OmBindProgress : uint8_t
{
  Idle,
  Running,
  Done,
  Failed,
};

// Hands the address of an Object Manager `req_set_clu_ip` to the net task (any task; the lock is taken with a timeout):
// like the CLU ipcfg_bind_staticip it unbinds the station (a DNS server of the DHCP lease is cleared, F-103), probes
// `ip` with ARP and binds `ip`/`mask`/`gw` (host order).  When the bind fails the binding in effect before is bound
// again (N:144590-144600).  Nothing is saved here: the caller saves the settings after Done, and the net task does
// not bind those settings a second time.  False, and nothing requested, while the bind requested before still runs
// or the lock is busy.
bool request_om_bind(uint32_t ip, uint32_t mask, uint32_t gw);
// Progress of the OM bind requested last.  Any task.
OmBindProgress om_bind_progress();

} // namespace net

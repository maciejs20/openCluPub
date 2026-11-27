#pragma once

// Builds the `ipconfig` state of the port 24 shell (NetInfo, shell_data.h) from openClu's network snapshot: the
// Wi-Fi state, the DHCP lease or static address as text and the address mode of the settings.  Pure logic, any
// thread; the grenton module passes copies of net::Status and the settings, never calls the Wi-Fi API.
//
// Mapping (openClu, Z-186): Wi-Fi off -> "init" (the CLU prints "Ethernet device 0 not yet initialized."); not
// connected as a client (also the configuration AP alone) -> "unbound" with link off and zero addresses;
// connected -> link on and "dhcp" for the address mode "dhcp" and for "clu" before Object Manager gave an
// address (D-06), "staticip" otherwise.  A binding of `ipconfig` (NetOverride, until a restart) wins over the
// address mode: "unbound" (also while `dhcp` waits for a lease; the link stays as it is), "staticip", "dhcpnoauto"
// (lease without a fallback address) or "dhcp" (with one: lease or fallback, ipcfg_poll_dhcp_internal 0x838b6).

#include "shell_data.h"

namespace telnetshell
{

// Binding of `ipconfig` the network side holds until a restart (None: the saved settings apply).
enum class NetOverride : std::uint8_t
{
  None,
  StaticIp,
  DhcpNoAuto,
  Dhcp,
  Unbound,
};

// Network inputs as text, as net::Status and the settings keep them.  Null pointers count as empty.
struct NetInput
{
  bool wifi_off = true;
  bool uplink_up = false;
  const char *mac = nullptr;  // "aa:bb:cc:dd:ee:ff"
  const char *ip = nullptr;   // dotted IPv4
  const char *mask = nullptr;
  const char *gateway = nullptr;
  const char *dns = nullptr;
  const char *ip_mode = nullptr; // "dhcp", "static", "clu"
  bool om_ip_set = false;        // "clu": Object Manager gave an address
  NetOverride override_kind = NetOverride::None;
};

// Dotted IPv4 to host order; false (and 0) for anything else.
bool parse_ipv4(const char *text, std::uint32_t &out);

// Six hex bytes separated by ':' or '-'; false (and zeros) for anything else.
bool parse_mac(const char *text, std::uint8_t (&out)[6]);

// Shell_parse_ip_address of the CLU (dump 0xe973c): decimal digits and dots, at most 16 characters and 4 parts; any
// other character fails.  Only text ending after exactly three dots with every part up to 255 gives an address;
// anything else that did not fail (too few or too many dots, a longer text) gives 0.0.0.0 and true, like the CLU.
// Parts wrap in 32 bits.
bool clu_parse_ip(const char *text, std::uint32_t &out);

// Shell_parse_enet_address of the CLU (dump 0xe96aa): exactly 17 characters, six pairs of hex digits each followed by
// ':' (the last by the end of the text).  False (and `out` unchanged) otherwise.
bool clu_parse_mac(const char *text, std::uint8_t (&out)[6]);

// The `ipconfig` state of `in` (see the mapping above).
NetInfo make_net_info(const NetInput &in);

} // namespace telnetshell

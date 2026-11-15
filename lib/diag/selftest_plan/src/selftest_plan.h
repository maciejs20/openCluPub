#pragma once
// Decisions of the panel self-test (src/diag/selftest.cpp) that do not need hardware: which optional checks a board
// runs (from its features and network interfaces, so every item maps to a feature the board has), and the verdict
// and detail text of the Ethernet check from a snapshot of the link.
//
// Pure logic, no shared state: callable from any task.

#include <cstddef>
#include <cstdint>

#include "board_types.h"
#include "net_phy.h"
#include "net_uplink.h"

namespace selftest_plan
{

// Result of one check (API names in src/diag: "pass", "warn", "fail"); ordered by severity.
enum class Verdict : uint8_t
{
  Pass = 0,
  Warn,
  Fail,
};

// Optional checks of a board.  Flash, partitions, NVS, RAM and the clock run on every board; the I2C check depends
// on the runtime bus state (bsp::status()).
struct Plan
{
  bool psram;    // a PSRAM chip in the variant ("psram")
  bool screen;   // a display: "lcd", "lcd_psram" and the CH422G/GT911 probes
  bool wifi;     // the Wi-Fi feature and a Wi-Fi interface ("wifi")
  bool ethernet; // the Ethernet feature and an Ethernet interface ("ethernet")
};

// True when one of the `count` interfaces is of the kind `a` or `b`.
constexpr bool has_netif(const board_model::NetIf *netifs, std::uint8_t count, board_model::NetKind a,
                         board_model::NetKind b)
{
  for (std::uint8_t i = 0; i < count; ++i)
  {
    if (netifs[i].kind == a || netifs[i].kind == b)
    {
      return true;
    }
  }
  return false;
}

// Plan of a board: `psram_bytes` of its variant, its features and its `count` network interfaces (constexpr: the
// firmware decides at compile time).  A radio or PHY listed in the interfaces counts only when its feature is
// compiled in (KC868-A8: Wi-Fi radio present, feature off).  Wi-Fi: the native or a hosted radio; Ethernet: the
// interface whose driver the build carries (a W5500 with `eth_spi`, RMII without it; validate() rule 3).
constexpr Plan plan(const board_model::Features &features, std::size_t psram_bytes, const board_model::NetIf *netifs,
                    std::uint8_t count)
{
  using board_model::NetKind;
  return Plan{psram_bytes != 0, features.display,
              features.wifi && has_netif(netifs, count, NetKind::WifiNative, NetKind::WifiHosted),
              features.ethernet &&
                  (features.eth_spi ? has_netif(netifs, count, NetKind::EthSpiW5500, NetKind::EthSpiW5500)
                                    : has_netif(netifs, count, NetKind::EthRmii, NetKind::EthRmii))};
}

// Snapshot of the Ethernet link for the check.
struct EthInput
{
  net_uplink::LinkState state;
  net_uplink::LinkFault fault;
  bool has_ip;
  const char *ip;          // address text (may be empty)
  std::uint16_t speed_mbps; // 0 = not resolved
  bool full_duplex;
  std::uint16_t link_downs; // PHY link losses since boot
  bool phy_read;            // `phy_hint` is valid (the PHY registers were read)
  net_phy::LinkHint phy_hint;
};

// Link losses since boot from which the check warns (a flapping cable or switch port).
constexpr std::uint16_t kEthLinkDownsWarn = 1;

// Verdict of the Ethernet check; writes the Polish detail into `out` of `cap` bytes (truncated to fit):
// Fail "PHY nie odpowiada" when the driver did not start; Warn "brak łącza", "łącze bez adresu IP" or "łączenie";
// Pass "<ip>, 100 Mb/s full" when up.  Every text ends with ", zaniki łącza: <n>" and, when read, ", PHY: <state>".
// Warn also when up with link losses >= kEthLinkDownsWarn.
Verdict ethernet_check(const EthInput &in, char *out, std::size_t cap);

} // namespace selftest_plan

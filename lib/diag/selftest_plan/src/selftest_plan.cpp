// Self-test decisions without hardware (selftest_plan.h): the Ethernet verdict (the plan of
// optional checks is constexpr in the header).

#include "selftest_plan.h"

#include <cstdio>

namespace selftest_plan
{

namespace
{

using net_phy::LinkHint;
using net_uplink::LinkFault;
using net_uplink::LinkState;

// Polish name of a PHY state for the detail text.
const char *hint_text(LinkHint h)
{
  switch (h)
  {
  case LinkHint::Up:
    return "łącze";
  case LinkHint::Reset:
    return "reset";
  case LinkHint::PowerDown:
    return "wyłączony";
  case LinkHint::Isolated:
    return "odizolowany";
  case LinkHint::Loopback:
    return "pętla zwrotna";
  case LinkHint::RemoteFault:
    return "błąd po stronie przełącznika";
  case LinkHint::NoEnergy:
    return "brak sygnału w kablu";
  case LinkHint::ParallelFault:
    return "błąd wykrywania trybu";
  case LinkHint::SignalNoLink:
    return "sygnał bez łącza";
  }
  return "?";
}

// Verdict and leading text of the link state (the up case formats the address and mode itself).
Verdict state_part(const EthInput &in, char *out, std::size_t cap)
{
  if (in.fault == LinkFault::PhyNotFound)
  {
    std::snprintf(out, cap, "PHY nie odpowiada");
    return Verdict::Fail;
  }
  switch (in.state)
  {
  case LinkState::Up:
    std::snprintf(out, cap, "%s, %u Mb/s %s", in.ip != nullptr ? in.ip : "", static_cast<unsigned>(in.speed_mbps),
                  in.full_duplex ? "full" : "half");
    return in.link_downs >= kEthLinkDownsWarn ? Verdict::Warn : Verdict::Pass;
  case LinkState::NoIp:
    std::snprintf(out, cap, "łącze bez adresu IP");
    return Verdict::Warn;
  case LinkState::Connecting:
    std::snprintf(out, cap, "łączenie");
    return Verdict::Warn;
  case LinkState::Down:
  case LinkState::Unused:
    break;
  }
  std::snprintf(out, cap, "brak łącza");
  return Verdict::Warn;
}

} // namespace

// Ethernet verdict and detail text (header).
Verdict ethernet_check(const EthInput &in, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return Verdict::Fail;
  }
  const Verdict v = state_part(in, out, cap);
  std::size_t used = 0;
  while (used < cap && out[used] != '\0')
  {
    ++used;
  }
  // The suffixes append to what fits; snprintf truncates and keeps the NUL.
  if (used + 1 < cap)
  {
    used += static_cast<std::size_t>(
        std::snprintf(out + used, cap - used, ", zaniki łącza: %u", static_cast<unsigned>(in.link_downs)));
  }
  if (in.phy_read && used + 1 < cap)
  {
    std::snprintf(out + used, cap - used, ", PHY: %s", hint_text(in.phy_hint));
  }
  return v;
}

} // namespace selftest_plan

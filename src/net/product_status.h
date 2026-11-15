#pragma once

// Product part of the net::Status snapshot (Z-927): the fields net.h carries for the product, written by
// product_status_fill() (net/product_state.h).  Another product supplies this header under the same name; net.h
// includes it, so it holds only plain types.  openClu: the binding of the port 24 shell, read by `ipconfig` and
// /api/status.
//
// Threads: copied with the snapshot, under the lock of net::status().

#include <cstdint>

namespace net
{

// Binding in effect, as `ipconfig` names it (None: the saved settings apply).  Unbound also while `dhcp` waits for a
// lease; DhcpNoAuto / Dhcp: `dhcp` without / with a fallback address (lease or fallback).
enum class VolatileAddr : uint8_t
{
  None,
  Static,
  DhcpNoAuto,
  Dhcp,
  Unbound,
};

// openClu's fields of the snapshot: the last field of Status, as the plain field it replaced.
struct ProductStatus
{
  VolatileAddr volatile_addr = VolatileAddr::None; // binding of the port 24 shell until a restart
};

} // namespace net

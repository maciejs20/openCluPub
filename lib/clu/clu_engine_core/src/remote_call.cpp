// Lua-free core of the remote CLU object (remote_call.h): session numbers, session life and the req: text.

#include "remote_call.h"

#include <cstdio>
#include <cstring>

namespace grenton::runtime::remote_call
{

// Next session number, skipping 0 after the wrap.
std::uint32_t Sessions::issue()
{
  const std::uint32_t id = next_;
  next_ += 1;
  if (next_ == 0)
  {
    next_ = 1;
  }
  return id;
}

// Session life: (41 - start counter) ticks of 10 ms; start 0 for ":get(" / "getVar(", else 40.
std::uint32_t session_ms(const char *body)
{
  constexpr std::uint32_t kSessionTimeout = 40; // UDPS_SESSION_TIMEOUT: killed when the counter is above it
  constexpr std::uint32_t kTickMs = 10;          // UDP_TIMER_TICK_MS (Udp_TimerEvent my_msec += 10)
  const bool read =
      body != nullptr && (std::strstr(body, ":get(") != nullptr || std::strstr(body, "getVar(") != nullptr);
  const std::uint32_t start = read ? 0u : kSessionTimeout;
  return (kSessionTimeout + 1u - start) * kTickMs;
}

// The req: text of UDPs_SendReq and whether it fits one sealed datagram.
Framed frame_req(const char *own_ip, std::uint32_t session, const char *body, char *out, std::size_t cap,
                 std::size_t plain_max)
{
  Framed framed{};
  if (own_ip == nullptr || body == nullptr || out == nullptr || cap == 0)
  {
    return framed;
  }
  const int wrote = std::snprintf(out, cap, "req:%s:%08lx:%s", own_ip, static_cast<unsigned long>(session), body);
  if (wrote < 0)
  {
    return framed;
  }
  framed.len = static_cast<std::size_t>(wrote);
  // A text cut by `cap` is longer than any plain_max the caller can seal into `cap` bytes.
  framed.fits = framed.len <= plain_max && framed.len < cap;
  return framed;
}

} // namespace grenton::runtime::remote_call

#pragma once

// Lua-free core of the remote CLU object (class 1, RemoteClu) shared by the Lua engine (clu_objects remote.cpp,
// src/grenton/script/vm_host.cpp) and the static engine (src/grenton/lite/): `execute(0, "<text>")` becomes the
// datagram text "req:<own ip>:<session %08lx>:<text>" (UDPs_SendReq, F-33), the session numbers (never 0), the session
// life of the call and the plain text limit of one sealed datagram.  The QoS/UDP choice is proto::tcp::remote_path()
// (tcp_channel.h), the sealing is the engine's.  Plain functions; Sessions is owned by one engine (grenton task).

#include <cstddef>
#include <cstdint>

namespace grenton::runtime::remote_call
{

// Class id of RemoteClu.
constexpr int kClass = 1;
// The only RemoteClu method that sends (execute(0, body)); any other method returns nil and sends nothing.
constexpr int kExecuteMethod = 0;
// Event index of OnNoResponse (raised when no reply came within the session life).
constexpr int kOnNoResponse = 0;
// Result of a call that could not be sent or was not answered.
constexpr const char *kErrorText = "error";

// Session numbers of remote calls: 1, 2, ... and after the 32-bit wrap 1 again (never 0).
class Sessions
{
public:
  // Starts at session 1.
  Sessions() = default;
  // Starts at session `next` (0 counts as 1).
  explicit Sessions(std::uint32_t next) : next_(next == 0 ? 1u : next) {}
  // The next session number.
  std::uint32_t issue();

private:
  std::uint32_t next_ = 1;
};

// Session life of a remote call with `body`: (41 - start counter) ticks of 10 ms; start 0 for ":get(" / "getVar("
// (410 ms), else 40 (10 ms).  nullptr counts as not a read.
std::uint32_t session_ms(const char *body);

// Result of frame_req(): `fits` when the text is in `out` and at most `plain_max` bytes; `len` = the length the text
// has (also when too long; 0 on a format error).
struct Framed
{
  bool fits = false;
  std::size_t len = 0;
};

// Writes "req:<own_ip>:<session as 8 lower-case hex digits>:<body>" into `out` (`cap` bytes, the datagram buffer).
// A text longer than `plain_max` (the longest plain text whose sealed form fits one datagram,
// proto::max_sealable_plain) is not sent: fits false.  nullptr `own_ip` or `body` is a format error.
Framed frame_req(const char *own_ip, std::uint32_t session, const char *body, char *out, std::size_t cap,
                 std::size_t plain_max);

} // namespace grenton::runtime::remote_call

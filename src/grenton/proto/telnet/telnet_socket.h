#pragma once

// Socket helpers shared by the telnet servers of the grenton module (log port 23 in telnet_server.cpp, service
// shell port 24 in telnet_shell_server.cpp): the non-blocking listener and the session output buffer with its
// non-blocking send.  Internal to src/grenton/proto/telnet/.  Grenton task only; no state of its own besides the
// buffers the callers own.

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "telnet_nvt.h"

namespace grenton::internal::telnet_socket
{

// Switches `fd` to non-blocking mode; false when fcntl refuses.
bool set_nonblock(int fd);

// Opens a non-blocking TCP listener on `port` (backlog 1, SO_REUSEADDR).  Returns the fd, or -1 when a socket
// call fails; the failure is logged under `tag` only when `log_failure` is true (the caller logs once per streak).
int open_listener(std::uint16_t port, bool log_failure, const char *tag);

// Accepts a waiting connection on `listen_fd`; returns the fd (blocking mode) or -1 when none waits.  `ip` and
// `port` get the peer address in host order.  The session socket gets TCP keepalive like TELNETSRV_task (F-101), so
// a vanished client fails its recv and frees the port; a refused option is logged with `tag` and the client kept.
int accept_peer(int listen_fd, std::uint32_t &ip, std::uint16_t &port, const char *tag);

// Output buffer of one session over memory the caller owns (PSRAM workspace): bytes waiting for send().
class OutBuf
{
public:
  // Result of flush().
  enum class Flush : std::uint8_t
  {
    Done,    // everything sent
    Waiting, // the socket is full; the rest waits (stall_at() is set)
    Error    // send failed: the caller closes the session
  };

  // Uses `buf` of `cap` bytes; empties the buffer.
  void attach(std::uint8_t *buf, std::size_t cap);
  // Empties the buffer and forgets the stall time.
  void reset();
  // Moves the unsent part to the front.
  void compact();
  // Appends `n` bytes (after compact()); false and nothing appended when they do not fit.
  bool append(const std::uint8_t *data, std::size_t n);
  // Free bytes after compact() and the place where they start (for encoding in place); commit() counts the bytes
  // written there.
  std::size_t free_space() const { return cap_ - len_; }
  std::uint8_t *tail() { return buf_ + len_; }
  void commit(std::size_t n) { len_ += n; }
  // True when bytes wait for send().
  bool pending() const { return pos_ < len_; }
  // Time of the first refused send while bytes wait; 0 = none.
  std::uint32_t stall_at() const { return stall_at_; }
  // Sends until empty or the socket is full.
  Flush flush(int fd, std::uint32_t now);

private:
  std::uint8_t *buf_ = nullptr;
  std::size_t cap_ = 0;
  std::size_t len_ = 0;
  std::size_t pos_ = 0;
  std::uint32_t stall_at_ = 0;
};

// Appends `text` encoded for the client by `nvt` (CR LF, binary rules, `unit` of the CLU writes:
// telnetlog::WriteUnit); the rest is cut when `out` is full.
void append_encoded(OutBuf &out, const telnetlog::Nvt &nvt, std::string_view text,
                    telnetlog::WriteUnit unit = telnetlog::WriteUnit::Text);

} // namespace grenton::internal::telnet_socket

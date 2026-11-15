#pragma once

// UDP test socket of the port 24 `sendto` (Shell_sendto of the CLU, operator 2026-10-16: the datagrams are really
// sent): one socket at a time, opened and closed within one command, bound to any address and port 0 like the CLU,
// the datagram buffer (telnetshell::sendto_payload) in PSRAM for the command only.  The socket borrows a free socket of
// the Modbus TCP reserve (socket_budget::shell_udp_allowed, app_config.h budget table).  Internal to
// src/grenton/script/shell/ (built only with Lua).  Grenton task only.

#include <cstdint>

#include "shell_data.h"

namespace grenton::internal
{

// Takes the buffer and the socket for `count` datagrams of `length` bytes: NoResources above the panel limits
// (cfg::kShellSendtoMaxLength, a zero length too), without a free socket in the budget, buffer or socket; BindFailed
// when bind() fails.  On a failure nothing stays open.
telnetshell::SendtoOpen shell_udp_open(std::uint32_t length, std::uint32_t count);
// Sends the buffer once to `ip` (host order) and `port`; a failed send is ignored like on the CLU.
void shell_udp_send(std::uint32_t ip, std::uint16_t port);
// Closes the socket and frees the buffer (no effect without them).
void shell_udp_close();

} // namespace grenton::internal

#pragma once

// Telnet server of the CLU log port 23: the CLU log stream to one client, with the CLU telnet option offers, NVT
// encoding and the output-only log shell (see telnet_server.cpp and lib/proto/telnet_log).
// Called from the grenton task loop only; no task of its own.

#include <cstdint>

namespace grenton::internal
{

// One pass of the server at `now` (ms since start).  Grenton task.
void telnet_step(std::uint32_t now);

// Dashboard state: listener open, client connected, clients dropped after the send timeout.  Grenton task.
bool telnet_listening();
bool telnet_has_client();
std::uint32_t telnet_stalls();

} // namespace grenton::internal

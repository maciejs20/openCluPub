#pragma once

// Telnet server of the CLU service shell port 24 (Telnetd_shell_fn): login with the operator's credentials from
// src/app/grenton_secrets.h, then the shell of lib/proto/telnet_shell with the command table of the CLU. One session at
// a time (F-101); the listener is closed during a session, so the next client is refused (operator 2026-10-15).
// Called from the grenton task loop only; no task of its own.  The state getters are for the status snapshot
// (grenton task too).  Thin header: declarations only, present in every build; the definitions
// (src/grenton/script/shell/) are built only with Lua, whose console it is (scripts/build/features.py "lua"), so every
// call sits under `if constexpr (board::kFeatures.lua)`.

#include <cstddef>
#include <cstdint>

namespace grenton::internal
{

// One pass of the server at `now` (ms since start).  Grenton task.
void telnet_shell_step(std::uint32_t now);

// Dashboard state of port 24.
struct TelnetShellState
{
  bool listening = false;
  bool client = false;
  // True when both SECRET_TELNET_SHELL_LOGIN and SECRET_TELNET_SHELL_PASSWORD are non-empty.
  bool credentials = false;
};

// Current state of port 24.  Grenton task.
TelnetShellState telnet_shell_state();

// `msg_debug on/off` (UDPs_debug): while on, every frame the panel opens and every frame it seals is printed to the
// shell session in the CLU format (lib/proto/telnet_shell shell_msg_debug.h).  The switch stays across sessions until
// `off` or a restart, like the CLU flag.  Grenton task.
void telnet_shell_set_msg_debug(bool on);
// Prints one frame (`sent` false: received, the buffer of its first decryption) when the switch is on and a
// logged-in session has room in its output for the whole block; otherwise the frame is not printed (the CLU
// printf never drops, the panel does not wait).  Grenton task.
void telnet_shell_frame_debug(bool sent, const std::uint8_t *data, std::size_t len);

} // namespace grenton::internal

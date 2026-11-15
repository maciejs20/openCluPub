#pragma once

// Text of `msg_debug on` (UDPs_debug of the CLU 5.13.02): every decrypted frame received (UDPs_NewMessage_unsafe
// dump:359327: "MSG rcv <- \n", "%s \n", "-------\n") and every frame before it is sealed (UDPs_WrapCryptedSend
// dump:360809: "MSG send -> \n", "%s \n", "-------\n"), the frame printed with "%s" up to its first NUL – key and IV
// bytes included, like the CLU (operator 2026-10-17: nothing is masked).  Pure logic, any thread.

#include "shell_commands.h"

#include <cstddef>
#include <cstdint>

namespace telnetshell
{

// Characters msg_debug_write() writes for the frame `data` of `len` bytes (the longer header, the text up to the
// first NUL, the tail).
std::size_t msg_debug_size(const std::uint8_t *data, std::size_t len);

// Writes the debug block of one frame to `out`: the received or sent header, the frame text up to its first NUL,
// " \n" and the dashes line.
void msg_debug_write(const Output &out, bool sent, const std::uint8_t *data, std::size_t len);

} // namespace telnetshell

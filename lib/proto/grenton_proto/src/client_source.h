#pragma once

// Rewrites of a req:/resp: body that the CLU applies before the frame goes to Lua (docs/grenton.md F-34;
// UDPs_NewMessage_unsafe, 5.15.24 N:144700-144760, 5.13.02 source U:11280-11303). Pure text logic, no I/O;
// called from the grenton task.
//
// Four strstr() rules, in this order, each on the result of the previous one; the new body starts with the
// replacement head and continues with the text after the match (the text before the match is dropped):
//   "mqttRegister("        -> SYSTEM:mqttRegister(<session %u>,<text after the match>
//   "clientRegister(0,0"   -> SYSTEM:clientRegister("a.b.c.d",<port>,<text from 19 bytes after the match start>
//   "clientDestroy(0,0"    -> SYSTEM:clientDestroy("a.b.c.d",<port>,<text from 18 bytes after the match start>
//   "mqttDestroy("         -> SYSTEM:mqttDestroy(<session %u>,<text after the match>
// The CLU writes each with snprintf into a buffer of `len + 65` (mqtt rules) or `len + 80` (client rules) bytes,
// `len` being the length of the received ciphertext, so a long result is truncated, never rejected. A client match
// that ends at the end of the body reads the zeroed tail of the CLU buffer: the rest is empty.

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace grenton::proto
{

// Sender and frame data the rules use.
struct ReqSource
{
  std::uint32_t ip = 0;     // source address, host order (first octet = high byte)
  std::uint16_t port = 0;   // source UDP port
  std::uint32_t session = 0; // session of the frame (decimal in the mqtt rules)
  std::size_t cipher_len = 0;
};

// Bytes each of the two work buffers needs so the CLU caps decide the truncation: cipher length + 80.
constexpr std::size_t req_body_buffer(std::size_t cipher_len)
{
  return cipher_len + 80;
}

// Applies the four rules to `body`. Returns `body` itself when no rule matched, otherwise a view of the final text
// in `a` or `b` (each `cap` bytes, NUL-terminated, never overlapping `body`). A `cap` below req_body_buffer() cuts
// the text earlier than the CLU would; with `cap` 0 or a null buffer the body is returned unchanged.
std::string_view substitute_req_body(std::string_view body, const ReqSource &src, char *a, char *b, std::size_t cap);

} // namespace grenton::proto

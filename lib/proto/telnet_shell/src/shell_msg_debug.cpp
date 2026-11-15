// Frame debug text of the port 24 `msg_debug` (see shell_msg_debug.h).  Pure logic, tested natively
// (test_telnet_shell_cmds).

#include "shell_msg_debug.h"

#include <string_view>

namespace telnetshell
{
namespace
{

constexpr std::string_view kRcvHead = "MSG rcv <- \n";
constexpr std::string_view kSendHead = "MSG send -> \n";
constexpr std::string_view kTail = " \n-------\n";

// Length of the "%s" text: up to the first NUL or `len`.
std::size_t text_len(const std::uint8_t *data, std::size_t len)
{
  std::size_t n = 0;
  while (n < len && data[n] != 0)
  {
    ++n;
  }
  return n;
}

} // namespace

// Header, text and tail.
std::size_t msg_debug_size(const std::uint8_t *data, std::size_t len)
{
  return kSendHead.size() + text_len(data, len) + kTail.size();
}

// The header, the frame text as it is and the tail.
void msg_debug_write(const Output &out, bool sent, const std::uint8_t *data, std::size_t len)
{
  out.put(sent ? kSendHead : kRcvHead);
  out.put(std::string_view(reinterpret_cast<const char *>(data), text_len(data, len)));
  out.put(kTail);
}

} // namespace telnetshell

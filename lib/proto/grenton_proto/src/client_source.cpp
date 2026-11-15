// Body rewrites of req:/resp: frames (client_source.h): the four strstr() rules the CLU applies before Lua runs a
// frame, with its snprintf caps.

#include "client_source.h"

#include <cstdio>

namespace grenton::proto
{

namespace
{

// Head of the new body: the session (mqtt rules) or the sender's address and port (client rules).
enum class Head : std::uint8_t
{
  Session,
  Address,
};

// One rewrite rule: pattern, replacement function name, bytes skipped from the match start, head kind and the
// extra bytes of the CLU buffer over the ciphertext length.
struct Rule
{
  std::string_view pattern;
  const char *name;
  std::size_t skip;
  Head head;
  std::size_t extra;
};

// CLU order. Skip: sizeof(pattern) - 1 for the mqtt rules (right after the parenthesis), sizeof(pattern) for the
// client rules (the comma behind "0,0" is consumed).
constexpr Rule kRules[] = {
    {"mqttRegister(", "SYSTEM:mqttRegister", 13, Head::Session, 65},
    {"clientRegister(0,0", "SYSTEM:clientRegister", 19, Head::Address, 80},
    {"clientDestroy(0,0", "SYSTEM:clientDestroy", 18, Head::Address, 80},
    {"mqttDestroy(", "SYSTEM:mqttDestroy", 12, Head::Session, 65},
};

// Writes the rewrite of `in` by `rule` into `out` with the CLU cap (at most `cap`); returns the written length, or
// -1 when the pattern is absent.
long apply(const Rule &rule, std::string_view in, const ReqSource &src, char *out, std::size_t cap)
{
  const std::size_t at = in.find(rule.pattern);
  if (at == std::string_view::npos)
  {
    return -1;
  }
  const std::size_t from = at + rule.skip;
  const std::string_view rest = from <= in.size() ? in.substr(from) : std::string_view{};
  const std::size_t clu_cap = src.cipher_len + rule.extra;
  const std::size_t limit = clu_cap < cap ? clu_cap : cap;
  int n = 0;
  if (rule.head == Head::Session)
  {
    n = std::snprintf(out, limit, "%s(%lu,%.*s", rule.name, static_cast<unsigned long>(src.session),
                      static_cast<int>(rest.size()), rest.data());
  }
  else
  {
    n = std::snprintf(out, limit, "%s(\"%u.%u.%u.%u\",%u,%.*s", rule.name, static_cast<unsigned>(src.ip >> 24),
                      static_cast<unsigned>((src.ip >> 16) & 0xFFu), static_cast<unsigned>((src.ip >> 8) & 0xFFu),
                      static_cast<unsigned>(src.ip & 0xFFu), static_cast<unsigned>(src.port),
                      static_cast<int>(rest.size()), rest.data());
  }
  if (n < 0)
  {
    out[0] = '\0';
    return 0;
  }
  // snprintf truncates like the CLU: the text keeps limit - 1 characters.
  const auto written = static_cast<std::size_t>(n);
  return static_cast<long>(written < limit ? written : limit - 1);
}

} // namespace

// Each matching rule writes into the buffer that does not hold the current text.
std::string_view substitute_req_body(std::string_view body, const ReqSource &src, char *a, char *b, std::size_t cap)
{
  if (a == nullptr || b == nullptr || cap == 0)
  {
    return body;
  }
  std::string_view current = body;
  char *buffers[2] = {a, b};
  std::size_t next = 0;
  for (const Rule &rule : kRules)
  {
    const long len = apply(rule, current, src, buffers[next], cap);
    if (len < 0)
    {
      continue;
    }
    current = std::string_view(buffers[next], static_cast<std::size_t>(len));
    next ^= 1u;
  }
  return current;
}

} // namespace grenton::proto

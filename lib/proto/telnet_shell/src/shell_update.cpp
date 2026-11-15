// The TF-Bus update file of the port 24 `update` command (see shell_update.h): header fields parsed like
// tfbus_check_file, the chunk line of tfbus_update_process and an MD5 (RFC 1321).  Pure logic, tested natively
// (test_telnet_shell_cmds).

#include "shell_update.h"

#include <cstdio>
#include <cstring>

namespace telnetshell
{
namespace
{

// Value of one hex digit, or -1.
int hex_value(char c)
{
  if (c >= '0' && c <= '9')
  {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f')
  {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F')
  {
    return c - 'A' + 10;
  }
  return -1;
}

// strtoul of the `width` characters at `raw + at` (the 9-byte zeroed buffer of tfbus_check_file).
std::uint32_t field(const std::uint8_t (&raw)[kUpdateHeaderLen], std::size_t at, std::size_t width)
{
  char text[9] = {};
  std::memcpy(text, raw + at, width);
  return strtoul16(text);
}

// Shift amounts of the four MD5 rounds (RFC 1321).
constexpr std::uint8_t kShift[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                                     5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                                     4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                                     6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};

// MD5 sine constants (RFC 1321, floor(abs(sin(i + 1)) * 2^32)).
constexpr std::uint32_t kSine[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};

// 32-bit rotation to the left.
std::uint32_t rotl(std::uint32_t v, unsigned n)
{
  return (v << n) | (v >> (32u - n));
}

} // namespace

// Leading white space, an optional sign, an optional "0x" before a hex digit, then hex digits.
std::uint32_t strtoul16(const char *text)
{
  const char *p = text;
  while (*p == ' ' || (*p >= '\t' && *p <= '\r'))
  {
    ++p;
  }
  bool negative = false;
  if (*p == '+' || *p == '-')
  {
    negative = *p == '-';
    ++p;
  }
  if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && hex_value(p[2]) >= 0)
  {
    p += 2;
  }
  std::uint32_t value = 0;
  for (int d = hex_value(*p); d >= 0; d = hex_value(*++p))
  {
    value = value * 16u + static_cast<std::uint32_t>(d);
  }
  return negative ? 0u - value : value;
}

// Fields at 0, 2, 4 (2 characters), 6 (8 characters) and the 16 hash bytes at 14 + 2i (STRB of each result).
UpdateHeader parse_update_header(const std::uint8_t (&raw)[kUpdateHeaderLen])
{
  UpdateHeader h;
  h.dev_class = static_cast<std::uint8_t>(field(raw, 0, 2));
  h.dev_type = static_cast<std::uint8_t>(field(raw, 2, 2));
  h.dev_hw = static_cast<std::uint8_t>(field(raw, 4, 2));
  h.len = field(raw, 6, 8);
  for (std::size_t i = 0; i < sizeof h.hash; ++i)
  {
    h.hash[i] = static_cast<std::uint8_t>(field(raw, 14 + 2 * i, 2));
  }
  return h;
}

// The first four bytes of the zeroed 16-byte chunk.
void update_chunk_line(const std::uint8_t *chunk, std::size_t len, char *out, std::size_t cap)
{
  unsigned b[4] = {};
  for (std::size_t i = 0; i < 4 && i < len; ++i)
  {
    b[i] = chunk[i];
  }
  std::snprintf(out, cap, "%x - %x - %x - %x\n", b[0], b[1], b[2], b[3]);
}

// The MD5 initial state.
Md5::Md5() : state_{0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u}
{
}

// Buffers the bytes and runs every full 64-byte block.
void Md5::update(const std::uint8_t *data, std::size_t len)
{
  std::size_t used = static_cast<std::size_t>(bytes_ % 64u);
  bytes_ += len;
  while (len > 0)
  {
    const std::size_t take = len < 64 - used ? len : 64 - used;
    std::memcpy(buf_ + used, data, take);
    used += take;
    data += take;
    len -= take;
    if (used == 64)
    {
      block(buf_);
      used = 0;
    }
  }
}

// Padding 0x80, zeros, the bit length (little endian), then the state as bytes.
void Md5::finish(std::uint8_t (&out)[16])
{
  const std::uint64_t bits = bytes_ * 8u;
  const std::uint8_t pad = 0x80;
  update(&pad, 1);
  const std::uint8_t zero = 0;
  while (bytes_ % 64u != 56u)
  {
    update(&zero, 1);
  }
  std::uint8_t length[8];
  for (int i = 0; i < 8; ++i)
  {
    length[i] = static_cast<std::uint8_t>(bits >> (8 * i));
  }
  update(length, sizeof length);
  for (int i = 0; i < 16; ++i)
  {
    out[i] = static_cast<std::uint8_t>(state_[i / 4] >> (8 * (i % 4)));
  }
}

// One 64-byte block: the four rounds of RFC 1321 on the little-endian words of `p`.
void Md5::block(const std::uint8_t *p)
{
  std::uint32_t w[16];
  for (int i = 0; i < 16; ++i)
  {
    w[i] = static_cast<std::uint32_t>(p[4 * i]) | static_cast<std::uint32_t>(p[4 * i + 1]) << 8 |
           static_cast<std::uint32_t>(p[4 * i + 2]) << 16 | static_cast<std::uint32_t>(p[4 * i + 3]) << 24;
  }
  std::uint32_t a = state_[0];
  std::uint32_t b = state_[1];
  std::uint32_t c = state_[2];
  std::uint32_t d = state_[3];
  for (int i = 0; i < 64; ++i)
  {
    std::uint32_t f = 0;
    int g = 0;
    if (i < 16)
    {
      f = (b & c) | (~b & d);
      g = i;
    }
    else if (i < 32)
    {
      f = (d & b) | (~d & c);
      g = (5 * i + 1) % 16;
    }
    else if (i < 48)
    {
      f = b ^ c ^ d;
      g = (3 * i + 5) % 16;
    }
    else
    {
      f = c ^ (b | ~d);
      g = (7 * i) % 16;
    }
    const std::uint32_t next = d;
    d = c;
    c = b;
    b = b + rotl(a + f + kSine[i] + w[g], kShift[i]);
    a = next;
  }
  state_[0] += a;
  state_[1] += b;
  state_[2] += c;
  state_[3] += d;
}

} // namespace telnetshell

#pragma once

// Reference MD5 (RFC 1321) for the native tests: stands in for the ROM MD5 the firmware gives lib object_settings
// (esp_rom_md5_*), with the Md5Fn adapter md5_parts().  Header only; single-threaded tests.

#include "object_settings/settings_usr.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace test_support
{

// MD5 state of RFC 1321.
struct Md5
{
  std::uint32_t a = 0x67452301u;
  std::uint32_t b = 0xefcdab89u;
  std::uint32_t c = 0x98badcfeu;
  std::uint32_t d = 0x10325476u;
  std::uint64_t bytes = 0;
  std::uint8_t block[64] = {};
  std::size_t used = 0;
};

// Left rotation of `x` by `n`.
inline std::uint32_t md5_rotl(std::uint32_t x, int n)
{
  return (x << n) | (x >> (32 - n));
}

// One 64-byte block of RFC 1321.
inline void md5_block(Md5 &m, const std::uint8_t *p)
{
  static const std::uint32_t k[64] = {
      0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
      0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
      0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
      0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
      0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
      0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
      0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
      0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
  static const int r[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9,  14, 20, 5, 9,
                            14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                            4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
  std::uint32_t w[16];
  for (int i = 0; i < 16; ++i)
  {
    w[i] = static_cast<std::uint32_t>(p[i * 4]) | (static_cast<std::uint32_t>(p[i * 4 + 1]) << 8) |
           (static_cast<std::uint32_t>(p[i * 4 + 2]) << 16) | (static_cast<std::uint32_t>(p[i * 4 + 3]) << 24);
  }
  std::uint32_t a = m.a;
  std::uint32_t b = m.b;
  std::uint32_t c = m.c;
  std::uint32_t d = m.d;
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
    const std::uint32_t tmp = d;
    d = c;
    c = b;
    b = b + md5_rotl(a + f + k[i] + w[g], r[i]);
    a = tmp;
  }
  m.a += a;
  m.b += b;
  m.c += c;
  m.d += d;
}

// MD5_Update.
inline void md5_update(Md5 &m, const void *data, std::size_t n)
{
  const auto *p = static_cast<const std::uint8_t *>(data);
  m.bytes += n;
  while (n > 0)
  {
    const std::size_t take = 64 - m.used < n ? 64 - m.used : n;
    std::memcpy(m.block + m.used, p, take);
    m.used += take;
    p += take;
    n -= take;
    if (m.used == 64)
    {
      md5_block(m, m.block);
      m.used = 0;
    }
  }
}

// MD5_Final into `out`.
inline void md5_final(Md5 &m, std::uint8_t out[16])
{
  const std::uint64_t bits = m.bytes * 8;
  const std::uint8_t pad = 0x80;
  md5_update(m, &pad, 1);
  const std::uint8_t zero = 0;
  while (m.used != 56)
  {
    md5_update(m, &zero, 1);
  }
  std::uint8_t len[8];
  for (int i = 0; i < 8; ++i)
  {
    len[i] = static_cast<std::uint8_t>(bits >> (8 * i));
  }
  md5_update(m, len, 8);
  const std::uint32_t words[4] = {m.a, m.b, m.c, m.d};
  for (int i = 0; i < 4; ++i)
  {
    for (int j = 0; j < 4; ++j)
    {
      out[i * 4 + j] = static_cast<std::uint8_t>(words[i] >> (8 * j));
    }
  }
}

// Md5Fn of lib object_settings over the reference MD5.
inline void md5_parts(const clu_objects::object_settings::Bytes *parts, int count, std::uint8_t out[16])
{
  Md5 m;
  for (int i = 0; i < count; ++i)
  {
    md5_update(m, parts[i].data, parts[i].len);
  }
  md5_final(m, out);
}

} // namespace test_support

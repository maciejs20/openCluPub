#pragma once

// Reference decoder of the screen preview run-length code (lib/ui/screen_capture rle_encode, docs/api.md
// GET /api/screen), used by the round-trip tests of test_screen_capture; the page decodes in web/js.  Moved out of the
// library: no firmware caller (Z-933, U-04).

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace screen_capture_ref
{

// Token format of the code (docs/api.md GET /api/screen, the same values as in screen_capture.cpp): bit 7 = run,
// bit 6 = long run with a second length byte; a short run holds 2.., a long run 66.. copies.
constexpr uint8_t kRunFlag = 0x80;
constexpr uint8_t kLongFlag = 0x40;
constexpr std::size_t kShortRunMin = 2;
constexpr std::size_t kLongRunMin = 66;

// Unpacks `len` bytes of run-length code into exactly `count` pixels at `out` (2 bytes each).  false when the code is
// cut, has bytes left over, or gives more or fewer than `count` pixels.  Walks the tokens; every token is checked
// against the input left and the pixels still expected.
inline bool rle_decode(const uint8_t *in, size_t len, uint8_t *out, size_t count)
{
  if (in == nullptr || out == nullptr)
  {
    return false;
  }
  size_t pos = 0;
  size_t done = 0;
  while (pos < len)
  {
    const uint8_t t = in[pos++];
    if ((t & kRunFlag) == 0)
    {
      const size_t n = static_cast<size_t>(t) + 1;
      if (len - pos < 2 * n || count - done < n)
      {
        return false;
      }
      std::memcpy(out + 2 * done, in + pos, 2 * n);
      pos += 2 * n;
      done += n;
      continue;
    }
    size_t n = static_cast<size_t>(t & 0x3Fu) + kShortRunMin;
    if ((t & kLongFlag) != 0)
    {
      if (pos >= len)
      {
        return false;
      }
      n = ((static_cast<size_t>(t & 0x3Fu) << 8) | in[pos++]) + kLongRunMin;
    }
    if (len - pos < 2 || count - done < n)
    {
      return false;
    }
    for (size_t k = 0; k < n; ++k)
    {
      out[2 * (done + k)] = in[pos];
      out[2 * (done + k) + 1] = in[pos + 1];
    }
    pos += 2;
    done += n;
  }
  return done == count;
}

} // namespace screen_capture_ref

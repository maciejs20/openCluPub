// Head-and-tail fit of a Lua error text into a fixed buffer (see message_fit.h).

#include "message_fit.h"

#include <cstring>

namespace grenton::runtime
{
namespace
{

// True for a UTF-8 continuation byte (10xxxxxx): a cut must not fall before it.
bool continuation(char c)
{
  return (static_cast<unsigned char>(c) & 0xC0u) == 0x80u;
}

// Length of the start of `src` kept in `n` bytes: lowered until the next byte starts a character.
std::size_t head_cut(const char *src, std::size_t n)
{
  while (n > 0 && continuation(src[n]))
  {
    --n;
  }
  return n;
}

// Start offset of the end of `src` (length `len`) kept in `n` bytes: raised past continuation bytes.
std::size_t tail_start(const char *src, std::size_t len, std::size_t n)
{
  std::size_t at = len - n;
  while (at < len && continuation(src[at]))
  {
    ++at;
  }
  return at;
}

} // namespace

// See message_fit.h.
std::size_t fit_message(char *dst, std::size_t cap, const char *src)
{
  if (dst == nullptr || cap == 0)
  {
    return 0;
  }
  const char *text = src != nullptr ? src : "";
  const std::size_t len = std::strlen(text);
  const std::size_t room = cap - 1;
  if (len <= room)
  {
    std::memcpy(dst, text, len + 1);
    return len;
  }
  constexpr std::size_t kJoint = sizeof kFitJoint - 1;
  if (room < kJoint + 2)
  {
    const std::size_t n = head_cut(text, room);
    std::memcpy(dst, text, n);
    dst[n] = '\0';
    return n;
  }
  const std::size_t keep = room - kJoint;
  const std::size_t tail = keep * 2 / 3;
  const std::size_t head = head_cut(text, keep - tail);
  const std::size_t from = tail_start(text, len, tail);
  std::memcpy(dst, text, head);
  std::memcpy(dst + head, kFitJoint, kJoint);
  std::memcpy(dst + head + kJoint, text + from, len - from);
  const std::size_t n = head + kJoint + (len - from);
  dst[n] = '\0';
  return n;
}

} // namespace grenton::runtime

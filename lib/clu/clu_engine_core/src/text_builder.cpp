// Growing text buffer of the client report (text_builder.h): growth rule of the CLU strBuilder and
// the block kept between reports.

#include "text_builder.h"

#include <cstring>

namespace grenton::runtime
{

// Growth rule of strBuilderReserve (dump:391860): half again, at least the need; bounded by `max`.
std::size_t text_builder_grow(std::size_t cap, std::size_t need, std::size_t max)
{
  if (need > max)
  {
    return 0;
  }
  if (cap >= need)
  {
    return cap;
  }
  std::size_t next = cap == 0 ? kTextBuilderFirstBlock : cap + cap / 2;
  if (next < need)
  {
    next = need;
  }
  return next > max ? max : next;
}

// Stores the allocator and the bound; an existing block is kept.
void TextBuilder::configure(BlockAlloc alloc, void *ud, std::size_t max)
{
  alloc_ = alloc;
  ud_ = ud;
  max_ = max;
}

// Empties the text, keeping the block for the next report.
void TextBuilder::clear()
{
  len_ = 0;
  if (buf_ != nullptr)
  {
    buf_[0] = '\0';
  }
}

// Grows the block (keeping the text) so that `n` more bytes and the NUL fit.
bool TextBuilder::reserve(std::size_t n)
{
  if (n > max_ || len_ + n + 1 > max_)
  {
    return false;
  }
  const std::size_t need = len_ + n + 1;
  const std::size_t next = text_builder_grow(cap_, need, max_);
  if (next == 0)
  {
    return false;
  }
  if (next == cap_)
  {
    return true;
  }
  if (alloc_ == nullptr)
  {
    return false;
  }
  // The allocator reallocates with the old size, so the Lua heap budget stays exact.
  void *grown = alloc_(ud_, buf_, buf_ != nullptr ? cap_ : 0, next);
  if (grown == nullptr)
  {
    return false;
  }
  buf_ = static_cast<char *>(grown);
  cap_ = next;
  buf_[len_] = '\0';
  return true;
}

// Reserves `n` bytes or whatever the bound still allows (a writer that knows its exact length later).
bool TextBuilder::reserve_up_to(std::size_t n)
{
  if (len_ + 1 >= max_)
  {
    return false;
  }
  const std::size_t room = max_ - len_ - 1;
  return reserve(n < room ? n : room);
}

// Appends `n` bytes when they fit under the bound.
bool TextBuilder::append(const char *text, std::size_t n)
{
  if (!reserve(n))
  {
    return false;
  }
  std::memcpy(buf_ + len_, text, n);
  commit(n);
  return true;
}

// Free space after the text (nullptr before the first reserve).
char *TextBuilder::tail()
{
  return buf_ != nullptr ? buf_ + len_ : nullptr;
}

// Bytes free after the text, the NUL included.
std::size_t TextBuilder::tail_room() const
{
  return cap_ - len_;
}

// Accepts `n` bytes written at tail(); the caller stays within tail_room() - 1.
void TextBuilder::commit(std::size_t n)
{
  len_ += n;
  buf_[len_] = '\0';
}

// Overwrites the last character, as buildValueTable closes the list.
void TextBuilder::replace_last(char c)
{
  if (len_ > 0)
  {
    buf_[len_ - 1] = c;
  }
}

// Text so far ("" before the first block).
const char *TextBuilder::data() const
{
  return buf_ != nullptr ? buf_ : "";
}

// Length of the text without the NUL.
std::size_t TextBuilder::size() const
{
  return len_;
}

// Size of the held block.
std::size_t TextBuilder::capacity() const
{
  return cap_;
}

// Returns the block to the allocator.
void TextBuilder::release()
{
  if (buf_ != nullptr && alloc_ != nullptr)
  {
    alloc_(ud_, buf_, cap_, 0);
  }
  buf_ = nullptr;
  cap_ = 0;
  len_ = 0;
}

} // namespace grenton::runtime

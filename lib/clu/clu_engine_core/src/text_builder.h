#pragma once

// Growing text buffer of the client report (Z-13, Z-49).  The CLU builds clientReport in a strBuilder
// that starts at 128 B and grows by half (or to the needed size) through sys_realloc, without a length
// limit (buildReport and strBuilderReserve, dump:391860-392158).  openClu does the same through the
// allocator of the owning engine (BlockAlloc: the Lua engine passes the allocator of its Lua state, PSRAM on the
// board and counted in the Lua heap budget) and keeps the block between uses, so a steady report allocates
// nothing; only growth reallocates.  `max` is an openClu bound (the CLU has none) set by the host; a text that would
// not fit under it is refused.  Lua-free (clu_engine_core).
//
// Threads: only the grenton task (the owner of the allocator).  Invariant: data()[size()] == '\0'
// whenever capacity() > 0.

#include <cstddef>

#include "block_alloc.h"

namespace grenton::runtime
{

// First block of the CLU strBuilder (strBuilderInit(&sb, 128) in buildReport, dump:392126).
constexpr std::size_t kTextBuilderFirstBlock = 128;

// New capacity for `need` bytes when `cap` are held, the way strBuilderReserve grows (cap + cap / 2,
// at least `need`, the first block 128 B), but never above `max`.  Returns `cap` when it already
// holds `need`, and 0 when `need` exceeds `max`.
std::size_t text_builder_grow(std::size_t cap, std::size_t need, std::size_t max);

class TextBuilder
{
public:
  TextBuilder() = default;
  TextBuilder(const TextBuilder &) = delete;
  TextBuilder &operator=(const TextBuilder &) = delete;

  // Allocator of the blocks (the Lua engine: lua_getallocf of its state) and the size bound including the NUL.
  void configure(BlockAlloc alloc, void *ud, std::size_t max);
  // Empties the text; keeps the block.
  void clear();
  // Appends `n` bytes.  False when the text would exceed the bound or memory runs out (the text is
  // then unchanged).
  bool append(const char *text, std::size_t n);
  // Makes room for `n` more bytes plus the NUL, for a writer that fills tail() itself and then calls
  // commit().  False as for append().
  bool reserve(std::size_t n);
  // As reserve(), but asks for less than `n` when the bound leaves less room; false when no byte fits.
  bool reserve_up_to(std::size_t n);
  // Free space after the text, valid after reserve().
  char *tail();
  std::size_t tail_room() const;
  // Marks `n` bytes written at tail() as part of the text.
  void commit(std::size_t n);
  // Replaces the last character (the CLU closing brace trick).  Nothing on an empty text.
  void replace_last(char c);
  const char *data() const;
  std::size_t size() const;
  std::size_t capacity() const;
  // Frees the block.  Call before the allocator goes away (the Lua engine: before its state is closed).
  void release();

private:
  BlockAlloc alloc_ = nullptr;
  void *ud_ = nullptr;
  std::size_t max_ = 0;
  char *buf_ = nullptr;
  std::size_t cap_ = 0;
  std::size_t len_ = 0;
};

} // namespace grenton::runtime

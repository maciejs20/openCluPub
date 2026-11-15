// Allocator of the on-demand object tables (object_table.h): the injected firmware allocator or the
// std::calloc / std::free default, with a count of live blocks for tests and diagnostics, the per-name
// counts of single blocks, and the list of tables holding memory that collect() reports.

#include "object_table.h"

#include <cstdlib>
#include <cstring>

namespace object_table
{
namespace
{

AllocateFn s_allocate = nullptr;
ReleaseFn s_release = nullptr;
std::size_t s_live = 0;

// Live blocks and bytes of one allocate_block() kind.
struct BlockKind
{
  const char *name;
  std::size_t blocks;
  std::size_t bytes;
};

// Counters of the block kinds (an entry with 0 blocks is free for another kind).
BlockKind s_kinds[kMaxBlockKinds] = {};
std::size_t s_dropped_kinds = 0;
// Head of the list of tables holding memory (newest last: link() appends).
detail::TableBase *s_tables = nullptr;

// Counter entry of `name`: the existing one, else a free one taken for it; nullptr when all are taken.
BlockKind *kind_for(const char *name, bool create)
{
  BlockKind *free_slot = nullptr;
  for (BlockKind &k : s_kinds)
  {
    if (k.blocks > 0 && std::strcmp(k.name, name) == 0)
    {
      return &k;
    }
    if (k.blocks == 0 && free_slot == nullptr)
    {
      free_slot = &k;
    }
  }
  if (!create || free_slot == nullptr)
  {
    return nullptr;
  }
  *free_slot = BlockKind{name, 0, 0};
  return free_slot;
}

} // namespace

// Installs the allocator pair; a missing half restores the std default for both so blocks are never
// released by a different heap than the one that gave them.
void set_allocator(AllocateFn allocate, ReleaseFn release)
{
  if (allocate == nullptr || release == nullptr)
  {
    s_allocate = nullptr;
    s_release = nullptr;
    return;
  }
  s_allocate = allocate;
  s_release = release;
}

// Zeroed block from the installed allocator (the firmware one does not zero), nullptr without memory.
void *allocate_zeroed(std::size_t bytes, const char *name)
{
  if (bytes == 0)
  {
    return nullptr;
  }
  void *mem = s_allocate != nullptr ? s_allocate(bytes, name) : std::calloc(1, bytes);
  if (mem == nullptr)
  {
    return nullptr;
  }
  std::memset(mem, 0, bytes);
  ++s_live;
  return mem;
}

// Releases a block of allocate_zeroed(); nullptr is ignored so callers need no check.
void release(void *ptr)
{
  if (ptr == nullptr)
  {
    return;
  }
  if (s_release != nullptr)
  {
    s_release(ptr);
  }
  else
  {
    std::free(ptr);
  }
  --s_live;
}

// Blocks currently held.
std::size_t live_blocks()
{
  return s_live;
}

// Zeroed block counted under `name`; a kind that finds no free counter is allocated uncounted.
void *allocate_block(std::size_t bytes, const char *name)
{
  void *mem = allocate_zeroed(bytes, name);
  if (mem == nullptr)
  {
    return nullptr;
  }
  BlockKind *kind = kind_for(name, true);
  if (kind == nullptr)
  {
    ++s_dropped_kinds;
    return mem;
  }
  kind->blocks += 1;
  kind->bytes += bytes;
  return mem;
}

// Frees the block and takes it off its kind's counters (an uncounted kind only frees).
void release_block(void *ptr, std::size_t bytes, const char *name)
{
  if (ptr == nullptr)
  {
    return;
  }
  release(ptr);
  BlockKind *kind = kind_for(name, false);
  if (kind == nullptr)
  {
    return;
  }
  kind->blocks -= 1;
  // The bytes are subtracted with a floor so a caller passing a different size cannot wrap the count.
  kind->bytes = kind->bytes > bytes ? kind->bytes - bytes : 0;
  if (kind->blocks == 0)
  {
    kind->bytes = 0;
  }
}

// allocate_block() calls that found no free counter.
std::size_t dropped_kinds()
{
  return s_dropped_kinds;
}

// Tables holding memory first, then the counted block kinds, up to `max` entries.
std::size_t collect(UseStats *out, std::size_t max)
{
  std::size_t n = 0;
  for (const detail::TableBase *t = s_tables; t != nullptr && n < max; t = t->next_)
  {
    out[n++] = UseStats{t->name_, t->count_, t->item_bytes_, t->capacity_ * t->entry_bytes_, t->max_};
  }
  for (const BlockKind &k : s_kinds)
  {
    if (k.blocks == 0 || n >= max)
    {
      continue;
    }
    out[n++] = UseStats{k.name, k.blocks, k.bytes / k.blocks, 0, 0};
  }
  return n;
}

namespace detail
{

// Appends `table` to the list so collect() keeps the order in which tables first took memory.
void link(TableBase *table)
{
  if (table->linked_)
  {
    return;
  }
  table->next_ = nullptr;
  TableBase **tail = &s_tables;
  while (*tail != nullptr)
  {
    tail = &(*tail)->next_;
  }
  *tail = table;
  table->linked_ = true;
}

// Removes `table` from the list.
void unlink(TableBase *table)
{
  if (!table->linked_)
  {
    return;
  }
  for (TableBase **p = &s_tables; *p != nullptr; p = &(*p)->next_)
  {
    if (*p == table)
    {
      *p = table->next_;
      break;
    }
  }
  table->next_ = nullptr;
  table->linked_ = false;
}

} // namespace detail

} // namespace object_table

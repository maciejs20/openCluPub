#pragma once

// Purpose: the FIFO ring of the event queue of the CLU (lua_cmd_system_event, US:13453 push_event_args) without
// Lua: entries are appended at the tail and taken from the head; the ring grows on demand by a chunk of entries
// through the owner's BlockAlloc (memory on demand, no table in reserve for a maximum) and copies the waiting
// entries in FIFO order to the start of the new block.  The Lua engine keeps its QueuedEvent entries here (the
// allocator of its Lua state: PSRAM and the Lua budget on the board); the static engine can keep its own entries.
//
// Threads: the owner engine's task only.  Invariants: 0 <= size() <= capacity(); without an allocator (before
// configure() or after release()) nothing can be appended once the ring is full.  `Entry` is trivially copyable;
// it may be an incomplete type where the ring is only declared.

#include <cstddef>
#include <type_traits>

#include "block_alloc.h"

namespace grenton::runtime
{

template <typename Entry, int kChunk = 16>
class EventRing
{
  static_assert(kChunk > 0, "the ring grows by at least one entry");

public:
  EventRing() = default;
  EventRing(const EventRing &) = delete;
  EventRing &operator=(const EventRing &) = delete;

  // Sets the allocator of the blocks; a held block must come from the same allocator.
  void configure(BlockAlloc alloc, void *ud)
  {
    alloc_ = alloc;
    ud_ = ud;
  }

  // Appends `entry` at the tail, growing the ring by kChunk entries when it is full.  False without memory or
  // without an allocator (the ring is then unchanged).
  bool push(const Entry &entry)
  {
    // Checked here, not in the class body, so that a ring of a type declared only by name can be a member.
    static_assert(std::is_trivially_copyable_v<Entry>, "ring entries are copied as plain data");
    if (!grow())
    {
      return false;
    }
    entries_[(head_ + count_) % cap_] = entry;
    count_ += 1;
    return true;
  }

  // Takes the head entry into `out`; false when the ring is empty.
  bool pop(Entry &out)
  {
    if (count_ == 0)
    {
      return false;
    }
    out = entries_[head_];
    head_ = (head_ + 1) % cap_;
    count_ -= 1;
    return true;
  }

  // Waiting entries and the entries the block holds.
  int size() const { return count_; }
  int capacity() const { return cap_; }

  // Frees the block (the waiting entries are dropped) and forgets the allocator: call before the allocator goes away
  // (the Lua engine: before its state is closed); configure() again before the next use.
  void release()
  {
    if (entries_ != nullptr && alloc_ != nullptr)
    {
      alloc_(ud_, entries_, static_cast<std::size_t>(cap_) * sizeof(Entry), 0);
    }
    entries_ = nullptr;
    head_ = 0;
    count_ = 0;
    cap_ = 0;
    alloc_ = nullptr;
    ud_ = nullptr;
  }

private:
  // Makes room for one more entry: a new block of kChunk more entries, the waiting ones copied to its start in FIFO
  // order, the rest value-initialised, the old block freed.  False without memory (the ring stays as it was).
  bool grow()
  {
    if (count_ < cap_)
    {
      return true;
    }
    if (alloc_ == nullptr)
    {
      return false;
    }
    const int cap = cap_ + kChunk;
    auto *grown = static_cast<Entry *>(alloc_(ud_, nullptr, 0, static_cast<std::size_t>(cap) * sizeof(Entry)));
    if (grown == nullptr)
    {
      return false;
    }
    for (int i = 0; i < count_; ++i)
    {
      grown[i] = entries_[(head_ + i) % cap_];
    }
    for (int i = count_; i < cap; ++i)
    {
      grown[i] = Entry{};
    }
    if (entries_ != nullptr)
    {
      alloc_(ud_, entries_, static_cast<std::size_t>(cap_) * sizeof(Entry), 0);
    }
    entries_ = grown;
    cap_ = cap;
    head_ = 0;
    return true;
  }

  BlockAlloc alloc_ = nullptr;
  void *ud_ = nullptr;
  Entry *entries_ = nullptr;
  int head_ = 0;
  int count_ = 0;
  int cap_ = 0;
};

} // namespace grenton::runtime

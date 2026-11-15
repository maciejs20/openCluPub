#pragma once

// On-demand memory for runtime objects (CLAUDE.md 4, operator decision 2026-10-13): memory for an object
// (thermostat, calendar, sensor, button...) is taken only when that object is created and given back on
// script reload; nothing is sized to the maximum object count in advance.
//
// - set_allocator() injects the firmware allocator (psram::allocate / psram::release on the panel);
//   without it std::calloc / std::free are used (native tests).
// - ObjectTable<T> keeps one block per object and a growable index of {key, pointer} pairs (the index
//   starts at kInitialCapacity entries and doubles up to the table maximum).
// - allocate_block() / release_block() serve single objects outside a table (Storage store, PANEL
//   FreeDraw lists) and count them per name.
// - collect() lists every table holding memory and every named block kind, for the memory page
//   (count x item size); the grenton task publishes it to the firmware memory registry.
//
// Threads: a table belongs to one task (the grenton task for the Lua plugins) and is not locked; every
// call, including clear(), allocate_block(), release_block() and collect(), must come from that task.
// set_allocator() is called once at start, before
// any table is used.
// Invariants: count() <= max_count; every entry has a non-null item; clear() frees every block; a table
// is in the collect() list exactly while it holds an index block.

#include <cstddef>
#include <new>

namespace object_table
{

// Allocator: returns `bytes` of memory (not necessarily zeroed) or nullptr; `name` labels the log line.
using AllocateFn = void *(*)(std::size_t bytes, const char *name);
// Releases a block of AllocateFn (nullptr allowed).
using ReleaseFn = void (*)(void *ptr);

// Index capacity after the first object of a table.
inline constexpr std::size_t kInitialCapacity = 4;

// Installs the allocator pair; nullptr for either restores the std::calloc / std::free default.
void set_allocator(AllocateFn allocate, ReleaseFn release);

// Zeroed block of `bytes` from the installed allocator, or nullptr without memory.
void *allocate_zeroed(std::size_t bytes, const char *name);

// Gives a block of allocate_zeroed() back (nullptr is ignored).
void release(void *ptr);

// Number of blocks taken through allocate_zeroed() and not yet released (tests and diagnostics).
std::size_t live_blocks();

// Number of named block kinds allocate_block() keeps counts for; a further kind is still allocated but
// not counted (dropped_kinds() tells how many times that happened).
inline constexpr std::size_t kMaxBlockKinds = 8;

// Zeroed block of `bytes` for one object outside a table, counted under `name` (a string with static
// lifetime; kinds are compared by text).  nullptr without memory or for 0 bytes.
void *allocate_block(std::size_t bytes, const char *name);

// Gives back a block of allocate_block() made with the same `bytes` and `name` (nullptr is ignored).
void release_block(void *ptr, std::size_t bytes, const char *name);

// allocate_block() calls whose kind did not fit the kMaxBlockKinds counters.
std::size_t dropped_kinds();

// Memory use of one table or one named block kind: `count` objects of `item_bytes` each plus the index
// (`index_bytes`, 0 for block kinds); `max_count` is the table maximum (0 for block kinds).
struct UseStats
{
  const char *name = nullptr;
  std::size_t count = 0;
  std::size_t item_bytes = 0;
  std::size_t index_bytes = 0;
  std::size_t max_count = 0;
};

// Writes up to `max` entries to `out`: first every table holding memory (in the order they first
// allocated), then every block kind with live blocks.  Returns the number written.
std::size_t collect(UseStats *out, std::size_t max);

namespace detail
{

// Part of every ObjectTable that collect() reads: the name, the sizes and the counts, and the link of
// the list of tables holding memory.
struct TableBase
{
  // Base of a table named `name` with at most `max_count` items of `item_bytes`, index entries of
  // `entry_bytes`.
  constexpr TableBase(const char *name, std::size_t max_count, std::size_t item_bytes, std::size_t entry_bytes)
      : name_(name), max_(max_count), item_bytes_(item_bytes), entry_bytes_(entry_bytes)
  {
  }

  const char *name_;
  std::size_t max_;
  std::size_t item_bytes_;
  std::size_t entry_bytes_;
  std::size_t count_ = 0;
  std::size_t capacity_ = 0;
  TableBase *next_ = nullptr;
  bool linked_ = false;
};

// Adds `table` to the collect() list (no-op when it is already there).
void link(TableBase *table);
// Removes `table` from the collect() list (no-op when it is not there).
void unlink(TableBase *table);

} // namespace detail

template <typename T>
// Objects of type T keyed by an int (the Vm slot), each in its own block, created on demand.
class ObjectTable : private detail::TableBase
{
public:
  // Table named `name` (log label of its blocks) holding at most `max_count` objects.
  constexpr ObjectTable(const char *name, std::size_t max_count)
      : detail::TableBase(name, max_count, sizeof(T), sizeof(Entry))
  {
  }

  // Leaves the collect() list (a table on the stack of a test); the blocks stay with the owner's clear().
  ~ObjectTable()
  {
    detail::unlink(this);
  }

  ObjectTable(const ObjectTable &) = delete;
  ObjectTable &operator=(const ObjectTable &) = delete;

  // Object of `key`, or nullptr when it was never created.
  T *find(int key) const
  {
    for (std::size_t i = 0; i < count_; ++i)
    {
      if (entries_[i].key == key)
      {
        return entries_[i].item;
      }
    }
    return nullptr;
  }

  // Object of `key`; created (value-initialised T{}) when missing.  nullptr when the table is full or
  // there is no memory for the object or for a larger index.
  T *find_or_create(int key)
  {
    T *found = find(key);
    if (found != nullptr)
    {
      return found;
    }
    if (count_ >= max_ || !reserve_one())
    {
      return nullptr;
    }
    void *mem = allocate_zeroed(sizeof(T), name_);
    if (mem == nullptr)
    {
      return nullptr;
    }
    T *item = new (mem) T{};
    entries_[count_] = Entry{key, item};
    ++count_;
    return item;
  }

  // Destroys and frees every object and the index (script reload).
  void clear()
  {
    for (std::size_t i = 0; i < count_; ++i)
    {
      entries_[i].item->~T();
      release(entries_[i].item);
    }
    release(entries_);
    entries_ = nullptr;
    count_ = 0;
    capacity_ = 0;
    detail::unlink(this);
  }

  // Number of created objects.
  std::size_t count() const
  {
    return count_;
  }

  // Index capacity (entries allocated, >= count()).
  std::size_t capacity() const
  {
    return capacity_;
  }

  // Object at position `i` (0..count()-1) in creation order.
  T *at(std::size_t i) const
  {
    return i < count_ ? entries_[i].item : nullptr;
  }

  // Key of the object at position `i`; -1 out of range.
  int key_at(std::size_t i) const
  {
    return i < count_ ? entries_[i].key : -1;
  }

private:
  // One index entry: the key and the object block.
  struct Entry
  {
    int key;
    T *item;
  };

  // Makes room for one more entry: the index grows by doubling (capped at max_) into a new block, the old
  // one is copied and released.  Returns false without memory.
  bool reserve_one()
  {
    if (count_ < capacity_)
    {
      return true;
    }
    std::size_t next = capacity_ == 0 ? kInitialCapacity : capacity_ * 2;
    if (next > max_)
    {
      next = max_;
    }
    auto *grown = static_cast<Entry *>(allocate_zeroed(next * sizeof(Entry), name_));
    if (grown == nullptr)
    {
      return false;
    }
    for (std::size_t i = 0; i < count_; ++i)
    {
      grown[i] = entries_[i];
    }
    release(entries_);
    entries_ = grown;
    capacity_ = next;
    // The table holds memory from now on: collect() reports it until clear().
    detail::link(this);
    return true;
  }

  Entry *entries_ = nullptr;
};

} // namespace object_table

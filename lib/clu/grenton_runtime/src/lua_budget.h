#pragma once

// Lua heap budget.  The CLU has no limit (l_alloc only calls sys_realloc), but the operator (2026-10-08)
// capped the panel at 2 MB because LVGL shares the same PSRAM.  A refusal returns nullptr, the usual Lua
// "not enough memory" error.
//
// Two kinds of refusal are counted apart (0.1.263): denied() – growth past the limit; failed() – the
// backend (PSRAM on the panel) had no block although the limit allowed it.  The dashboard tells them apart.
//
// Point 1: when ptr == nullptr, Lua 5.3 passes the type code in osize, not a size (lmem.c), so the old
// size is 0 then.
// Point 6: a shrink the backend refuses (nullptr) still keeps the old block: Lua 5.3 assumes a shrink
// always succeeds.
//
// Threads: one LuaBudget belongs to the task that runs its Lua state (the grenton task); the getters may
// be read by that task only.

#include <cstddef>
#include <cstdint>

namespace grenton::runtime
{

// Allocator functions the budget counts on (psram_allocate etc. on the panel, malloc in native tests).
struct HeapBackend
{
  void *(*allocate)(std::size_t size) = nullptr;
  void *(*reallocate)(void *ptr, std::size_t size) = nullptr;
  void (*release)(void *ptr) = nullptr;
};

// Counting lua_Alloc with a byte limit.
class LuaBudget
{
public:
  // Budget over `backend` refusing growth past `limit` bytes.
  LuaBudget(HeapBackend backend, std::size_t limit);
  // lua_Alloc signature; `ud` points to the LuaBudget.
  static void *alloc(void *ud, void *ptr, std::size_t osize, std::size_t nsize);
  // Bytes the Lua state holds now.
  std::size_t used() const;
  // Highest byte count since the start.
  std::size_t peak() const;
  // The byte limit.
  std::size_t limit() const;
  // Growths refused because they would pass the limit.
  std::uint32_t denied() const;
  // Allocations refused because the backend had no memory (PSRAM exhausted) while the limit allowed them.
  std::uint32_t failed() const;

private:
  HeapBackend backend_;
  std::size_t limit_;
  std::size_t used_ = 0;
  std::size_t peak_ = 0;
  std::uint32_t denied_ = 0;
  std::uint32_t failed_ = 0;
};

} // namespace grenton::runtime

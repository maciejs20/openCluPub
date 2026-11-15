// Lua heap budget (see lua_budget.h): the lua_Alloc function that counts the bytes of the Lua state and refuses growth
// above the limit. Pure logic over an injected allocator backend, tested natively.

#include "lua_budget.h"

namespace grenton::runtime
{

// Budget over `backend` with `limit` bytes.
LuaBudget::LuaBudget(HeapBackend backend, std::size_t limit) : backend_(backend), limit_(limit) {}

// lua_Alloc of the budget (`ud` = the LuaBudget): frees on size 0, refuses any growth past the limit (counted in
// denied_) or a failed backend allocation (counted in failed_); a failed shrink keeps the old block. Returns the
// block or null.
void *LuaBudget::alloc(void *ud, void *ptr, std::size_t osize, std::size_t nsize)
{
  auto *self = static_cast<LuaBudget *>(ud);
  if (self == nullptr)
  {
    return nullptr;
  }
  const std::size_t old = ptr == nullptr ? 0 : osize;
  if (nsize == 0)
  {
    if (ptr != nullptr && self->backend_.release != nullptr)
    {
      self->backend_.release(ptr);
    }
    self->used_ -= old;
    return nullptr;
  }
  if (nsize > old)
  {
    const std::size_t growth = nsize - old;
    if (growth > self->limit_ || self->used_ > self->limit_ - growth)
    {
      // Growth past the limit.
      ++self->denied_;
      return nullptr;
    }
  }
  void *block = nullptr;
  if (ptr == nullptr)
  {
    block = self->backend_.allocate != nullptr ? self->backend_.allocate(nsize) : nullptr;
  }
  else
  {
    block = self->backend_.reallocate != nullptr ? self->backend_.reallocate(ptr, nsize) : nullptr;
  }
  if (block == nullptr)
  {
    if (nsize > old || ptr == nullptr)
    {
      // The limit allowed it: the backend (PSRAM) itself had no block.
      ++self->failed_;
      return nullptr;
    }
    if (nsize < old)
    {
      self->used_ = self->used_ - old + nsize;
      return ptr;
    }
    return nullptr;
  }
  self->used_ = self->used_ - old + nsize;
  if (self->used_ > self->peak_)
  {
    self->peak_ = self->used_;
  }
  return block;
}

// Bytes the Lua state holds now.
std::size_t LuaBudget::used() const
{
  return used_;
}

// Highest byte count since the start.
std::size_t LuaBudget::peak() const
{
  return peak_;
}

// The limit in bytes.
std::size_t LuaBudget::limit() const
{
  return limit_;
}

// Growths refused by the limit since the start.
std::uint32_t LuaBudget::denied() const
{
  return denied_;
}

// Allocations the backend could not serve (PSRAM exhausted) since the start.
std::uint32_t LuaBudget::failed() const
{
  return failed_;
}

} // namespace grenton::runtime

// Per-object state memory of the runtime: the injected allocator pair (PSRAM first on the panel, std::calloc /
// std::free in native tests) with counters of the live blocks and bytes, the text accessors of FeatureCell, and the
// allocator pair of the fixed blocks of a Vm (object slot table, job pool; not counted as per-object state).
// Called from the grenton task only (and the main thread of a native test), so nothing is locked.

#include "class_catalog.h"

#include <cstdlib>
#include <cstring>

namespace grenton::runtime
{
namespace
{

ObjectAllocateFn s_allocate = nullptr;
ObjectReleaseFn s_release = nullptr;
ObjectMemStats s_stats;
// Allocator pair of the fixed Vm blocks (nullptr: std::calloc / std::free).
ObjectAllocateFn s_runtime_allocate = nullptr;
ObjectReleaseFn s_runtime_release = nullptr;

} // namespace

// Text of a string feature: the bytes `text_offset` after the cell, or "" without storage.
const char *FeatureCell::text() const
{
  if (text_offset == 0)
  {
    return "";
  }
  return reinterpret_cast<const char *>(this) + text_offset;
}

// Copies at most kFeatureTextCap - 1 bytes of `value` into the text storage and terminates it.
void FeatureCell::set_text(const char *value)
{
  if (text_offset == 0 || value == nullptr)
  {
    return;
  }
  char *out = reinterpret_cast<char *>(this) + text_offset;
  std::size_t n = std::strlen(value);
  if (n >= kFeatureTextCap)
  {
    n = kFeatureTextCap - 1;
  }
  std::memcpy(out, value, n);
  out[n] = '\0';
}

// Installs the allocator pair; a null member restores the std::calloc / std::free default.
void set_object_allocator(ObjectAllocateFn allocate, ObjectReleaseFn release)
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

// Installs the runtime allocator pair; a null member restores the std::calloc / std::free default.
void set_runtime_allocator(ObjectAllocateFn allocate, ObjectReleaseFn release)
{
  if (allocate == nullptr || release == nullptr)
  {
    s_runtime_allocate = nullptr;
    s_runtime_release = nullptr;
    return;
  }
  s_runtime_allocate = allocate;
  s_runtime_release = release;
}

// Zeroed block of the runtime allocator (not counted); nullptr for 0 bytes or without memory.
void *allocate_runtime_block(std::size_t bytes, const char *name)
{
  if (bytes == 0)
  {
    return nullptr;
  }
  void *mem = s_runtime_allocate != nullptr ? s_runtime_allocate(bytes, name) : std::calloc(1, bytes);
  if (mem != nullptr)
  {
    std::memset(mem, 0, bytes);
  }
  return mem;
}

// Releases a runtime block; nullptr is ignored.
void release_runtime_block(void *ptr)
{
  if (ptr == nullptr)
  {
    return;
  }
  if (s_runtime_release != nullptr)
  {
    s_runtime_release(ptr);
  }
  else
  {
    std::free(ptr);
  }
}

// Copy of the counters.
ObjectMemStats object_mem_stats()
{
  return s_stats;
}

// Zeroed block (the firmware allocator does not zero), counted; nullptr for 0 bytes or without memory.
void *allocate_object_block(std::size_t bytes, const char *name)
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
  s_stats.blocks += 1;
  s_stats.bytes += bytes;
  return mem;
}

// Releases a counted block; nullptr is ignored so callers need no check.
void release_object_block(void *ptr, std::size_t bytes)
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
  s_stats.blocks -= 1;
  s_stats.bytes -= bytes;
}

} // namespace grenton::runtime

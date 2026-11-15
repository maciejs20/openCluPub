// LVGL own memory pool (lvgl_pool.h): growth decision and total size.

#include "lvgl_pool.h"

namespace lvgl_pool
{

// Grow only below the low-water mark; at the chunk limit report it instead; after a failed chunk wait for the retry.
Step next_step(uint32_t free_bytes, uint8_t chunks, const Limits &limits, const ChunkFailure &failure)
{
  if (free_bytes >= limits.low_water)
  {
    return Step::None;
  }
  if (chunks >= limits.max_chunks)
  {
    return Step::AtLimit;
  }
  return failure.failed && failure.since_ms < limits.retry_ms ? Step::Wait : Step::AddChunk;
}

// Initial reservation plus the chunks; computed in 64 bits and clamped so a large chunk count cannot wrap.
uint32_t total_bytes(uint32_t initial, uint32_t chunk, uint8_t chunks)
{
  const uint64_t total = static_cast<uint64_t>(initial) + static_cast<uint64_t>(chunk) * chunks;
  return total > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(total);
}

} // namespace lvgl_pool

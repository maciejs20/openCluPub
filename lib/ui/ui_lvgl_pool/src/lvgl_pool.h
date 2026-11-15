#pragma once

// LVGL own memory pool (0.2.14): the decision to add a chunk and the pool figures for the memory page.  The
// firmware (src/ui/lv_port_mem.cpp) reads the LVGL memory monitor and the chunk count, asks next_step() what to do
// and performs the allocation.  Pure logic, no LVGL or ESP-IDF; callable from any thread (no state).

#include <cstdint>

namespace lvgl_pool
{

// Pool limits: grow below `low_water` free bytes, by `chunk` bytes, at most `max_chunks` times; a chunk that could not
// be allocated is tried again `retry_ms` after the failure.
struct Limits
{
  uint32_t low_water;
  uint32_t chunk;
  uint8_t max_chunks;
  uint32_t retry_ms;
};

// Last failed chunk allocation: `failed` = the last attempt failed, `since_ms` = milliseconds since it.
struct ChunkFailure
{
  bool failed = false;
  uint32_t since_ms = 0;
};

// What the pool service does after one check.
enum class Step : uint8_t
{
  None,     // enough free memory
  AddChunk, // free below the low-water mark and a chunk is still allowed
  AtLimit,  // free below the low-water mark, all chunks already added
  Wait,     // free below the low-water mark, the last chunk failed and its retry is not due yet
};

// Decision for `free_bytes` free in the pool with `chunks` chunks added so far and the last chunk `failure`: a failed
// chunk is not latched, it is tried again once `limits.retry_ms` passed.
Step next_step(uint32_t free_bytes, uint8_t chunks, const Limits &limits, const ChunkFailure &failure);

// Pool bytes when the initial reservation is `initial` and `chunks` chunks of `chunk` bytes were added.
uint32_t total_bytes(uint32_t initial, uint32_t chunk, uint8_t chunks);

} // namespace lvgl_pool

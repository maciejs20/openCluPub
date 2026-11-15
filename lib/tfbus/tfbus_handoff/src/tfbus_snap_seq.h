#pragma once

// Sequence rules of the SmartPanel snapshot double buffer of the tfbus image (docs/tfbus-spec.md §5.1): one writer
// (the tfbus task) and one reader (the ui task) share two halves and one sequence counter, without a lock.
//
// The counter is even while no write runs and odd while one runs.  Half stable_half(seq) holds the newest complete
// snapshot; the writer always writes the other half (write_half), so a reader that copies the stable half collides
// with the writer only when the writer finished that write and started the next one before the copy ended.
// copy_whole() tells that from the counter before and after the copy.  Counter values 0 and 1 mean nothing was
// published yet (the first write ends at 2); after 2^32 writes the counter wraps: the half rules still hold, and the
// reader sees "nothing published" during that one write and keeps its last copy.
//
// Threads: SeqWriter from the one writer only; read_whole() from the one reader only.  The counter is an SRAM atomic
// of the caller (load and store only, no read-modify-write).

#include <atomic>
#include <cstdint>

namespace tfbus::handoff
{

// The half holding the newest complete snapshot at counter `seq` (while a write runs: the one not being written).
constexpr uint8_t stable_half(uint32_t seq) noexcept
{
  return static_cast<uint8_t>((seq >> 1) & 1u);
}

// The half the writer fills when the counter is `seq` (even, no write running): the one that is not stable.
constexpr uint8_t write_half(uint32_t seq) noexcept
{
  return static_cast<uint8_t>(stable_half(seq) ^ 1u);
}

// True when a write runs at counter `seq`.
constexpr bool writing(uint32_t seq) noexcept
{
  return (seq & 1u) != 0;
}

// True when counter `seq` says some snapshot was published (the first write ended).
constexpr bool published(uint32_t seq) noexcept
{
  return seq >= 2u;
}

// True when a copy of stable_half(before) that ended with the counter at `after` is whole: since the even counter of
// `before` at most the write into the other half began and ended (+2); one more step (+3) is a write into the copied
// half.
constexpr bool copy_whole(uint32_t before, uint32_t after) noexcept
{
  return after - (before & ~1u) <= 2u;
}

// The writer side: begin() makes the counter odd and names the half to fill, end() makes it even again, which makes
// that half the stable one.  begin() and end() always come in pairs.
class SeqWriter
{
public:
  // Writer of counter `seq` (even when no write runs).
  explicit SeqWriter(std::atomic<uint32_t> &seq) noexcept : seq_(seq) {}

  // Starts a write: the counter odd (release, then a fence so the half's writes come after it); returns the half to
  // fill.
  uint8_t begin() noexcept
  {
    const uint32_t s = seq_.load(std::memory_order_relaxed);
    seq_.store(s + 1u, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    return write_half(s);
  }

  // Ends the write: the filled half becomes stable (release: its writes are visible before the counter).
  void end() noexcept
  {
    seq_.store(seq_.load(std::memory_order_relaxed) + 1u, std::memory_order_release);
  }

private:
  std::atomic<uint32_t> &seq_;
};

// The reader side: copies the stable half with copy(half, attempt) up to `tries` times until a copy is whole.  True and
// the counter the copy belongs to in `copied` when one was whole; false when nothing was published yet or every
// attempt collided with the writer (the caller keeps its last copy).  `attempt` counts from 0, so a retry can copy
// what a torn attempt may have skipped.
template <typename Copy> bool read_whole(const std::atomic<uint32_t> &seq, uint8_t tries, Copy &&copy, uint32_t &copied)
    noexcept
{
  for (uint8_t attempt = 0; attempt < tries; ++attempt)
  {
    const uint32_t before = seq.load(std::memory_order_acquire);
    if (!published(before))
    {
      return false;
    }
    copy(stable_half(before), attempt);
    std::atomic_thread_fence(std::memory_order_acquire);
    if (copy_whole(before, seq.load(std::memory_order_relaxed)))
    {
      copied = before;
      return true;
    }
  }
  return false;
}

} // namespace tfbus::handoff

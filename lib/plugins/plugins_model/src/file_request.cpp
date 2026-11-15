// Hand-off of one file write between a requesting task and the file owner task; see
// file_request.h for the protocol.  Pure logic on atomics, no I/O.

#include "file_request.h"

namespace plugins
{

// Takes the gate, then checks that the previous request is completed; otherwise gives the gate
// back so the next try can succeed once the owner finishes.
bool FileRequestSlot::try_claim()
{
  bool held = false;
  if (!gate_.compare_exchange_strong(held, true, std::memory_order_acq_rel))
  {
    return false;
  }
  if (done_.load(std::memory_order_acquire) != seq_.load(std::memory_order_acquire))
  {
    gate_.store(false, std::memory_order_release);
    return false;
  }
  return true;
}

// Releases the gate without a new request.
void FileRequestSlot::cancel_claim()
{
  gate_.store(false, std::memory_order_release);
}

// Stores the next id (0 and 0x80000000 skipped, so the 31-bit key of the cancel decision is never 0, the initial
// value) and releases the gate.
// The release store orders the caller's buffer writes before the owner sees the request.
uint32_t FileRequestSlot::publish()
{
  uint32_t id = seq_.load(std::memory_order_relaxed) + 1;
  if ((id & 0x7FFFFFFFu) == 0)
  {
    ++id;
  }
  seq_.store(id, std::memory_order_release);
  gate_.store(false, std::memory_order_release);
  return id;
}

// A request waits while the last published id is not completed.
bool FileRequestSlot::pending(uint32_t &id) const
{
  const uint32_t seq = seq_.load(std::memory_order_acquire);
  if (seq == done_.load(std::memory_order_acquire))
  {
    return false;
  }
  id = seq;
  return true;
}

namespace
{

// Decision word of request `id`: its low 31 bits shifted, `cancelled` in bit 0.
uint32_t decision(uint32_t id, bool cancelled)
{
  return (id << 1) | (cancelled ? 1u : 0u);
}

// Decides the fate of `id` once: true when this call set `want`; false when another one was set before.
bool decide(std::atomic<uint32_t> &decided, uint32_t id, bool cancelled)
{
  uint32_t seen = decided.load(std::memory_order_acquire);
  while ((seen >> 1) != (decision(id, false) >> 1))
  {
    if (decided.compare_exchange_weak(seen, decision(id, cancelled), std::memory_order_acq_rel))
    {
      return true;
    }
  }
  return false;
}

} // namespace

// The owner wins unless the requester cancelled first.
bool FileRequestSlot::start(uint32_t id)
{
  return decide(decided_, id, false);
}

// The requester wins unless the owner started first.
bool FileRequestSlot::cancel(uint32_t id)
{
  return decide(decided_, id, true);
}

// The result travels in one word together with the low 24 bits of the id, so a reader can never
// pair the result of one request with the id of another.  Stored before done_, so a reader that
// sees done_ == id also sees the result.
void FileRequestSlot::complete(uint32_t id, uint8_t result)
{
  result_word_.store(((id & kIdTagMask) << 8) | result, std::memory_order_release);
  done_.store(id, std::memory_order_release);
}

// True only when the stored result carries the tag of `id` and `id` is the completed request.
bool FileRequestSlot::result(uint32_t id, uint8_t &out) const
{
  if (done_.load(std::memory_order_acquire) != id)
  {
    return false;
  }
  const uint32_t word = result_word_.load(std::memory_order_acquire);
  if ((word >> 8) != (id & kIdTagMask))
  {
    return false;
  }
  out = static_cast<uint8_t>(word & 0xFFu);
  return true;
}

} // namespace plugins

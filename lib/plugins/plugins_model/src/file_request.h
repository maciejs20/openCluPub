#pragma once

// Hand-off of one file write from a requesting task (HTTP handler) to the task that owns the
// files (the plugin host, docs/clu-plugins.md 4.7).  The class holds only the sequence numbers and
// the result; the caller keeps the path and data in its own buffers and fills them between
// try_claim() and publish().
//
// Protocol:
//   requester: try_claim() → fill buffers → publish() → id; then result(id, out) until true or
//              its own time limit.  cancel_claim() releases a claim without a request.
//   owner:     pending(id) → read buffers, write → complete(id, result).
//   cancel:    a requester that stops waiting calls cancel(id); the owner calls start(id) before it
//              touches the file: exactly one of the two wins (Z-863 A4-05).  A cancelled request is
//              completed by the owner without doing it; a cancel that lost waits for the real result.
// A request still completes after a cancel; until then try_claim() fails, so a new request never
// overwrites buffers the owner is reading.
//
// Thread safety: one requester at a time is enforced by try_claim() (atomic gate); one owner task.
// Uses compare_exchange: the object must be in internal RAM (CLAUDE.md §2), never in PSRAM.

#include <atomic>
#include <cstdint>

namespace plugins
{

class FileRequestSlot
{
public:
  // Takes the slot for a new request.  False when another requester holds it or the previous
  // request is not completed yet.
  bool try_claim();

  // Releases a claim without publishing (e.g. the data did not fit in the buffer).
  void cancel_claim();

  // Publishes the claimed request and releases the claim.  Returns the request id (never 0).
  uint32_t publish();

  // Owner: true when a request waits; `id` is its id.
  bool pending(uint32_t &id) const;

  // Owner: true when request `id` is to be done (it was not cancelled); from then on cancel(id)
  // fails.  False: the requester cancelled it; complete it without doing it.
  bool start(uint32_t id);

  // Requester: cancels request `id`.  True when the owner has not started it (it will not be done);
  // false when the owner already started it (its real result follows).
  bool cancel(uint32_t id);

  // Owner: stores the result of request `id` and marks it completed.
  void complete(uint32_t id, uint8_t result);

  // Requester: true when request `id` is completed; `out` is its result.  False while it is still
  // waiting or when a newer request has completed since (the result of `id` is gone).
  bool result(uint32_t id, uint8_t &out) const;

private:
  // Bits of the id stored next to the result (the low 8 bits of the word hold the result).
  static constexpr uint32_t kIdTagMask = 0x00FFFFFFu;

  std::atomic<bool> gate_{false};
  std::atomic<uint32_t> seq_{0};
  std::atomic<uint32_t> done_{0};
  std::atomic<uint32_t> result_word_{0};
  // Fate of the last decided request: (id << 1) | 1 = cancelled, (id << 1) = started.
  std::atomic<uint32_t> decided_{0};
};

} // namespace plugins

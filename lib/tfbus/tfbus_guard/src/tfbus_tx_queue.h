#pragma once

// Transmit hand-off queue of the TF-Bus module (docs/tfbus-spec.md §5.2): two entries of at most 32 bytes for the
// frames a producer other than the `tfbus` task has to send (the delayed SEEK reply and the DL F1 broadcast of the
// `tfmod` task, created with the first type model of stage 2b).  The `tfbus` task, the only writer of the UART, takes
// a queued frame only when no request is being parsed and no reply is in progress: a reply to a request always wins.
//
// A queued SEEK reply is sent even if the address was set meanwhile: the original modules do not check the address
// when the SEEK timer expires (IO8 `tfb_poll` 0x2458, DFM `proto_seek_reply` 0x4734, SP `tfb_send_seek_reply`
// 0x68d4; spec §5.2).
//
// Only the library part exists in this stage: nothing in src/ uses it yet.  It is kept for the IO8 and MINI stages
// (2b, 3), whose `tfmod` task is its producer (spec §5.2).
//
// No heap.  Not thread-safe by itself: the owner keeps it under the model lock (spec §5.2) or in one task.

#include <array>
#include <cstdint>

#include "tfbus_guard.h"

namespace tfbus::guard
{

// What a queued frame is (the guard reason it is sent with).
enum class QueuedKind : uint8_t
{
  SeekReply,
  DlBroadcast
};

// One queued frame.
struct QueuedFrame
{
  std::array<uint8_t, kMaxFrameLen> bytes{};
  uint8_t len = 0;
  QueuedKind kind = QueuedKind::SeekReply;
};

// FIFO of two frames.
class TxQueue
{
public:
  // Number of entries.
  static constexpr uint8_t kCapacity = 2;

  // Appends a frame of 1..32 bytes.  Returns false (nothing queued) when the queue is full or the length is bad.
  bool push(QueuedKind kind, const uint8_t *data, uint8_t len) noexcept;

  // Takes the oldest frame into `out` unless a request is being handled (`request_busy`: a frame is being parsed or
  // a reply is in progress).  Returns false when nothing was taken.
  bool pop(bool request_busy, QueuedFrame &out) noexcept;

  // Entries held.
  uint8_t size() const noexcept { return count_; }

  // Drops every entry (module reset).
  void clear() noexcept { count_ = 0; }

private:
  std::array<QueuedFrame, kCapacity> entries_{};
  uint8_t head_ = 0;
  uint8_t count_ = 0;
};


}  // namespace tfbus::guard

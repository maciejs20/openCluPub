// Transmit hand-off queue of the TF-Bus module (tfbus_tx_queue.h): a two-entry ring buffer.
#include "tfbus_tx_queue.h"

#include <cstring>

namespace tfbus::guard
{

// Copies the frame into the slot after the newest one.
bool TxQueue::push(QueuedKind kind, const uint8_t *data, uint8_t len) noexcept
{
  if (count_ >= kCapacity || data == nullptr || len == 0 || len > kMaxFrameLen)
  {
    return false;
  }
  QueuedFrame &slot = entries_[(head_ + count_) % kCapacity];
  slot = QueuedFrame{};
  std::memcpy(slot.bytes.data(), data, len);
  slot.len = len;
  slot.kind = kind;
  ++count_;
  return true;
}

// Oldest frame first; nothing while a request is handled.
bool TxQueue::pop(bool request_busy, QueuedFrame &out) noexcept
{
  if (request_busy || count_ == 0)
  {
    return false;
  }
  out = entries_[head_];
  head_ = static_cast<uint8_t>((head_ + 1) % kCapacity);
  --count_;
  return true;
}

}  // namespace tfbus::guard

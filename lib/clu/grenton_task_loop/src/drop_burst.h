#pragma once

// Time-windowed burst of dropped CLU frames (Z-1027): the running burst counts dropped frames (not opened or
// rejected by the key phase) while each one comes within `window_ms` of the previous one and no frame was handled
// in between.  A drop after a quiet gap of `window_ms` or more starts a new burst at 1, and a burst whose last drop
// is `window_ms` or more ago reads 0, so single drops hours apart never add up to the fault clu.framesRejected
// (Z-1002).  Pure state, no logging, no clock: the caller passes the time; one owner task (grenton).

#include <cstdint>

namespace grenton::task_loop
{

// Burst counter of dropped frames with a quiet-time window (see the file comment); one owner task.
class DropBurst
{
public:
  // `window_ms`: quiet time after the last drop that ends the burst.
  explicit DropBurst(std::uint32_t window_ms) : window_ms_(window_ms) {}
  // Records one dropped frame at `now_ms`; extends the running burst or starts a new one at 1.
  void on_drop(std::uint32_t now_ms);
  // Records a handled frame: ends the running burst.
  void on_handled() { count_ = 0; }
  // Drops of the running burst at `now_ms`; 0 when none runs or its last drop is `window_ms` or more ago.
  std::uint32_t open_burst(std::uint32_t now_ms) const;

private:
  // true while the burst whose last drop came at last_ms_ still runs at `now_ms`.
  bool running(std::uint32_t now_ms) const { return count_ != 0 && now_ms - last_ms_ < window_ms_; }

  std::uint32_t window_ms_;
  std::uint32_t last_ms_ = 0;
  std::uint32_t count_ = 0;
};

} // namespace grenton::task_loop

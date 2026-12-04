// Time-windowed burst of dropped CLU frames (drop_burst.h, Z-1027).

#include "drop_burst.h"

#include <limits>

namespace grenton::task_loop
{

// A drop inside the window extends the burst (saturating); otherwise it starts a new burst at 1.  Owner task.
void DropBurst::on_drop(std::uint32_t now_ms)
{
  if (!running(now_ms))
  {
    count_ = 0;
  }
  if (count_ < std::numeric_limits<std::uint32_t>::max())
  {
    count_ += 1;
  }
  last_ms_ = now_ms;
}

// The running burst's drops, or 0 once the quiet window passed (drop_burst.h).  Owner task.
std::uint32_t DropBurst::open_burst(std::uint32_t now_ms) const
{
  return running(now_ms) ? count_ : 0;
}

} // namespace grenton::task_loop

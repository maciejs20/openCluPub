// Retry state of a failing periodic save (save_retry.h, Z-154).

#include "save_retry.h"

namespace grenton::task_loop
{

// Due without a pending failure; with one, once `backoff_ms_` passed since the failed attempt.
bool SaveRetry::due(std::uint32_t now) const
{
  return !failing_ || now - failed_at_ >= backoff_ms_;
}

// Starts or continues a failure episode; each failed attempt restarts the backoff.
bool SaveRetry::note_failure(std::uint32_t now)
{
  const bool first = !failing_;
  failing_ = true;
  failed_at_ = now;
  return first;
}

// Ends a failure episode.
bool SaveRetry::note_success()
{
  const bool recovered = failing_;
  failing_ = false;
  return recovered;
}

// True while the last attempt failed.
bool SaveRetry::failing() const
{
  return failing_;
}

} // namespace grenton::task_loop

#pragma once

// Retry of a failing periodic save (Z-154): after a failed write the next attempt waits for a backoff
// instead of running every loop pass, and the failure is logged once per episode (from the first
// failure until the next success).  Pure state, no clock of its own: the caller passes `now` in ms
// (wrap-safe).  One owner task (grenton); not shared between tasks.

#include <cstdint>

namespace grenton::task_loop
{

class SaveRetry
{
public:
  // `backoff_ms` from app_config.h (cfg::kGrentonStorageRetryMs).
  explicit SaveRetry(std::uint32_t backoff_ms) : backoff_ms_(backoff_ms) {}

  // True when a save may be attempted now: no failure pending, or the backoff since the last failed
  // attempt has passed.
  bool due(std::uint32_t now) const;
  // Records a failed attempt at `now`.  Returns true only for the first failure of an episode (the
  // caller logs then).
  bool note_failure(std::uint32_t now);
  // Records a successful save.  Returns true when it ends a failure episode (the caller logs the
  // recovery then).
  bool note_success();
  // True from a failed attempt until the next success (shown on the dashboard).
  bool failing() const;

private:
  std::uint32_t backoff_ms_ = 0;
  bool failing_ = false;
  std::uint32_t failed_at_ = 0;
};

} // namespace grenton::task_loop

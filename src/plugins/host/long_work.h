#pragma once

// Priority of the long work of the cluplug task (operator 2026-10-20, Z-770).  The cluplug pass runs above the web
// server (cfg::kTaskCluPlug) so a web reply does not hold the pin samples off core 0; work that can take long (file
// reads and writes, a configuration applied from the web page, an I2C bus start/stop or scan, the task start) runs at
// cfg::kCluPlugLongWorkPriority under this guard, so it never holds httpd, net or grenton off the core.
//
// Thread: the cluplug task only (it changes the priority of the calling task).  Invariant: the guard is created and
// destroyed outside every mutex scope (a priority change while holding a mutex would mix with priority inheritance).

namespace plugins::host
{

// Lowers the calling (cluplug) task to cfg::kCluPlugLongWorkPriority for the guard's lifetime and marks the pass as
// one with long work (long_work_in_pass()); restores cfg::kTaskCluPlug.priority at the end.  Nested guards keep the
// low priority until the outermost ends.
class LongWorkGuard
{
public:
  LongWorkGuard();
  ~LongWorkGuard();
  LongWorkGuard(const LongWorkGuard &) = delete;
  LongWorkGuard &operator=(const LongWorkGuard &) = delete;
};

// True when a LongWorkGuard ran since the last call (the pass time then does not count as the high-priority pass
// time), and clears the mark.  cluplug task.
bool take_long_work_in_pass();

} // namespace plugins::host

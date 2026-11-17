#pragma once

// Context of a late pin sample gap of the cluplug task (op. 2026-11-15, Z-924): which flash write, if any, ended within
// the gap, and which core-0 task ran most in the last CPU load window.  The cluplug task logs it as one extra line next
// to the "pin samples missed" warning, so a stall can be matched with a flash write or a busy task.
//
// Pure logic: no state; any thread.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace plugins
{

// True when a flash write that ended at `write_ms` lies within the late gap read at `now_ms`: the gap began one sample
// period `period_ms` before the due sample, which was `late_ms` before `now_ms`, so the write is at most
// `late_ms` + `period_ms` before `now_ms` (and not after it).  Wrap-safe on the 32-bit millisecond counter.
bool write_in_gap(uint32_t now_ms, uint32_t late_ms, uint32_t period_ms, uint32_t write_ms);

// Index of the task with the highest load that runs on core 0 (pinned to core 0, or not pinned: core -1) and is not
// an idle task (name starting with "IDLE"), among `count` entries of `tasks` (any type with `name`, `core` and
// `permille`); -1 when there is none.  Equal loads keep the first.
template <typename TaskT> int busiest_core0(const TaskT *tasks, std::size_t count)
{
  int best = -1;
  for (std::size_t i = 0; i < count; ++i)
  {
    const TaskT &t = tasks[i];
    const bool core0 = t.core == 0 || t.core == -1;
    if (!core0 || std::strncmp(t.name, "IDLE", 4) == 0)
    {
      continue;
    }
    if (best < 0 || t.permille > tasks[best].permille)
    {
      best = static_cast<int>(i);
    }
  }
  return best;
}

// Inputs of the context line.  `writer` nullptr = no flash write within the gap; `task` nullptr = no CPU load window
// (sampling paused or not yet one window), "" = a window without a core-0 task.
struct LateContext
{
  const char *writer = nullptr;
  uint32_t write_ago_ms = 0;  // how long before the read the write ended
  const char *task = nullptr;
  uint16_t task_permille = 0; // 1000 = one whole core
  uint32_t window_ms = 0;
};

// Writes the context line into `out` (always NUL-terminated when `cap` > 0), e.g.
// "late pin gap: flash write settings 12 ms before; core 0 busiest: tiT 41.2% of 2000 ms",
// "late pin gap: no flash write; no cpu window".  Returns the length snprintf reports.
int format_late_context(char *out, std::size_t cap, const LateContext &c);

} // namespace plugins

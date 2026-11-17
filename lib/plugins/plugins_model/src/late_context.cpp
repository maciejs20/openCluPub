// Context line of a late pin sample gap (late_context.h): the write-in-gap check and the text format.  Pure logic.

#include "late_context.h"

#include <cstdio>

namespace plugins
{

// See late_context.h.  Unsigned differences keep the check right across the millis() wrap.
bool write_in_gap(uint32_t now_ms, uint32_t late_ms, uint32_t period_ms, uint32_t write_ms)
{
  const uint32_t ago = now_ms - write_ms;
  const uint64_t span = static_cast<uint64_t>(late_ms) + period_ms;
  // A write "after" now (ago wrapped to a huge value) is outside any gap shorter than half the counter range.
  return static_cast<uint64_t>(ago) <= span;
}

// See late_context.h.  The two halves (flash write, CPU window) are written one after the other.
int format_late_context(char *out, std::size_t cap, const LateContext &c)
{
  char write_part[48];
  if (c.writer != nullptr)
  {
    std::snprintf(write_part, sizeof write_part, "flash write %s %lu ms before", c.writer,
                  static_cast<unsigned long>(c.write_ago_ms));
  }
  else
  {
    std::snprintf(write_part, sizeof write_part, "no flash write");
  }
  char cpu_part[64];
  if (c.task == nullptr)
  {
    std::snprintf(cpu_part, sizeof cpu_part, "no cpu window");
  }
  else if (c.task[0] == '\0')
  {
    std::snprintf(cpu_part, sizeof cpu_part, "no core 0 task in %lu ms", static_cast<unsigned long>(c.window_ms));
  }
  else
  {
    std::snprintf(cpu_part, sizeof cpu_part, "core 0 busiest: %s %u.%u%% of %lu ms", c.task,
                  static_cast<unsigned>(c.task_permille / 10), static_cast<unsigned>(c.task_permille % 10),
                  static_cast<unsigned long>(c.window_ms));
  }
  return std::snprintf(out, cap, "late pin gap: %s; %s", write_part, cpu_part);
}

} // namespace plugins

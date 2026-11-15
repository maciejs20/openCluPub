// Priority guard of the long work of the cluplug task (see long_work.h).

#include "plugins/host/long_work.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <cstdint>

#include "app/app_config.h"

namespace plugins::host
{
namespace
{

// Nesting depth of the guards and the long-work mark of the current pass (cluplug task only, no other reader).
uint8_t s_depth = 0;
bool s_long_work = false;

} // namespace

// Outermost guard: drop to the long-work priority (a no-op at the same priority).
LongWorkGuard::LongWorkGuard()
{
  s_long_work = true;
  if (s_depth++ == 0)
  {
    vTaskPrioritySet(nullptr, cfg::kCluPlugLongWorkPriority);
  }
}

// Outermost guard ends: back to the pass priority.
LongWorkGuard::~LongWorkGuard()
{
  if (--s_depth == 0)
  {
    vTaskPrioritySet(nullptr, cfg::kTaskCluPlug.priority);
  }
}

// Read and clear the mark.
bool take_long_work_in_pass()
{
  const bool was = s_long_work;
  s_long_work = false;
  return was;
}

} // namespace plugins::host

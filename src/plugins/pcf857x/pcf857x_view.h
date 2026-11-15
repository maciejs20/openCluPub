#pragma once

// Published view of the PCF857x plugin (see pcf857x_plugin.h): the copy other tasks read through the expander and
// own I2C functions of plugins/plugins.h.  Internal header of the plugin.
//
// Threads: publish() from the cluplug task; the readers of plugins.h from any task, under one mutex with a bounded
// wait (cfg::kPcfViewLockWaitMs).

#include <cstdint>

#include "app/app_config.h"
#include "plugins/plugins.h"

namespace plugins::pcf857x
{

// Instance slots: board devices first, then pcf1..pcf8.
constexpr uint8_t kSlots = cfg::kPcfMaxInstances;

// Everything the readers see (about 5 KB, PSRAM).
struct Published
{
  bool used[kSlots] = {};
  ExpanderView inst[kSlots];
  uint8_t fault_count = 0;
  uint8_t issue_count = 0; // all binding issues found (the list keeps the first cfg::kCluPlugIssueMax)
  BindingIssueView issues[cfg::kCluPlugIssueMax] = {};
  uint8_t bus_count = 0;
  OwnI2cView buses[board_model::kMaxI2cBuses];
};

// Copies `p` into the view (skipped when a reader holds it longer than cfg::kPcfViewLockWaitMs; the next pass
// publishes again).  The view is allocated on the first call; false when that failed (logged once).
bool publish(const Published &p);

// Parts whose memory could not be allocated (bits of note_no_memory): one bit per instance slot, the work state and
// the view.  Kept outside the view, so a failed view allocation still reaches the dashboard.
constexpr uint8_t kNoMemoryWorkBit = 30;
constexpr uint8_t kNoMemoryViewBit = 31;
static_assert(kSlots <= kNoMemoryWorkBit, "slot bits below the work and view bits");

// Sets (`on`) or clears bit `bit` of the no-memory mask.  cluplug task.
void note_no_memory(uint8_t bit, bool on);

} // namespace plugins::pcf857x

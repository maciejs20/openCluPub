#pragma once

// Deep sleep of the power module (src/power): wake-cause reading, touch (GT911 INT, EXT1) and timer wake-up,
// shutdown of network and plugin outputs and the entry into deep sleep.  Built only on boards with the
// deep_sleep feature (scripts/build/features.py); power_manager calls it only under
// `if constexpr (board::kFeatures.deep_sleep)` (rule G3), so this header declares no gated type.
//
// Threads: every function from the app loop only (power_manager::init() and tick()).

#include <cstdint>

#include "power/power_manager.h"

namespace deep_sleep
{

// Why the chip started (power-on, touch, timer or other wake-up), read from the sleep subsystem.
power_manager::WakeCause read_wake_cause();

// After a touch wake-up the GT911 INT pin is still in the RTC domain: hands it back to the plain GPIO
// driver.  Nothing on a board without touch.
void release_touch_wake_pin();

// Stops the network and the plugin outputs (held at their level), prepares the display, arms the wake
// sources (touch when `touch`, the timer when `wake_interval_s` != 0) and enters deep sleep.  The caller has
// paused the UI already.  Never returns (the wake-up is a full restart).
[[noreturn]] void enter(bool touch, uint32_t wake_interval_s);

} // namespace deep_sleep

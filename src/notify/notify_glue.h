#pragma once

// openClu's side of the fault notifier (platform/docs/contract.md §31) for code built on every board: the start
// and the health hook. Thin header (declarations only, scripts/build/features.py entry "notify"): the definitions in
// notify_glue.cpp exist only with board::kFeatures.notify, so every call sits under `if constexpr`.

#include <ArduinoJson.h>

#include <cstdint>

namespace notify_glue
{

// Loads the notifier settings (notify::init()) and registers the time settings listener of zone_rule(). Needs the
// file system mounted; start task, once, before the MQTT owner task starts.
void start();

// Notifier warnings now (notify::warning_count(); a health warning, never a fault or a notification). Any task.
uint32_t warning_count();
// Writes the warnings of the last notifier pass into `out` (notify::warnings_json()). Any task.
void warnings_json(JsonArray out);

} // namespace notify_glue

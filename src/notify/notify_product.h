#pragma once

// openClu's fault notifier product data (platform/docs/contract.md §31, sms-alerts.md; included by espPlatform as
// notify/notify_product.h): the image fault catalogue, the Polish message texts, the generic MQTT contract without
// recovery messages and without HTTPS channels, the setting keys, routes, file paths and the board's notifier sizes,
// and the three hooks the runtime calls (src/notify/notify_glue.cpp). Only images with board::kFeatures.notify
// compile this directory (scripts/build/features.py; LITE has none, operator 2026-11-25). Constant data: any task.

#include <vector>

#include "bsp/board.h"
#include "diag/board_catalog.h"
#include "notify_api.h"
#include "notify_config.h"
#include "notify_policy.h"

namespace notify
{

// No direct HTTPS channel (generic MQTT contract only): no notify/notify_https_product.h.
inline constexpr bool kHttpsChannels = false;

// Message texts (sms-alerts-impl.md §Message texts, Polish ASCII); the recovery tag is required by valid() but never
// used (recovery false).
inline constexpr Texts kTexts = { { "KRYT", "BLAD", "UWAGA" },
                                  " +<k> innych",
                                  " (limit dzienny)",
                                  "NAPRAWIONE",
                                  "Test <Name>: powiadomienia dzialaja, <HH:MM>" };

// The product configuration: image catalogue, one allowed-hours window per severity (operator 2026-11-26), no
// recovery, no recipient required, the length budget shown, the board's log, faults-per-message and queue sizes,
// generic contract, ref slug "openclu".
inline constexpr Config kConfig = { .catalogue = faults::kBoardCatalog,
                                    .texts = kTexts,
                                    .windows = 1,
                                    .recovery = false,
                                    .recipient_required = false,
                                    .budget_visible = true,
                                    .log_entries = board::kLimits.buffers.notify_log_entries,
                                    .default_name = "openClu",
                                    .default_prefix = "openclu",
                                    .contract = Contract::Generic,
                                    .ref_slug = "openclu",
                                    .faults_max = board::kLimits.buffers.notify_faults_max,
                                    .outbox = board::kLimits.buffers.notify_outbox };

// Setting keys of the notifier's JSON (docs/api.md "Powiadomienia").
inline constexpr Keys kKeys = { "notifyEnabled",  "notifyPrefix",     "notifyName",  "notifyDailyCap",
                                "notifySegments", "notifySeverities", "notifyCodes", "notifyAwaitAnswer",
                                "notifyRecipient", "notifyMqttFormat" };
static_assert(keys_valid(kKeys));
// Routes (no check route: no HTTPS channel).
inline constexpr Routes kRoutes = { "/api/notify", "/api/notify/catalog", "/api/notify/settings", "/api/notify/test" };
// Files at the top level of the file system (the runtime creates no directory).
inline constexpr const char *kSettingsPath = "/notify_settings.json";
inline constexpr const char *kStatePath = "/notify_state.json";

// The active faults of the last fault pass (diag/faults.h snapshot) as notifier faults; `settled` false until the
// first pass ran and cfg::kNotifySettleMs passed since boot. Owner task.
void collect(std::vector<Fault> &faults, bool &settled);
// The POSIX rule of the stored time zone (settings time_zone, refreshed after a time settings change). Any task.
const char *zone_rule();
// Whether the wall clock is set (at or above core_clock::kMinValidEpoch). Any task.
bool clock_set();

} // namespace notify

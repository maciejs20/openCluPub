#pragma once

// Fault model of this image (sms-alerts-impl.md §Faults and severities, operator 2026-11-25 D1): the board fault
// catalogue, and one evaluation pass per second in the app loop (lib/diag/diag_faults) that publishes one snapshot:
// the active fault instances (catalogue order, per-code and total limits from board::kLimits, the rest counted per
// code) and the /health/ready verdict. Writer: the app loop (tick()); readers (httpd, later the notifier) get copies
// under the snapshot mutex with cfg::kFaultsLockWaitMs.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "fault_catalog.h"
#include "fault_eval.h"
#include "fault_tracker.h"

namespace faults
{

// The fault catalogue of this image (board features, portal switch), in catalogue order. Constant: any task.
std::span<const CatalogEntry> board_catalog();

// True when the code at full-catalogue index `full_index` is in this image's catalogue. Any task.
bool in_board_catalog(uint8_t full_index);

// Allocates the tracker and the snapshot once (board::kLimits fault_entries entries each; PSRAM where present). A
// failure is logged and reported by health() returning false; the rest of openClu runs on. Start code, once.
void start();

// One evaluation pass when cfg::kFaultsPeriodMs passed since the last one: reads the inputs (getters only),
// evaluates, tracks and publishes the snapshot. App loop only.
void tick(uint32_t now_ms);

// Records that the web server did not start (fault sys.webServerDown). Start code.
void note_web_server_down();

// Copies the /health/ready verdict of the last pass into `out`; false before the first pass, without the snapshot
// memory or when the lock stays busy. Any task.
bool health(HealthVerdict &out);

// Copies at most `cap` instances of the last pass into `out` and, when `rest` is not null, the rest count of every
// full-catalogue code into `rest` (kFullCount values); returns the number of instances, 0 when no snapshot is
// available. Any task.
uint8_t copy_entries(Entry *out, uint8_t cap, uint16_t *rest);

// Copies at most `cap` instances of the last pass into `out` with their number in `n`; false (n = 0) when no snapshot
// is available (before the first pass, without the snapshot memory or when the lock stays busy), so a caller can tell
// "no snapshot" from "no fault" (R-9). Any task.
bool copy_ready(Entry *out, uint8_t cap, uint8_t &n);

// Areas of the CLU emulation the Grenton tab of the service screen and the OLED service screen count (supervisor
// 2026-11-25): its own codes and the GATE codes.
inline constexpr std::string_view kGrentonAreas[] = { "clu", "gate" };

// Instances plus rest counts of the codes of `areas` in the last pass (lib count_areas over the published snapshot);
// 0 before the first pass, without the snapshot memory or when the lock stays busy. Any task.
uint16_t count_areas(std::span<const std::string_view> areas);

} // namespace faults

#pragma once

// Host of the SMART_PANEL_FM_4 module model (lib/tfbus/tfbus_smartpanel) in the tfbus task: the one model object in
// PSRAM and the SmartPanel-only calls the task makes besides the owner rules (link::Owner on its TypeModel).  Thin
// header: declarations only, so src/tfbus/task.cpp compiles on every tfbus image; the code (sp_host.cpp) is built
// only where scripts/build/features.py "tfbus_smartpanel" is on (the board offers the SmartPanel type), and every
// call sits under `if constexpr (internal::kModels.smartpanel)` (G3).
//
// Threads: every function only from the tfbus task (create() from its start in setup(), before the task runs);
// the model is never touched from another task (no lock).

#include <cstddef>
#include <cstdint>

// The owner side of a type model (lib/tfbus/tfbus_link tfbus_owner.h); declared only, so this header needs no
// library include.
namespace tfbus::link
{
class TypeModel;
}
// The SmartPanel part of the status snapshot (lib/tfbus/tfbus_status tfbus_snapshot.h), declared only as well.
namespace tfbus::status
{
struct SpStatus;
}
// The model itself (lib/tfbus/tfbus_smartpanel), declared only.
namespace tfbus::smartpanel
{
class Model;
}

namespace tfbus::sp_host
{

// Size of the module's flash copy (tfbus::smartpanel::kFlashCopySize, `cfg_save_flash` 0x6cf4; checked in
// sp_host.cpp).
inline constexpr std::size_t kCopyBytes = 452;

// Creates the model once in PSRAM in its power-on state at now_ms with the stored flash copy (`stored`: kCopyBytes
// bytes, nullptr when none is stored).  nullptr when the memory could not be had (logged).
link::TypeModel *create(const uint8_t *stored, uint32_t now_ms);

// True and the new image in `out` (kCopyBytes bytes) when the module would write its flash rows now
// (Model::take_flash_copy: `ui_task` 0x7464 calls `cfg_save_flash` 0x6cf4 only when the packed image differs from
// the stored one); false before create() or when nothing is due.
bool take_flash_copy(uint8_t *out);

// The operator sensor values that play the module's ADC results (A-116): temperature in 0.1 degC, light in 0.1 %;
// nothing before create().
void set_operator_values(int16_t temp_tenths, uint16_t light_tenths);

// The model's state for the status snapshot (present true) with the screen's dropped inputs and missing snapshot;
// `out` unchanged before create().
void fill_status(status::SpStatus &out);

// The model, nullptr before create() or without memory.  The tfbus task only (sp_screen.cpp drains the screen's
// input into it and fills its snapshot there).
smartpanel::Model *model();

// --- SmartPanel screen hand-off (sp_screen.cpp; tfbus.h has the ui side) ---------------------------------------
// The calls do nothing in an image without the screen (board::kFeatures.smartpanel off) or without the model.

// Prepares the hand-off once in setup(), after create(), before the task runs: the configured type (`smartpanel_type`
// false: the screen shows the service UI), the start time of the snapshot time-out and, with the model, the snapshot
// buffers (PSRAM) and the input queue (SRAM).
void screen_init(bool smartpanel_type, uint32_t now_ms);

// Hands every queued touch input to the model (tfbus task, every wake, before the model's poll).
void screen_input();

// After a wake: fills and publishes a new snapshot when one is due (SnapPacer, cfg::kTfbusSnapMinMs) and it differs
// from the published one; the first publication logs its fill and copy time in µs and the snapshot size (tfbus task).
void screen_publish(uint32_t now_ms);

// Milliseconds until a pending snapshot fill is due (for the task's wait), UINT32_MAX when none (tfbus task).
uint32_t screen_ms_to_next(uint32_t now_ms);

// The screen's figures for the status snapshot: inputs the queue refused, no snapshot within the time-out.  Any task.
uint32_t screen_input_dropped();
bool screen_no_snapshot(uint32_t now_ms);

}  // namespace tfbus::sp_host

#pragma once

// openClu as one TF-Bus module (tfbus firmware class, docs/tfbus-spec.md): the public header of src/tfbus/.  The
// TF-Bus transceiver of the board (board::kSpec.tfbus, TfbusSpec) is a receiver from the first lines of setup() on
// (spec R-L6); start() runs the tfbus task, which installs the UART on core 1 and feeds the bus to the TF-Bus link.
// The module transmits only when the configured type has its model in the image (internal::kModels: the SmartPanel
// on a board that offers it); any other type only listens (operator 2026-10-24: no bench mode).
//
// Built only in an image with board::kFeatures.tfbus_slave (scripts/build/features.py "tfbus_slave"): callers use it
// only inside `if constexpr (board::kFeatures.tfbus_slave)` (docs/architektura.md G3).
//
// Threads: hold_line_early() first in setup(), before the log; start() from setup() after the log, the settings and
// the file system; store_step() only from the app loop.  Invariant: the DE line of the transceiver (TfbusSpec::de,
// none for a transceiver with automatic direction) is driven low and its pad held while the module does not
// transmit, so a restart keeps the transceiver a receiver.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

#include "fault_eval.h"

// The snapshot of the SmartPanel screen (lib/smartpanel/smartpanel_snap), declared only: this header stays thin.
namespace smartpanel
{
struct SmartPanelSnap;
}

namespace tfbus
{

// Drives the DE line of the TF-Bus transceiver low, holds its pad (gpio_hold_en) and parks the TX line as a plain
// GPIO (espPlatform diag::tfbus_rx::hold_receive, Z-805).  No logging (called before the log starts);
// start() repeats it and logs the result.
void hold_line_early();

// Repeats the hold of hold_line_early() and logs the line state once, registers the restart on a TF-Bus settings
// change and starts the tfbus task with the module type, serial number and line rate of the settings.
void start();

// App loop: writes a SmartPanel flash copy the tfbus task handed over into NVS (A-118; an NVS write blocks for
// milliseconds, so never on the tfbus task).  Nothing in an image without the SmartPanel model.
void store_step();

// GET /api/tfbus: the full status of the last published snapshot (docs/api.md).  Any task (httpd); never takes a lock
// of the tfbus task (double buffer).  Before the first snapshot: {"uart":"starting"}.
void fill_status(JsonObject out);

// The "tfbus" object of /api/status (docs/api.md).  Any task, like fill_status().
void fill_summary(JsonObject out);

// The TF-Bus lines of the service screen (Polish, status::service_text of the last snapshot) into `out` (`cap`
// bytes).  Any task (the ui task); never takes a lock of the tfbus task.
void service_text(char *out, std::size_t cap);

// POST /api/tfbus/reset_guard: asks the tfbus task to clear a latched transmit-guard trip (A-119).  Returns true when
// the guard is tripped and the request was posted, false when there is nothing to clear.  Any task.
bool reset_guard();

// /health/ready: the Polish reason of a TF-Bus fault (UART not started, module model without memory, transmit guard
// tripped, no snapshot for the SmartPanel screen), nullptr when none.
// Any task.
const char *fault();
// The kind of the fault() reason (fault model, diag/faults); None when fault() is nullptr.  Any task.
faults::TfbusFault fault_kind();
// Fault model inputs (diag/faults): the anomaly bits of the published snapshot (tfbus::status kAnomaly*, the same
// bits as "anomalies" of /api/status), 0 before the first publish; whether the module never started (a start error
// other than the status memory); whether the task runs but its status block got no memory.  Any task.
std::uint16_t anomaly_bits();
bool not_started();
bool status_no_memory();

// --- SmartPanel screen (stage 1d-3, src/tfbus/smartpanel/sp_screen.cpp) -------------------------------------------
// Only in an image with the SmartPanel model and the screen (features.py "tfbus_smartpanel" and "smartpanel_screen");
// the screen's source adapter (src/ui/smartpanel/snap_source.cpp) calls them under `if constexpr`.  The model is
// never touched from the ui task: the screen reads its snapshot through a double buffer (the tfbus task fills it at
// most every cfg::kTfbusSnapMinMs after a wake that may have changed the model) and posts its touch input into a
// queue the tfbus task drains.  Times are ms of the monotonic clock of the tfbus task (esp_timer, as millis()).

// Sequence of the snapshot double buffer (odd while the tfbus task writes; any change means a newer snapshot may be
// there; 0 before the first).  Any task.
std::uint32_t smart_panel_snap_seq();

// Copies the newest whole snapshot into `snap` (every field: the no-CLU sign, its blink and the free-draw time-out
// screen come from the model); false before the first one or when every attempt (cfg::kTfbusSnapCopyTries) collided
// with the writer, `snap` unchanged then.  The ui task only (one reader).
bool copy_smart_panel_snap(::smartpanel::SmartPanelSnap &snap);

// Posts a press or release of the module's touch quarter `quarter` (0..3, top-left, top-right, bottom-left,
// bottom-right) at `now_ms`; false when the quarter is out of range or the queue is full (counted).  The ui task.
bool post_smartpanel_key(std::uint8_t quarter, bool pressed, std::uint32_t now_ms);

// Posts the gesture of a swipe in direction `swipe_dir` (0 up, 1 down, 2 left, 3 right, as the screen's touch state
// machine): LEFT and RIGHT enter the model as its classified gestures (A-127), UP and DOWN are not posted (true,
// nothing to do); false when the queue is full (counted).  The ui task.
bool post_smartpanel_gesture(std::uint8_t swipe_dir, std::uint32_t now_ms);

// Posts a touch of the screen (Model::touch: no proximity measurement for 500 ms); false when the queue is full
// (counted).  The ui task.
bool post_smartpanel_touch(std::uint32_t now_ms);

// Posts the width in px of the custom icon the screen draws on the thermostat page (Model::set_therm_icon_width,
// `g_therm_icon_w`); false when the queue is full (counted).  The ui task.
bool set_smartpanel_therm_icon_width(std::uint8_t px);

// Touch inputs the queue refused since start (the screen shows a change with its red frame).  Any task.
std::uint32_t smartpanel_input_dropped();

// The Polish reason why the SmartPanel screen falls back to the service UI (another module type, no model, the UART
// failed, no snapshot within cfg::kTfbusSnapFirstMs), nullptr when the screen shows the model.  Any task.
const char *smart_panel_screen_fault();

} // namespace tfbus

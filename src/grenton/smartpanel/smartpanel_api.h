#pragma once

// Public SmartPanel API of the grenton module for the ui: the SmartPanel snapshot (button labels, icons, LEDs,
// pages, PANEL state) and the touch input queue (ui task -> grenton task).  Included only by src/ui/smartpanel/
// and by the SmartPanel files of src/grenton/smartpanel/ and src/grenton/script/smartpanel/; built only on a board
// with the SmartPanel feature (and Lua, whose PANEL objects it shows).  Thin header (scripts/build/features.py
// "smartpanel" headers): declarations only, so the screen's source adapter (src/ui/smartpanel/snap_source.cpp)
// compiles it in the tfbus image too, where its calls sit under `if constexpr` (G3) and are never linked.
// The structs of the snapshot are in lib/smartpanel/smartpanel_snap (usable without a Lua VM); only declared here, so
// a caller includes smartpanel_snap.h for the full type.
//
// Threads: smart_panel_snap_seq() any task; copy_smart_panel_snap() and the post_* / note_* functions from the ui
// task (never wait longer than cfg::kGrentonLockWaitMs).  The grenton task writes the snapshot under its mutex.

#include <cstdint>

namespace smartpanel
{
struct SmartPanelSnap;
}

namespace grenton
{

// Current SmartPanel snapshot sequence number (std::atomic, any task).
// Incremented by the grenton task only when the visible content changes.
std::uint32_t smart_panel_snap_seq();

// Copies the SmartPanel snapshot under a mutex with timeout; the ui-owned no-CLU fields of `snap` (no_clu_sign,
// no_clu_blink, freedraw_no_clu_screen) are kept (UI-5).
// Returns true when `snap` is filled; false if not ready or timed out.
// Call from the ui task when smart_panel_snap_seq() has changed.
bool copy_smart_panel_snap(smartpanel::SmartPanelSnap &snap);

// Kind of a SmartPanel input event.
enum class SmartPanelEventKind : std::uint8_t
{
  Button,
  Gesture,
  TouchPresence
};

// One SmartPanel input event (ui task -> grenton task).
struct SmartPanelInputEvent
{
  SmartPanelEventKind kind = SmartPanelEventKind::Button;
  std::uint8_t button_nr = 0;   // 1-based button number (1..16)
  bool value = false;           // true = pressed, false = released
  std::uint8_t gesture_dir = 0; // 0=Up, 1=Down, 2=Left, 3=Right
  bool big_icon = false;        // thermostat press: the shown custom icon is wider than 64 px (big-icon view)
};

// Enqueues a SmartPanel input event from the ui task without waiting.
// Returns false if the queue is full.
bool post_smartpanel_input(const SmartPanelInputEvent &ev);

// Enqueues a button press or release; false if the queue is full.  Ui task.
bool post_smartpanel_button(std::uint8_t button_nr, bool pressed, bool big_icon = false);
// Enqueues a gesture (0=Up, 1=Down, 2=Left, 3=Right); false if the queue is full.  Ui task.
bool post_smartpanel_gesture(std::uint8_t gesture_dir);
// Counts one SmartPanel input the ui task lost because the queue was full and no retry keeps it
// (Z-155); shown on the dashboard (Snapshot::smartpanel_input_dropped).  Ui task, never waits.
void note_smartpanel_input_dropped();
// Enqueues a touch presence (display wake / proximity); false if the queue is full.  Ui task.
bool post_smartpanel_touch_presence();
// Counts one failed SmartPanel key action (a press that did not reach Lua, or whose key handler failed); the ui
// shows the red error frame while the sequence changes (own addition, operator 2026-10-15).  Any task, never waits.
void note_smartpanel_key_failed();
// Sequence of failed SmartPanel key actions since start (std::atomic).  Any task.
std::uint32_t smartpanel_key_fail_seq();

} // namespace grenton

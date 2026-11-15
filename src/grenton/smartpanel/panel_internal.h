#pragma once

// Private header of the SmartPanel code of the grenton module: the snapshot store
// (src/grenton/script/smartpanel/smartpanel_snap.cpp) and the input queue (smartpanel_input.cpp) used by
// panel_hooks.cpp.  Not an API for the rest of the firmware: the grenton code uses
// panel_hooks.h, the ui uses smartpanel_api.h.
//
// Threads: create_snap_mutex() / create_input_queue() from grenton::start(); input_dropped(), key_undelivered(),
// key_handler_errors() and key_remote_failed() any task; all others from the grenton task only.

#include <cstdint>

#include "grenton/smartpanel/smartpanel_api.h"

namespace grenton::runtime
{
class Vm;
}

namespace grenton::internal
{

// Creates the snapshot mutex (static buffer).  Once, from grenton::start().
void create_snap_mutex();

// Allocates the SmartPanel snapshot and its staging buffer in PSRAM (no-op once allocated).
// Grenton task, at start, before any script is loaded.
void ensure_smart_panel_snap();

// Rebuilds the SmartPanel snapshot from the current Lua VM state and publishes it under the snapshot mutex;
// the sequence number grows only on a visible change.  Grenton task only, while the Lua VM is open.
void update_smart_panel_snap(runtime::Vm &vm);

// Arms the one-time duration log of the next update_smart_panel_snap() call; grenton task, after a script load.
void log_next_smart_panel_snap_cost();

// Creates the input event queue (SRAM, static buffer).  Once, from grenton::start().
void create_input_queue();

// Dequeues a SmartPanel input event; false if the queue is empty.  Grenton task only.
bool take_smartpanel_input(SmartPanelInputEvent &ev);

// SmartPanel inputs lost on a full queue since start (Z-155).  Any task.
std::uint32_t input_dropped();

// Counts a button press the grenton task could not deliver (no open Lua, no PANEL_BUTTON) and raises the red
// error frame.  Grenton task.
void note_key_undelivered();
// Counts a failed Lua handler of a SmartPanel key event and raises the red error frame.  Grenton task.
void note_key_handler_error();
// Counts a remote call to another CLU, made by a SmartPanel key handler, that was not sent or not answered in its
// session time, and raises the red error frame.  Grenton task.
void note_key_remote_failed();
// Counters of the three functions above since start.  Any task.
std::uint32_t key_undelivered();
std::uint32_t key_handler_errors();
std::uint32_t key_remote_failed();

} // namespace grenton::internal

#pragma once

// PANEL_PAGE (class 19) plugin interface (objects_page.cpp, CLU 5.15.24 setters / getters / methods).
// Provides the configure function, the event-raise helpers used by the PANEL plugin and the Object_k_Id accessor
// the snapshot and the thermostat page read.  Length limits are in
// lib/smartpanel/smartpanel_page/src/smartpanel_page.h (no Lua dependency, testable).
//
// Thread safety: all functions must be called from the grenton task only.

#include <cstddef>

#include "smartpanel_page.h"
#include "class_catalog.h"

struct lua_State;

namespace smartpanel
{

// Configures a ClassPlugin for PANEL_PAGE: construct, write_results, push_results and execute.
// Called from register_plugin() when iterating kObjects.
void configure_page_plugin(grenton::runtime::ClassPlugin &plugin);

// Host hook called when a set of Object_X_Id (object `obj_nr` 1..4) on the thermostat page at Vm slot
// `page_slot` is refused because the id `id` names no Thermostat (5.15.24 method_set_object_id).  nullptr =
// none.  Set once at start, before the scripts load; the hook runs on the grenton task.
using PageIdRefusedHook = void (*)(lua_State *state, int page_slot, int obj_nr, const char *id);
void register_page_id_refused_hook(PageIdRefusedHook hook);

// Raises OnPageOpen (event 0) for the PANEL_PAGE at Vm slot `slot`.
// Call when the PANEL's active page switches to this page number.
void raise_page_open(lua_State *state, int slot);

// Raises OnPageClose (event 1) for the PANEL_PAGE at Vm slot `slot`.
// Call when the PANEL's active page switches away from this page.
void raise_page_close(lua_State *state, int slot);

// Raises OnDraw (event 2) for the PANEL_PAGE at Vm slot `slot`.
// Call when the PANEL requests a freedraw redraw.
void raise_page_draw(lua_State *state, int slot);

// Raises OnThermNModeButtonClick (events 4–7) for thermostat index 1–4.
// Call from the screen task API (through the grenton task only).
void raise_therm_mode_click(lua_State *state, int slot, int therm_index);

// Writes Object_k_Id (k 0..3) of the PANEL_PAGE at Vm slot `slot` as the module received it into `out` (`cap`
// bytes): the text on a thermostat page (PageType 2), else the decimal value of the stored byte (the button
// number).  false (and "") when the page has no state or k is out of range.
bool page_object_id_text(lua_State *state, int slot, int k, char *out, std::size_t cap);

// Frees the CLU memory of every PANEL_PAGE (called from the SmartPanel plugin reset on a new script).
void reset_page_state();

} // namespace smartpanel

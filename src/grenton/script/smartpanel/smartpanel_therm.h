#pragma once

// Purpose: SmartPanel thermostat page (PANEL_PAGE PageType 2) of the emulated module and the CLU side that
// serves its requests.  The module part is the 7.0.6 page state machine (lib/smartpanel/smartpanel_page therm_page.h,
// A-38): only the shown thermostat of the shown page is read (group get 254, single-get fallback, 3 s cycle),
// buttons, pending sets.  The CLU part is the CLU 5.15.24 request ring (panel_req_queue.h): each request
// becomes the Lua call of make_request_from_panel ("THE2118:get(14)", remote
// "CLU220000001:execute(0,\"THE2118:get(14)\")") run as a coroutine; replies go back to the page.
// While the screen is off the page does not poll (A-37).
//
// Thread safety: all functions must be called from the grenton task only.
// Memory: the page state and the request ring live in PSRAM (allocated once by init_therm_state).

#include <cstdint>

#include "smartpanel_snap.h"

struct lua_State;

namespace grenton::runtime
{
enum class ReqKind : std::uint8_t;
}

namespace grenton::internal
{

// Allocates the page state and the request ring in PSRAM if not yet allocated.
// Safe to call multiple times (no-op once allocated).  Grenton task, at startup.
void init_therm_state();

// Script reload, before the new scripts load: the page starts again from the first named object, the ring is
// emptied (the calls of the old VM never answer) and the "id refused" warnings may be logged again (a set
// refused during the load is then recorded).  Grenton task.
void reset_therm_state();

// Fills the thermostat snapshot `snap` for the shown page `page_idx` from the module's page state and the
// page's Object_X_Name / Object_X_CustomIcon features.  Pure read.  Grenton task.
void fill_therm_snap_from_state(lua_State *state, int page_idx, smartpanel::ThermostatSnap &snap);

// Touch event of a thermostat field (virtual buttons 101..104).  `big_icon`: the ui saw a custom icon wider
// than 64 px at the press.  Grenton task.
void handle_therm_button_input(lua_State *state, int button_nr, bool pressed, bool big_icon, std::uint32_t now);

// One step of the page and the ring: which page is shown, button hold / idle tick, poll cycle (only while
// `screen_on`), queued requests run as Lua calls.  Every loop pass of the grenton task.
void step_therm_page(lua_State *state, std::uint32_t now, bool screen_on);

// A finished deferred Lua call: true when Vm job `job` belonged to a ring slot and was handled (reply to the page,
// one re-run on "error", or the slot freed).  From flush_finished_reqs in the grenton task.
bool handle_therm_query_reply(std::uint32_t job, const char *req_text, grenton::runtime::ReqKind reply_kind);

// A set of Object_X_Id (object `obj_nr` 1..4) on the thermostat page at Vm slot `page_slot` was refused: `id`
// names no Thermostat (5.15.24 rule).  Logged once per object, counted in therm_ids_refused.  PANEL_PAGE hook,
// grenton task.
void note_therm_id_set_refused(lua_State *state, int page_slot, int obj_nr, const char *id);

// Objects whose Object_X_Id gives no call (empty, longer than 23 characters, or "CLU" without "->") or whose
// set was refused (no Thermostat of that name), since the last script load; shown on the dashboard.  Grenton
// task.
std::uint8_t therm_ids_refused();

// Requests dropped because the ring of 15 was full ("BUFFER IS OVERFLOWING"), since the last script load;
// shown on the dashboard.  Grenton task.
std::uint32_t therm_requests_dropped();

} // namespace grenton::internal

#pragma once

// SMART_PANEL_FM_4 plugin: PANEL_BUTTON (30), PANEL (29), PANEL_PAGE (19),
// PANELSENSTEMP (20), PANELSENSLIGHT (21) classes, like CLU 5.15.24 with the SmartPanel 7.0.6 module behind them
// (build/spec-smartpanel-objects.md).  Registers all five classes and the SMART_PANEL_FM_4 module descriptor.
//
// PANEL_BUTTON: full press timing (OnClick/ShortPress/LongPress/OnHold), Mode
// (monostable/bistable/locked), LED code of the Show methods, Label, IconA, IconB with the CLU limits.
// Press/release entered via apply_button_input(); the stage-4 screen and tests call it.
//
// PANEL (class 29): methods, setters with the CLU casts and execute aliases, page navigation, gestures, display
// on/off, FreeDraw list, cleaning mode, beep cue (objects_panel.h).
// PANEL_PAGE: CLU memory of Object_k_Id / Name / CustomIcon, setters, getters and methods (objects_page.h).
// PANELSENSTEMP / PANELSENSLIGHT: lSensClass fields and report rule, module sampling stage on the plugin tick;
// Value is the number 0.0 until the first module report (Z-110) (objects_sensors.h).
//
// Snapshot (button labels/icons/LEDs/mode, page settings, PANEL display state,
// draw list, gesture icons): thread-safe under a mutex, PSRAM, published only on change.
//
// All public functions must be called from the grenton task only,
// except get_snapshot() which may be called from the ui task under the snapshot mutex.

#include <cstdint>

#include "smartpanel_button.h"

struct lua_State;

namespace smartpanel
{

// Registers PANEL_BUTTON, PANEL, PANEL_PAGE, PANELSENSTEMP, PANELSENSLIGHT classes
// and the SMART_PANEL_FM_4 module descriptor.
// Must be called once before OBJECT:new (from grenton::start() or a native test).
bool register_plugin();

// Applies a button press or release event to the PANEL_BUTTON identified by
// (module_sn, button_number).  value = 1 means pressed, 0 means released.
// Fires CLU events (OnValueChange, OnSwitchOn/Off, OnClick/ShortPress/LongPress/OnHold).
// Called by the stage-4 screen (touch ISR) or by native tests.  Returns false when the script has no such
// PANEL_BUTTON (the input reaches no object); true otherwise, also when a locked button drops it or cleaning
// mode stores it.
bool apply_button_input(lua_State *state, std::uint32_t module_sn, std::uint8_t button_number,
                        bool value);

// Applies the key states touched during cleaning mode once no PANEL cleans any more (with their events); a
// no-op otherwise.  Called by the grenton-task tick and by StartCleaningMode(0).  Grenton task only.
void reevaluate_buttons_after_cleaning(lua_State *state);

// Resolves the PANEL_BUTTON slot's module SN (by matching slot_number == button_nr - 1)
// and applies button input. `button_nr` is 1-based (1..16). Uses `fallback_sn` if no matching
// slot is found. Returns false for a number out of range, no state or no matching PANEL_BUTTON (Z-132).
bool dispatch_smartpanel_button_input(lua_State *state, std::uint8_t button_nr, bool value,
                                      std::uint32_t fallback_sn);

// Returns the LED state, blink-on flag, and blink phase for the PANEL_BUTTON at Vm slot `slot`.
// `led` receives the current LedState; `led_on` receives led_is_on() at this instant;
// `blink_phase_ms` receives ButtonSlot::blink_phase_ms (0 when not blinking).
// Returns false when the slot is out of range or the state array has not been allocated.
// Called from the grenton task only (reads the per-slot state array).
bool get_button_led(int slot, LedState &led, bool &led_on, std::uint32_t &blink_phase_ms);

} // namespace smartpanel

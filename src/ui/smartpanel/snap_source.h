#pragma once

// Source adapter of the SmartPanel screen (src/ui/smartpanel/): the one place that picks where the screen's snapshot
// comes from and where its touch input goes.  In the CLU image (board::kFeatures.tfbus_slave off) that is the Lua
// PANEL objects of the grenton module (grenton/smartpanel/smartpanel_api.h: button numbers, the no-CLU sign decided
// here from the grenton status); in the tfbus image the SMART_PANEL_FM_4 module model of the tfbus module (tfbus.h:
// the module's touch quarters, the no-CLU sign and the key LEDs from the model, operator 2026-10-24, A-117).  The
// choice is one `if constexpr` per function (G3), no board names.
//
// Threads: ui task only.

#include <cstdint>

#include "bsp/board.h"
#include "smartpanel_snap.h"

namespace smartpanel_oled
{
class IconTable;
}

namespace ui::smartpanel::source
{

// The screen shows the module model (tfbus image): touch fields are the module's quarters, the key LEDs and the
// no-CLU sign come from the model, the screen adds no press flash of its own.
inline constexpr bool kModule = board::kFeatures.tfbus_slave;

// Sequence of the source's snapshot (a change means a newer snapshot may be there).
std::uint32_t snap_seq();

// Copies the source's snapshot into `snap`; false when none is ready (snap unchanged).  The CLU source keeps the
// no-CLU fields this task decides (refresh_no_clu).
bool copy_snap(::smartpanel::SmartPanelSnap &snap);

// Updates the no-CLU sign, its blink phase and the free-draw time-out screen of `snap` at now_ms from the grenton
// status (CLU source); the module source sets them in the model, so nothing changes.  True when a field changed.
bool refresh_no_clu(::smartpanel::SmartPanelSnap &snap, std::uint32_t now_ms);

// The key the touch state machine carries for screen field `field` (0..3), 0 for none: the CLU source maps the
// field to the configured button number (thermostat page: 101..104) of the shown page of `snap` (nullptr: none);
// the module source posts quarter field + 1 (the model maps the quarter to its button itself, `page_quarter_button`
// 0x7240).
std::uint8_t key_of_field(const ::smartpanel::SmartPanelSnap *snap, int field);

// Posts a press or release of `key` (key_of_field) at now_ms; `big_icon` is the thermostat big-icon view of the CLU
// source (the module source reports the icon width instead, report_icon_width).  False when the queue refused it.
bool post_key(std::uint8_t key, bool pressed, bool big_icon, std::uint32_t now_ms);

// Posts the gesture of a swipe in direction `dir` (0 up, 1 down, 2 left, 3 right); false when the queue refused it.
bool post_gesture(std::uint8_t dir, std::uint32_t now_ms);

// Posts a touch of the screen (display wake of the CLU source, the proximity pause of the module); false when refused.
bool post_touch(std::uint32_t now_ms);

// Counts an input the ui lost (CLU source; the module source counts every refused post itself).
void note_dropped();

// Counts a failed key action (CLU source: the press did not reach Lua; the module source has no key failure, only
// dropped inputs).
void note_key_failed();

// Sequence of the failures the red error frame shows: failed key actions (CLU source), dropped inputs (module).
std::uint32_t key_fail_seq();

// Module source: keeps the model told the width of the custom icon the thermostat page of `snap` draws (posted on a
// change; a refused post is retried on the next call).  Nothing for the CLU source.
void report_icon_width(const ::smartpanel::SmartPanelSnap &snap, const smartpanel_oled::IconTable &icons);

// Resets the reported icon width (the model is told again on the next report_icon_width).
void reset_icon_width();

} // namespace ui::smartpanel::source

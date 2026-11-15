#pragma once

// Purpose: full-screen SmartPanel simulation view.
// Displays the background skin, OLED canvas (scaled 3x), 4 button LEDs,
// and processes touch gestures and button presses.
//
// Thread safety: callable only from the ui task (Core 1, priority 4).

namespace ui::smartpanel
{

// Builds the SmartPanel screen view and registers touch handlers.
void smartpanel_screen_create();

// Cleans up the SmartPanel screen view and removes touch event callbacks.
void smartpanel_screen_destroy();

// Full refresh: OLED framebuffer, LEDs, beep indicator, skin background and separators.
// Called every cfg::kUiStatusRefreshMs by main_refresh().
void smartpanel_screen_refresh();

// Fast tick: called on every ui loop pass (5–30 ms) in SmartPanel mode.
// Re-renders the OLED when the Grenton snap sequence number changed; updates LED
// colours from FeedbackWindows; updates the beep frame.
// Sets LVGL styles only when the value changes (cached per LED and frame).
void smartpanel_screen_tick();

// Posts key releases the input queue refused earlier (Z-155, R09-06).  Ui task; any view, so a release left by a
// view switch still goes out in the service view.
void smartpanel_screen_flush_releases();

} // namespace ui::smartpanel

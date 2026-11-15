#pragma once

// Display state of this controller as the web page shows it (/api/status "display.state") and the decisions that
// follow from it: which /health/ready hardware checks apply and whether the ESP32 plugin offers the backlight
// channel.  Built on every board (also without a display, where the state is always None), so the always-built
// web code reads it without the screen libraries; lib/ui/screen_capture re-exports it for the screen code.
//
// Threads: pure functions without state; callable from any task and on the PC (native tests).

#include <cstdint>

namespace ui_display_state
{

// Display of this controller as the web page shows it.
enum class DisplayState : uint8_t
{
  None,   // image built without a screen: a normal state, no screen preview on the page
  Ok,     // the screen shows frames
  Failed, // the screen should work but does not (driver, LVGL, safe mode): an anomaly
};

// State from the facts: `built_with_panel` (image with LCD and LVGL), `display_ready` (driver up)
// and `ui_running` (ui task started).
DisplayState display_state(bool built_with_panel, bool display_ready, bool ui_running);
// Name used in /api/status: "none", "ok", "failed".
const char *display_state_name(DisplayState s);
// True when the hardware readiness checks (display, touch) apply to this image: the image has a
// screen (state is not None).  When false, /health/ready skips the display and touch checks.
bool ready_check_hw(DisplayState s);
// True when an image with this built_with_panel flag should offer the ESP32 backlight channel.
// On a no-display image the channel is absent; a binding saved from a panel image is ignored.
// constexpr so the ESP32 plugin can drop its backlight code at compile time on a board without one (Z-803).
constexpr bool display_has_backlight(bool built_with_panel)
{
  return built_with_panel;
}
// True when the screen must show the service view although `smartpanel` is the configured screen mode: the uplink
// has no address and either the configuration AP runs or the uplink has been down for at least `threshold_ms`
// (`offline_ms`: time since the uplink was last up, or since start), so the user sees the network problem.
bool force_service_screen(bool ap_active, bool uplink_up, uint32_t offline_ms, uint32_t threshold_ms);

} // namespace ui_display_state

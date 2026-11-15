// Display state of the controller for the web page (ui_display_state.h): the state from the facts, its JSON name
// and the decisions that depend on it.

#include "ui_display_state.h"

namespace ui_display_state
{

// None without a panel in the image, Ok with a running driver and ui task, Failed otherwise.
DisplayState display_state(bool built_with_panel, bool display_ready, bool ui_running)
{
  if (!built_with_panel)
  {
    return DisplayState::None;
  }
  return display_ready && ui_running ? DisplayState::Ok : DisplayState::Failed;
}

// JSON name of a display state; an out-of-range value reads as "failed".
const char *display_state_name(DisplayState s)
{
  switch (s)
  {
  case DisplayState::None:
    return "none";
  case DisplayState::Ok:
    return "ok";
  case DisplayState::Failed:
    return "failed";
  }
  return "failed";
}

// True when the /health/ready hardware checks (display and touch) are applicable for this state.
// None means the image was built without a screen; skipping is correct, not an error.
bool ready_check_hw(DisplayState s)
{
  return s != DisplayState::None;
}

// True when the service view replaces the SmartPanel view: no uplink and either the AP runs or the outage is long.
bool force_service_screen(bool ap_active, bool uplink_up, uint32_t offline_ms, uint32_t threshold_ms)
{
  return !uplink_up && (ap_active || offline_ms >= threshold_ms);
}

} // namespace ui_display_state

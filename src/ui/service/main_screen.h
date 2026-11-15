#pragma once

// Main screen: status bar and the tabs Start / Grenton / Moduł / Diagnostyka / System.
// ui task only.

#include "settings_model.h"

namespace ui::service
{

// Builds the screen once (from ui::start()).
void main_create();
// Refreshes the data (clock, network, power, memory, Grenton state) – about every 1 s.
void main_refresh();
// Fast tick on every ui loop pass: in SmartPanel mode delegates to smartpanel_screen_tick().
void main_tick();
// Marks the ui settings copy stale after a settings save (any task: only sets a flag; called by the ui settings
// listener, Z-933 U-10).
void settings_changed();
// The ui task's settings copy in PSRAM, refreshed after a save; nullptr without memory for it.  ui task only.
const settings::Settings *ui_settings();
// Shows the service view instead of the SmartPanel view until the next restart (start-up touch hold).  ui task only.
void request_service_view();

} // namespace ui::service

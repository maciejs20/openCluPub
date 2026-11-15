#pragma once

// TF-Bus card of the Diagnostyka tab (tfbus image, instead of the Grenton tab of the CLU images, CLAUDE.md ch. 8
// service minimum): module type, serial number, address, mode with NO CLU and, for the SmartPanel, whether the
// configuration came from the CLU, and with the SmartPanel screen the reason it falls back to the service view
// (tfbus::smart_panel_screen_fault).  The text comes from tfbus::service_text() (lib/tfbus/tfbus_status).  The code
// (tfbus_status.cpp) is built only with board::kFeatures.tfbus_slave; callers sit under `if constexpr`.
//
// Threads: ui task only (LVGL).  Data from the published TF-Bus snapshot, never a lock of the tfbus task.

#include <lvgl.h>

namespace ui::service
{

// Builds the card as the first child of `parent` (every service-view build).
void tfbus_status_create(lv_obj_t *parent);

// Forgets the label pointer before the service view is cleaned; refresh does nothing until the next create.
void tfbus_status_teardown();

// Refreshes the card from the snapshot (every cfg::kUiStatusRefreshMs); the label changes only when its text differs.
void tfbus_status_refresh();

} // namespace ui::service

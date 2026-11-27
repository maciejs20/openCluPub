#pragma once

// "Grenton" tab of the main screen: the state of the Grenton module – phase, panel address, serial
// number, the Secret Key (only in the factory phase, docs/grenton.md D-12), the Lua state and the
// number of Grenton irregularities the web dashboard lists.  The texts come from lib/ui/grenton_screen.
//
// Threads: ui task only (LVGL).  Data from snapshots: grenton::status(), the settings and network
// copies passed in, core_fs::formatted_at_boot() and grenton::element_names_stats(); no blocking call
// beyond the bounded lock wait of grenton::status().

#include <lvgl.h>

#include <cstdint>

#include "net/net.h"
#include "settings_model.h"

namespace ui::service
{

// Builds the tab content inside `tab` (every service-view build); reuses the State block of an earlier build.
void grenton_status_create(lv_obj_t *tab);

// Forgets the tab's label pointers before the service view is cleaned (the State block is kept for the next build);
// refresh does nothing until the next grenton_status_create().
void grenton_status_teardown();

// Refreshes the labels from the Grenton snapshot and the fault list (CLU and GATE faults); a label changes only when
// its text differs.  Called with the other status labels (every cfg::kUiStatusRefreshMs), with the settings copy the
// caller already holds (no second copy on the ui stack).
void grenton_status_refresh(const settings::Settings &cfg);

// Screen area of the Secret Key line while it is visible on the screen now (Z-916: the web preview covers it for a
// viewer without a session); false when it is hidden, scrolled out or the tab is not built.  ui task only.
bool grenton_status_secret_area(uint16_t &x, uint16_t &y, uint16_t &w, uint16_t &h);

} // namespace ui::service

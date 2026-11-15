// SmartPanel part of GET /api/status (smartpanel_status.h): the skin background loader state and the SmartPanel
// counters of the grenton status snapshot.  Built only on a board with the SmartPanel feature.

#include "grenton/smartpanel/smartpanel_status.h"

#include "grenton/grenton.h"
#include "ui/ui.h"

namespace grenton::smartpanel_status
{

// Adds "skin_bg" (requested skin, shown, given up, attempts, cause of the last failed attempt; Z-201) to `root` and
// the dropped input, undelivered key presses, failed key handlers and their failed remote calls, refused thermostat
// ids and dropped thermostat requests to `o`.  httpd task.
void fill(JsonObject root, JsonObject o, const Snapshot &g)
{
  const ui::BackgroundStatus b = ui::background_status();
  JsonObject bg = root["skin_bg"].to<JsonObject>();
  bg["skin"] = static_cast<const char *>(b.skin);
  bg["ready"] = b.ready;
  bg["failed"] = b.failed;
  bg["attempts"] = b.attempts;
  bg["error"] = b.error;
  o["smartpanel_input_dropped"] = g.smartpanel_input_dropped;
  o["smartpanel_key_undelivered"] = g.smartpanel_key_undelivered;
  o["smartpanel_key_handler_errors"] = g.smartpanel_key_handler_errors;
  o["smartpanel_key_remote_failed"] = g.smartpanel_key_remote_failed;
  o["smartpanel_therm_ids_refused"] = g.smartpanel_therm_ids_refused;
  o["smartpanel_therm_req_dropped"] = g.smartpanel_therm_req_dropped;
}

} // namespace grenton::smartpanel_status

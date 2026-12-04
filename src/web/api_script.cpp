// Project engine report of the JSON API (api_script.h): one writer for /api/status and /health/ready.  httpd task.

#include "web/api_script.h"

#include "grenton/grenton.h"

namespace web
{

// The whole report; a lock wait that ran out gives the held copy of the last good one, or before any the empty report
// (Z-901; its keys stay the same).  copy_script_report leaves `s_held` unchanged on a timeout.  httpd task.
void fill_script(JsonObject o)
{
  static grenton::ScriptReport s_held;
  grenton::copy_script_report(s_held);
  const grenton::ScriptReport &r = s_held;
  o["engine"] = r.engine;
  o["loaded"] = r.loaded;
  o["emergency"] = r.emergency;
  o["ready"] = r.ready;
  o["load_error"] = r.load_error;
  JsonObject t = o["objects"].to<JsonObject>();
  t["used"] = r.objects;
  t["max"] = r.objects_max;
}

} // namespace web

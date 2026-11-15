// Project engine report of the JSON API (api_script.h): one writer for /api/status and /health/ready.  The anomaly list
// is copied into a block of this request (board::kLimits.static_anomalies entries, none on a Lua board), not onto the
// httpd stack.  httpd task.

#include "web/api_script.h"

#include "bsp/board.h"
#include "core/psram.h"
#include "grenton/grenton.h"

namespace web
{
namespace
{

// "<name>": {"used": n, "max": m}.
void used_max(JsonObject o, const char *name, std::uint32_t used, std::uint32_t max)
{
  JsonObject t = o[name].to<JsonObject>();
  t["used"] = used;
  t["max"] = max;
}

// "req": answered, refused, unanswered, the last refused body and its anomaly kind.
void fill_req(JsonObject o, const grenton::ScriptReport &r)
{
  JsonObject q = o["req"].to<JsonObject>();
  q["answered"] = r.req_answered;
  q["refused"] = r.req_refused;
  q["unanswered"] = r.req_unanswered;
  q["last_refused"] = static_cast<const char *>(r.req_last_refused);
  q["last_kind"] = r.req_last_kind;
}

// "anomalies": [{kind, file, line}, ...] of the last load.
void fill_anomalies(JsonObject o)
{
  JsonArray list = o["anomalies"].to<JsonArray>();
  constexpr std::size_t kCap = board::kLimits.static_anomalies;
  if constexpr (kCap > 0)
  {
    psram::Array<grenton::ScriptAnomaly> rows = psram::make_array<grenton::ScriptAnomaly>(kCap);
    if (!rows)
    {
      return;
    }
    const std::size_t n = grenton::copy_script_anomalies(rows.get(), kCap);
    for (std::size_t i = 0; i < n; ++i)
    {
      JsonObject a = list.add<JsonObject>();
      a["kind"] = rows[i].kind;
      a["file"] = rows[i].file;
      a["line"] = rows[i].line;
    }
  }
}

} // namespace

// The whole report; a lock wait that ran out gives the held copy of the last good one, or before any the empty report
// of the engine (Z-901; its keys stay the same).  copy_script_report leaves `s_held` unchanged on a timeout.  httpd
// task.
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
  used_max(o, "objects", r.objects, r.objects_max);
  o["events"] = r.events;
  o["actions"] = r.actions;
  o["variables"] = r.variables;
  JsonObject mem = o["memory"].to<JsonObject>();
  mem["names"] = r.names_bytes;
  mem["pool"] = r.pool_bytes;
  mem["objects"] = r.object_bytes;
  mem["texts"] = r.text_bytes;
  o["anomaly_total"] = r.anomaly_total;
  o["anomalies_dropped"] = r.anomalies_dropped;
  fill_anomalies(o);
  fill_req(o, r);
  o["clients"] = r.clients;
  o["events_dropped"] = r.events_dropped;
  o["action_errors"] = r.action_errors;
  o["remote_failed"] = r.remote_failed;
  o["reports_dropped"] = r.reports_dropped;
  o["text_cut"] = r.text_cut;
}

} // namespace web

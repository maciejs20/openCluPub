// openClu's definitions of the link-time hooks of the shared web code (web/hooks.h, Z-927): the screen overlay and the
// sleep inhibit of an upload, and openClu's figures in GET /api/memory.  Handlers run in the httpd task.

#include "web/hooks.h"

#include "bsp/board.h"
#include "diag/hwtest.h"
#include "grenton/grenton.h"
#include "power/power_manager.h"
#include "ui/ui.h"

namespace web
{

// Shows the progress on the screen; nothing on a board without a display (rule G3).
void upload_progress(int percent)
{
  if constexpr (board::kFeatures.display)
  {
    ui::ota_progress(percent);
  }
  else
  {
    (void)percent;
  }
}

// Shows the upload result on the screen; nothing on a board without a display.
void upload_finished(bool ok)
{
  if constexpr (board::kFeatures.display)
  {
    ui::ota_finished(ok);
  }
  else
  {
    (void)ok;
  }
}

// No sleep during the upload and the screen awake; the end only lifts the inhibit.
void upload_inhibit_sleep(bool on)
{
  power_manager::set_inhibit(power::kInhibitOta, on);
  if (on)
  {
    power_manager::request(power_manager::Action::Wake);
  }
}

// Whether the hardware test lowered the lowest free internal RAM (`internal_min_by_hwtest`, Z-1026, every board) and
// the LVGL own pool figures (0.2.14, ui::lvgl_pool()); the pool is left out while the ui has not published it (no
// screen) and exists only on a board with a display.
void memory_extra_pool(JsonReply &r)
{
  JsonObject parent = r.doc().to<JsonObject>();
  parent["internal_min_by_hwtest"] = hwtest::min_free_lowered();
  if constexpr (board::kFeatures.display)
  {
    const ui::LvglPool p = ui::lvgl_pool();
    if (p.total != 0)
    {
      JsonObject o = parent["lvgl"].to<JsonObject>();
      o["total"] = p.total;
      o["used"] = p.used;
      o["peak"] = p.peak;
      o["free_biggest"] = p.free_biggest;
      o["frag_pct"] = p.frag_pct;
      o["chunks"] = p.chunks;
      o["max_chunks"] = p.max_chunks;
      o["at_limit"] = p.at_limit;
      o["chunk_failed"] = p.chunk_failed;
    }
  }
  r.put();
}

// The per-object state of the Grenton script (feature cells, event lists, object tables): counted by the Lua engine,
// zeros on a board without it (the same JSON on every board, G6).
void memory_extra_objects(JsonDocument &doc)
{
  grenton::ObjectMemory objects{};
  if constexpr (board::kFeatures.lua)
  {
    objects = grenton::object_memory();
  }
  JsonObject obj = doc["objects"].to<JsonObject>();
  obj["bytes"] = objects.bytes;
  obj["internal_bytes"] = objects.internal_bytes;
}

} // namespace web

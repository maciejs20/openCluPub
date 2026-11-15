#pragma once

// Product part of GET /api/memory (Z-927): what the product adds to the flash section of the reply.  Inline, so the
// reply is built by the same code in place; another product supplies this header under the same name.  openClu: the
// assets partition (D-47), with nothing on a board without the feature (rule G3 of docs/architektura.md).
//
// Threads: httpd handlers only.

#include <ArduinoJson.h>

#include <cstdint>

#include "bsp/board.h"
#include "web/api_assets_json.h"
#include "web/json_reply.h"

namespace web
{

// Bytes of data read from flash instead of the firmware rodata.  openClu: fonts and skins from the assets partition, 0
// when the image is not in use (its data size is then unknown).
[[gnu::always_inline]] inline std::uint32_t memory_moved_rodata_bytes()
{
  if constexpr (board::kFeatures.assets)
  {
    return assets_data_bytes();
  }
  else
  {
    return 0;
  }
}

// When `label` is a partition of the product: fills its row `o` and returns true.
[[gnu::always_inline]] inline bool memory_fill_partition(JsonObject o, const char *label)
{
  if constexpr (board::kFeatures.assets)
  {
    return fill_assets_partition(o, label);
  }
  else
  {
    (void)o;
    (void)label;
    return false;
  }
}

// Sends the product's own objects of the "flash" section in reply `r`.  Without the assets feature there is no assets
// partition: the object is left out.
[[gnu::always_inline]] inline void memory_extra_flash(JsonReply &r)
{
  if constexpr (board::kFeatures.assets)
  {
    fill_assets_memory(r.doc()["assets"].to<JsonObject>());
    r.put();
  }
  else
  {
    (void)r;
  }
}

} // namespace web

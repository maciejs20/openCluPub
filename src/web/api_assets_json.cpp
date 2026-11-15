// Assets partition part of the web API (api_assets_json.h): the JSON of the start check of the assets module for
// /api/status and /api/memory.  Built only on a board with the assets feature (scripts/build/features.py).

#include "web/api_assets_json.h"

#include <cstdio>
#include <cstring>

#include "asset_image.h"
#include "assets/assets.h"
#include "assets/assets_status.h"

namespace web
{

// Fills the /api/status "assets" object from one copy of the start check (or of the last upload).
void fill_assets_status(JsonObject o)
{
  const assets::Status a = assets::status();
  o["state"] = asset_image::state_code(a.state);
  o["error"] = asset_image::error_code(a.error);
  o["version"] = a.version;
  o["version_expected"] = asset_image::kVersion;
  // Content identity of the image in use (CRC32 of its entry table, the same as in bin/assets.bin): empty without one.
  char checksum[9] = {};
  if (a.checksum != 0)
  {
    std::snprintf(checksum, sizeof checksum, "%08x", static_cast<unsigned>(a.checksum));
  }
  o["checksum"] = static_cast<const char *>(checksum);
  o["fonts"] = a.fonts_ready;
  o["skins"] = a.skins;
  o["bad_entries"] = a.bad_entries;
  o["first_bad"] = static_cast<const char *>(a.first_bad);
}

// Fills the /api/memory "flash.assets" object from one copy of the start check.
void fill_assets_memory(JsonObject o)
{
  const assets::Status a = assets::status();
  o["state"] = asset_image::state_code(a.state);
  o["error"] = asset_image::error_code(a.error);
  o["partition_size"] = a.partition_size;
  o["image_bytes"] = a.image_bytes;
  o["data_bytes"] = a.data_bytes;
  o["entries"] = a.entries;
  o["bad_entries"] = a.bad_entries;
  o["fonts"] = a.fonts_ready;
  o["skins"] = a.skins;
}

// Sum of the entry sizes of the accepted image.
std::uint32_t assets_data_bytes()
{
  return assets::status().data_bytes;
}

// Partition row of /api/memory: the assets partition shows the size of its accepted image.
bool fill_assets_partition(JsonObject o, const char *label)
{
  if (std::strcmp(label, assets::kPartitionLabel) != 0)
  {
    return false;
  }
  o["assets_used"] = assets::status().image_bytes;
  return true;
}

} // namespace web

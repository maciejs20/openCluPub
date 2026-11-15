#pragma once

// Assets partition part of the web API (D-47, docs/api.md).  Internal to web/: api_status.cpp ("assets") and
// api_memory.cpp ("flash.assets", XIP saving, partition row) read the start check of the assets module through
// these functions.  Defined in api_assets_json.cpp, which is built only on a board with the assets feature, so every
// call site sits inside `if constexpr (board::kFeatures.assets)` (rule G3 of docs/architektura.md); without the
// feature the objects are left out.  Called from httpd handlers only.

#include <ArduinoJson.h>

#include <cstdint>

namespace web
{

// The "assets" object of GET /api/status: state, image error, found and expected version, content checksum, hi-res
// fonts and skins in use, bad entries and the first one.
void fill_assets_status(JsonObject o);

// The "flash.assets" object of GET /api/memory: state, image error, partition and image size, entries, fonts and
// skins in use.
void fill_assets_memory(JsonObject o);

// Bytes of fonts and skins the accepted image holds instead of the firmware rodata (0 when the image is not in use).
std::uint32_t assets_data_bytes();

// When `label` is the assets partition: writes "assets_used" (image size) into its row `o` and returns true.
bool fill_assets_partition(JsonObject o, const char *label);

} // namespace web

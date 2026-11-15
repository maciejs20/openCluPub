#pragma once

// Result of the start check of the assets partition (assets.h): the copy the web API shows.  Separate from assets.h
// because it needs the asset_image library, which is built only on a board with the assets feature; include it only
// from code of that feature (src/assets/, src/web/api_assets_json.cpp).
//
// Threads: status() from any task after init() (a copy under the module lock; init() and an upload write it).

#include <cstdint>

#include "asset_image.h"

namespace assets
{

// Result of the start check (copy).
struct Status
{
  asset_image::State state = asset_image::State::NotChecked;
  asset_image::Error error = asset_image::Error::None; // parse() result when state is Invalid
  std::uint16_t version = 0;          // version found in the image (with a magic match)
  std::uint32_t checksum = 0;         // CRC32 of the entry table of the accepted image (content identity), 0 without
  std::uint32_t partition_offset = 0;
  std::uint32_t partition_size = 0;
  std::uint32_t image_bytes = 0;      // size of the accepted image (header, table and data)
  std::uint32_t data_bytes = 0;       // sum of the entry sizes (bytes no longer in the firmware rodata)
  std::uint16_t entries = 0;
  std::uint16_t bad_entries = 0;      // entries with a bad CRC (not used)
  std::uint8_t fonts_ready = 0;       // hi-res font sizes in use (of 3)
  std::uint8_t skins = 0;             // usable "skin/..." entries
  char first_bad[asset_image::kNameBytes] = {}; // name of the first bad or refused entry, empty when none
};

// Result of init().
Status status();

} // namespace assets

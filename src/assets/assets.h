#pragma once

// Asset partition of the panel (decision D-47, 0.1.265): the hi-res OLED fonts and the skin JPEGs are not in the
// firmware rodata (which the high_perf SDK copies to PSRAM, XIP) but in the flash partition "assets", written over
// USB or the web from bin/assets.bin (scripts/build/build_assets.py) and mapped at start with esp_partition_mmap.  The
// mapped data stays in flash and is read through the cache from any task (ui: OLED glyphs, app: JPEG decoder).
//
// init() checks the image (lib/assets/asset_image: magic, version asset_image::kVersion, table, every entry CRC), hands
// the hi-res font bitmaps to smartpanel_oled and keeps the result.  Any failure leaves the panel working: without
// a font size the OLED text is the low-res font upscaled, without a skin the background is its plain colour.  The
// result is on the dashboard (/api/status "assets") and the memory page (/api/memory "flash.assets"); its copy
// (assets::status()) is declared in assets_status.h, which includes the asset_image library, so this header stays
// free of it and compiles on a board without the assets feature (rule G4 of docs/architektura.md).
//
// Upload over the web (POST /api/ota/assets, 0.3.26, assets_update.h): the httpd task rewrites the partition while
// openClu runs.  Every reader of the mapped data is admitted through a reader gate (ReadGuard; read_copy() and
// entry_size() take it themselves): before the first erase the upload clears the hi-res fonts (the OLED falls back
// to the low-res font), closes the gate, waits until no reader is inside and unmaps the partition; only after the
// written image passed the same check as at start is it mapped again, the gate opened and generation() advanced,
// so the screen re-renders the OLED and reloads the skin.  No task reads the mapped region while it is written.
//
// Threads: init() once from setup() before the ui task starts; the other functions from any task afterwards.  The
// result copy is taken under a mutex with a time limit (status()); the mapping and the entry table are read only by
// admitted readers and changed only by the upload while the gate is closed and empty.
// Known limit (Z-188): this SDK does not suspend the cache during flash erase/write (XIP from PSRAM, no
// auto-suspend); a cache miss on the mapped data while another task writes flash may read wrong bytes.  The skin
// JPEG is therefore copied with read_copy() (Z-201); the OLED glyphs are still read through the mapping, which the
// upload of this partition no longer races (gate above), while writes to other partitions (NVS, LittleFS) still
// can.

#include <cstddef>
#include <cstdint>

namespace assets
{

// Label and data subtype of the partition (src/bsp/boards/partitions/16mb_ota_assets.csv).
inline constexpr const char *kPartitionLabel = "assets";
inline constexpr std::uint8_t kPartitionSubtype = 0x40;

// Finds, maps and checks the partition, registers the hi-res fonts; logs the result once.  Setup only.
void init();

// Admission of a reader of the mapped partition (RAII).  Held around every use of mapped data outside this module:
// the OLED render, whose hi-res glyphs are read through the mapping.  The holder proceeds whether admitted or not:
// every holder is counted and the upload waits until none is inside before it unmaps; it clears the hi-res fonts
// before it closes the gate, so a holder that enters later sees no mapped font.
class ReadGuard
{
public:
  // Enters the gate (counted also when refused).
  ReadGuard();
  // Leaves the gate.
  ~ReadGuard();
  ReadGuard(const ReadGuard &) = delete;
  ReadGuard &operator=(const ReadGuard &) = delete;
  // True when the gate was open: the mapping stays valid until this guard ends.
  bool admitted() const { return admitted_; }

private:
  bool admitted_;
};

// Data of the usable entry `name` (e.g. "font/hires1") in the mapped partition; false when the image is not
// usable, the entry is missing or failed its CRC.  Only inside this module while it opens the image (setup or the
// upload, no other reader admitted): the pointer is valid only while the mapping is.
bool find(const char *name, const std::uint8_t *&data, std::size_t &size);

// Size of the usable entry `name` (e.g. "skin/leather") into `size`; false (size 0) when the image is not in use
// (also during an upload), the entry is missing or failed its CRC.  Any task (takes the reader gate).
bool entry_size(const char *name, std::size_t &size);

// Number of times an image was put into use: 1 after an accepted start check, +1 after every accepted upload
// (0 without one).  A change tells the screen to re-render the OLED and to reload the skin.  Any task.
std::uint32_t generation();

// Copies the usable entry `name` of exactly `size` bytes (the size entry_size() gave) into `dest` with
// esp_partition_read - through the flash driver under its lock, not through the cache mapping, so a flash write
// of another task cannot hand wrong bytes (Z-188, Z-201) - and checks the copy against the entry CRC.  false
// (logged) when the entry is not usable, the size differs, the read fails or the CRC does not match.  Any task
// (blocks while another task writes flash; takes the reader gate, false during an upload).
bool read_copy(const char *name, std::uint8_t *dest, std::size_t size);

// State of the start check as the fault model reads it (diag/faults, display.assetsMissing), without the
// asset_image types: accepted, not checked yet, an upload in progress (none of them is a fault).
struct FaultView
{
  bool ok = false;
  bool unchecked = true;
  bool updating = false;
};

// The fault view of one status() copy.  Any task.
FaultView fault_view();

} // namespace assets

#pragma once

// Boot check of the board: compares what the image was built for (the module variant of the board spec) with the
// chip it runs on (chip model, physical flash, flash size of the image header, end of the last partition, PSRAM
// found) and lists every mismatch with its level and, where a variant of the same board fits the chip, that
// variant (the env to build instead).  Pure logic: src/core/board_status.cpp gathers the facts from ESP-IDF once at
// boot and keeps the report; /api/status and /health/ready show it.
//
// Only functions of data: call from any task.

#include "board_types.h"

#include <cstddef>
#include <cstdint>

namespace board_model
{

// Result kinds of check_board(), in the order they are reported.
enum class CheckId : uint8_t
{
  ChipMismatch,            // the chip model differs from the spec's chip
  FlashSmallerThanVariant, // the chip has less flash than the variant: partitions beyond it are not mounted
  FlashLargerThanVariant,  // the chip has more flash than the variant (the rest is unused)
  PartitionBeyondFlash,    // the partition table ends beyond the usable flash
  PsramMissing,            // no PSRAM found on a variant built with it (every variant has PSRAM since 0.3.37)
};

// Severity of a result.
enum class CheckLevel : uint8_t
{
  Info,
  Warn,
  Error,
};

// What the boot code found on the chip.  `flash_header` is the flash size of the image header (the size the flash
// driver allows), `partition_end` the end offset of the last partition, `psram_found` 0 without PSRAM.
struct BootFacts
{
  Chip chip = Chip::Esp32S3;
  uint32_t flash_physical = 0;
  uint32_t flash_header = 0;
  uint32_t partition_end = 0;
  uint32_t psram_found = 0;
};

// One result: kind, level and the variant of the same board that matches the chip (nullptr when none applies).
struct CheckResult
{
  CheckId id = CheckId::ChipMismatch;
  CheckLevel level = CheckLevel::Info;
  const Variant *suggest = nullptr;
};

// Every result kind at most once.
constexpr size_t kMaxCheckResults = 5;

// Results of one check, in CheckId order.
struct CheckReport
{
  CheckResult results[kMaxCheckResults] = {};
  uint8_t count = 0;

  // True when a result has level Error.
  bool has_error() const;
};

// Runs every check of `facts` against `variant` of `spec`; an exact match gives an empty report.
CheckReport check_board(const BoardSpec &spec, const Variant &variant, const BootFacts &facts);

// The variant of `spec` with exactly `flash_bytes` of flash whose PSRAM presence equals `psram_found != 0`;
// nullptr when none.
const Variant *matching_variant(const BoardSpec &spec, uint32_t flash_bytes, uint32_t psram_found);

// Flash the image can use: the smaller of the physical size and the image header size (a 0 is unknown and ignored).
uint32_t usable_flash(const BootFacts &facts);

// True when a partition at `offset` with `size` bytes ends within `usable` bytes of flash.
bool partition_fits(uint32_t offset, uint32_t size, uint32_t usable);

// JSON names: "chip_mismatch", "flash_smaller_than_variant", "flash_larger_than_variant",
// "partition_beyond_flash", "psram_missing"; "?" for a value outside the enum.
const char *check_id_name(CheckId id);
// "info", "warn", "error"; "?" for a value outside the enum.
const char *check_level_name(CheckLevel level);
// Chip name of the marker and the API: "esp32", "esp32s3", "esp32p4"; "?" for a value outside the enum.
constexpr const char *chip_name(Chip chip)
{
  switch (chip)
  {
  case Chip::Esp32:
    return "esp32";
  case Chip::Esp32S3:
    return "esp32s3";
  case Chip::Esp32P4:
    return "esp32p4";
  }
  return "?";
}

// OTA header check: nullptr when the image chip id (esp_image_header_t::chip_id, IDF esp_chip_id_t value) equals the
// chip id of the running build, else the Polish refusal naming the expected chip ("obraz dla innego układu niż
// ESP32-S3"; "niż oczekiwany" for a build chip id this project does not know).
const char *image_chip_refusal(uint16_t image_chip_id, uint16_t build_chip_id);

// Writes the env name "<board id>-<variant id>" into `out`; false (and "" when cap > 0) when it does not fit.
bool format_env(const char *board_id, const char *variant_id, char *out, size_t cap);

} // namespace board_model

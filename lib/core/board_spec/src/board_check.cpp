// Boot check of the board (board_check.h): the comparison of the build variant with the chip facts, the matching
// variant for the suggested env, and the names of the results for the API.  Pure logic, tested natively
// (test/native/core/test_board_check).

#include "board_check.h"

#include <cstdio>

namespace board_model
{

namespace
{

// Appends a result to `report` (the array holds every kind once, so it never overflows).
void add(CheckReport &report, CheckId id, CheckLevel level, const Variant *suggest)
{
  if (report.count < kMaxCheckResults)
  {
    report.results[report.count] = CheckResult{ id, level, suggest };
    ++report.count;
  }
}

// The matching variant of the chip when it differs from `variant`; nullptr otherwise (no point suggesting the
// env that is already running).
const Variant *other_matching(const BoardSpec &spec, const Variant &variant, const BootFacts &facts)
{
  const Variant *match = matching_variant(spec, facts.flash_physical, facts.psram_found);
  return match == &variant ? nullptr : match;
}

} // namespace

// True when a result has level Error.
bool CheckReport::has_error() const
{
  for (uint8_t i = 0; i < count; ++i)
  {
    if (results[i].level == CheckLevel::Error)
    {
      return true;
    }
  }
  return false;
}

// Flash the image can use: the smaller of the two known sizes.
uint32_t usable_flash(const BootFacts &facts)
{
  if (facts.flash_header == 0)
  {
    return facts.flash_physical;
  }
  if (facts.flash_physical == 0)
  {
    return facts.flash_header;
  }
  return facts.flash_physical < facts.flash_header ? facts.flash_physical : facts.flash_header;
}

// True when [offset, offset + size) lies within `usable` bytes; computed in 64 bits so a large offset cannot wrap.
bool partition_fits(uint32_t offset, uint32_t size, uint32_t usable)
{
  return static_cast<uint64_t>(offset) + size <= usable;
}

// The variant with the same flash size and the same PSRAM presence.
const Variant *matching_variant(const BoardSpec &spec, uint32_t flash_bytes, uint32_t psram_found)
{
  for (uint8_t i = 0; i < spec.variant_count; ++i)
  {
    const Variant &v = spec.variants[i];
    if (v.flash_bytes == flash_bytes && (v.psram_bytes != 0) == (psram_found != 0))
    {
      return &v;
    }
  }
  return nullptr;
}

// Every check in CheckId order.  A chip of another family is a different board: no variant of this one is
// suggested.  A flash size of 0 (not read) gives no flash result.
CheckReport check_board(const BoardSpec &spec, const Variant &variant, const BootFacts &facts)
{
  CheckReport report;
  if (facts.chip != spec.chip)
  {
    add(report, CheckId::ChipMismatch, CheckLevel::Error, nullptr);
  }
  const Variant *suggest = facts.chip == spec.chip ? other_matching(spec, variant, facts) : nullptr;
  if (facts.flash_physical != 0 && facts.flash_physical < variant.flash_bytes)
  {
    add(report, CheckId::FlashSmallerThanVariant, CheckLevel::Error, suggest);
  }
  if (facts.flash_physical > variant.flash_bytes)
  {
    add(report, CheckId::FlashLargerThanVariant, CheckLevel::Warn, suggest);
  }
  const uint32_t usable = usable_flash(facts);
  if (usable != 0 && facts.partition_end > usable)
  {
    add(report, CheckId::PartitionBeyondFlash, CheckLevel::Error, suggest);
  }
  // PSRAM is a project requirement: a chip without the PSRAM of its variant cannot run a project (Lua heap, stacks).
  if (variant.psram_bytes != 0 && facts.psram_found == 0)
  {
    add(report, CheckId::PsramMissing, CheckLevel::Error, suggest);
  }
  return report;
}

// JSON name of a result kind.
const char *check_id_name(CheckId id)
{
  switch (id)
  {
  case CheckId::ChipMismatch:
    return "chip_mismatch";
  case CheckId::FlashSmallerThanVariant:
    return "flash_smaller_than_variant";
  case CheckId::FlashLargerThanVariant:
    return "flash_larger_than_variant";
  case CheckId::PartitionBeyondFlash:
    return "partition_beyond_flash";
  case CheckId::PsramMissing:
    return "psram_missing";
  }
  return "?";
}

// JSON name of a level.
const char *check_level_name(CheckLevel level)
{
  switch (level)
  {
  case CheckLevel::Info:
    return "info";
  case CheckLevel::Warn:
    return "warn";
  case CheckLevel::Error:
    return "error";
  }
  return "?";
}

// "<board>-<variant>", the env naming rule of src/bsp/boards/*/board.ini.
bool format_env(const char *board_id, const char *variant_id, char *out, size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  const int n = std::snprintf(out, cap, "%s-%s", board_id, variant_id);
  if (n < 0 || static_cast<size_t>(n) >= cap)
  {
    out[0] = '\0';
    return false;
  }
  return true;
}

// IDF esp_chip_id_t values of the chips this project builds for (fixed by the image format).
constexpr uint16_t kImageChipEsp32 = 0x0000;
constexpr uint16_t kImageChipEsp32S3 = 0x0009;
constexpr uint16_t kImageChipEsp32P4 = 0x0012;

// See board_check.h.  One text per known build chip, so the operator reads the chip the panel expects.
const char *image_chip_refusal(uint16_t image_chip_id, uint16_t build_chip_id)
{
  if (image_chip_id == build_chip_id)
  {
    return nullptr;
  }
  switch (build_chip_id)
  {
  case kImageChipEsp32:
    return "obraz dla innego układu niż ESP32";
  case kImageChipEsp32S3:
    return "obraz dla innego układu niż ESP32-S3";
  case kImageChipEsp32P4:
    return "obraz dla innego układu niż ESP32-P4";
  default:
    return "obraz dla innego układu niż oczekiwany";
  }
}

} // namespace board_model

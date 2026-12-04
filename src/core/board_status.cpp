// Board status (board_status.h): reads the chip facts from ESP-IDF once at boot, runs the boot check of the board
// spec library and keeps the report for the API, /health/ready and the partition mounts.  Written once by init()
// in setup() before any other task reads it; published with a release store of s_ready.

#include "core/board_status.h"

#include <esp_chip_info.h>
#include <esp_err.h>
#include <esp_flash.h>
#include <esp_psram.h>

#include <atomic>

#include "bsp/board.h"
#include "core/log.h"

#ifndef OPENCLU_ENV
#error "OPENCLU_ENV (build env name) is defined by scripts/build/board_features.py"
#endif

namespace board_status
{

namespace
{

constexpr const char *kTag = "board";

// Written by init() only (setup, before the other tasks start), read-only afterwards.
board_model::BootFacts s_facts{};
board_model::CheckReport s_report{};
uint16_t s_chip_rev = 0;
std::atomic<bool> s_ready{false};

// Chip family of an esp_chip_info model; the spec's own chip for a model this firmware does not know (an image
// for one family does not start on another, so this only happens on a newer family of the same line).
board_model::Chip chip_of(esp_chip_model_t model)
{
  switch (model)
  {
  case CHIP_ESP32:
    return board_model::Chip::Esp32;
  case CHIP_ESP32S3:
    return board_model::Chip::Esp32S3;
  case CHIP_ESP32P4:
    return board_model::Chip::Esp32P4;
  default:
    LOGW(kTag, "unknown chip model %d", static_cast<int>(model));
    return board::kSpec.chip;
  }
}

// End offset of the last partition of the table (0 when the table lists none).
uint32_t partition_end()
{
  uint32_t end = 0;
  esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
  while (it != nullptr)
  {
    const esp_partition_t *p = esp_partition_get(it);
    if (p != nullptr && p->address + p->size > end)
    {
      end = p->address + p->size;
    }
    it = esp_partition_next(it);
  }
  esp_partition_iterator_release(it);
  return end;
}

// Reads the flash sizes; a failed call leaves 0 (unknown, no flash result) and is logged.
void read_flash(board_model::BootFacts &f)
{
  esp_err_t err = esp_flash_get_physical_size(nullptr, &f.flash_physical);
  if (err != ESP_OK)
  {
    LOGE(kTag, "flash physical size: %s", esp_err_to_name(err));
    f.flash_physical = 0;
  }
  err = esp_flash_get_size(nullptr, &f.flash_header);
  if (err != ESP_OK)
  {
    LOGE(kTag, "flash header size: %s", esp_err_to_name(err));
    f.flash_header = 0;
  }
}

// Logs one result: errors as errors, warnings as warnings, information as information.
void log_result(const board_model::CheckResult &r)
{
  const char *suggest = r.suggest != nullptr ? r.suggest->id : "-";
  switch (r.level)
  {
  case board_model::CheckLevel::Error:
    LOGE(kTag, "check %s (variant to build: %s)", board_model::check_id_name(r.id), suggest);
    break;
  case board_model::CheckLevel::Warn:
    LOGW(kTag, "check %s (variant to build: %s)", board_model::check_id_name(r.id), suggest);
    break;
  case board_model::CheckLevel::Info:
    LOGI(kTag, "check %s (variant to build: %s)", board_model::check_id_name(r.id), suggest);
    break;
  }
}

} // namespace

// Gathers every fact, runs the check and logs the facts and each result once.
void init()
{
  if (s_ready.load(std::memory_order_acquire))
  {
    return;
  }
  esp_chip_info_t info{};
  esp_chip_info(&info);
  s_facts.chip = chip_of(info.model);
  s_chip_rev = info.revision;
  read_flash(s_facts);
  s_facts.partition_end = partition_end();
  // The SDK is built with CONFIG_SPIRAM=y for every chip (0.2.47, 8b49aa08): on a module without PSRAM psramInit()
  // fails, yet esp_psram_get_size() still reports the size of the failed probe (2 MB was seen on a stock
  // ESP32-WROOM-32 module).  Only an initialized PSRAM counts as found, as in the self-test.
  s_facts.psram_found = esp_psram_is_initialized() ? static_cast<uint32_t>(esp_psram_get_size()) : 0u;
  s_report = board_model::check_board(board::kSpec, board::kVariant, s_facts);
  LOGI(kTag, "%s %s (%s): chip %s rev %u, flash %lu B (header %lu B), partitions end %lu B, PSRAM %lu B",
       board::kSpec.id, board::kVariant.id, OPENCLU_ENV, board_model::chip_name(s_facts.chip),
       static_cast<unsigned>(s_chip_rev), static_cast<unsigned long>(s_facts.flash_physical),
       static_cast<unsigned long>(s_facts.flash_header), static_cast<unsigned long>(s_facts.partition_end),
       static_cast<unsigned long>(s_facts.psram_found));
  for (uint8_t i = 0; i < s_report.count; ++i)
  {
    log_result(s_report.results[i]);
  }
  s_ready.store(true, std::memory_order_release);
}

// The report of init().
const board_model::CheckReport &report()
{
  static const board_model::CheckReport kEmpty{};
  return s_ready.load(std::memory_order_acquire) ? s_report : kEmpty;
}

// The facts of init().
const board_model::BootFacts &facts()
{
  static const board_model::BootFacts kEmpty{};
  return s_ready.load(std::memory_order_acquire) ? s_facts : kEmpty;
}

// Chip revision of init().
uint16_t chip_rev()
{
  return s_ready.load(std::memory_order_acquire) ? s_chip_rev : 0;
}

// Env name of the build.
const char *env()
{
  return OPENCLU_ENV;
}

// A partition fits when it ends within the usable flash; before init() the facts are unknown and nothing is refused.
bool partition_usable(const esp_partition_t *part)
{
  if (part == nullptr)
  {
    return false;
  }
  const uint32_t usable = board_model::usable_flash(facts());
  return usable == 0 || board_model::partition_fits(part->address, part->size, usable);
}

} // namespace board_status

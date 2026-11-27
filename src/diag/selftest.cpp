// Self-test of openClu: quick hardware and system checks for the web page and the Diagnostyka tab.  The screen
// checks (CH422G, GT911, LCD, LCD PSRAM load) are in selftest_screen.cpp, built only on a board with a display.
// Which optional checks run follows the board features and network interfaces at compile time (selftest_plan, Z-750).

#include "diag/selftest.h"

#include <Arduino.h>
#include <esp_flash.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_psram.h>
#include <esp_timer.h>
#include <nvs.h>
#include <sdkconfig.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "boot_mark.h"
#include "selftest_plan.h"

#include "app/app_config.h"
#include "bsp/board.h"
#include "bsp/bsp.h"
#include "bsp/i2c_bus.h"
#include "core/heap_timing.h"
#include "core/log.h"
#include "core/psram.h"
#include "diag/selftest_screen.h"
#include "net/net.h"

namespace diag
{

namespace internal
{

// Appends a check with a formatted detail to `r` and raises the overall result; ignored when the report is full.
void add(Report &r, const char *name, Result res, const char *fmt, ...)
{
  if (r.count >= kMaxChecks)
  {
    return;
  }
  Check &c = r.checks[r.count++];
  c.name = name;
  c.result = res;
  va_list args;
  va_start(args, fmt);
  vsnprintf(c.detail, sizeof(c.detail), fmt, args);
  va_end(args);
  if (res > r.overall)
  {
    r.overall = res;
  }
}

} // namespace internal

namespace
{

using internal::add;
using internal::check_display;
using internal::check_expander_touch;
using internal::check_lcd_copy;

constexpr const char *kTag = "selftest";
#if defined(CONFIG_ESP32S3_DATA_CACHE_SIZE)
static_assert(cfg::kSelftestPsramBytes >= 2u * CONFIG_ESP32S3_DATA_CACHE_SIZE,
              "the PSRAM self-test block must exceed the data cache so the read-back reaches the chip");
#endif
// Flash size of the built variant.
constexpr size_t kExpectedFlash = board::kVariant.flash_bytes;
// Size of the PSRAM chip of the variant (0: none).  The PSRAM heap is smaller: the "high_perf" SDK maps code and
// rodata into PSRAM (XIP); 6 336 KB are left on 0.1.70 (Z-04).
constexpr size_t kExpectedPsram = board::kVariant.psram_bytes;
// Optional checks of this board (lib/diag/diag_selftest_plan): every item maps to a feature the board has.
constexpr selftest_plan::Plan kPlan =
    selftest_plan::plan(board::kFeatures, kExpectedPsram, board::kSpec.netifs, board::kSpec.netif_count);
static_assert(static_cast<uint8_t>(selftest_plan::Verdict::Fail) == static_cast<uint8_t>(Result::Fail) &&
                  static_cast<uint8_t>(selftest_plan::Verdict::Warn) == static_cast<uint8_t>(Result::Warn),
              "selftest: Verdict and Result must share their values");

// Checks PSRAM size and a write/read pattern on a test block.
void check_psram(Report &r)
{
  const size_t chip = esp_psram_is_initialized() ? esp_psram_get_size() : 0;
  const size_t heap = psram::sizes().total;
  if (chip < kExpectedPsram)
  {
    add(r, "psram", Result::Fail, "układ %u KB (oczekiwano %u KB)", static_cast<unsigned>(chip / 1024),
        static_cast<unsigned>(kExpectedPsram / 1024));
    return;
  }
  // zapis/odczyt wzorca zależnego od adresu – wykrywa zwarcia linii adresowych
  uint32_t *p = static_cast<uint32_t *>(psram::try_allocate(cfg::kSelftestPsramBytes));
  if (p == nullptr)
  {
    add(r, "psram", Result::Fail, "brak bloku %u KB", static_cast<unsigned>(cfg::kSelftestPsramBytes / 1024));
    return;
  }
  const size_t words = cfg::kSelftestPsramBytes / sizeof(uint32_t);
  for (size_t i = 0; i < words; ++i)
  {
    p[i] = static_cast<uint32_t>(i * 2654435761u) ^ 0xA5A5A5A5u;
  }
  size_t errors = 0;
  for (size_t i = 0; i < words; ++i)
  {
    if (p[i] != (static_cast<uint32_t>(i * 2654435761u) ^ 0xA5A5A5A5u))
    {
      ++errors;
    }
  }
  heap_caps_free(p);
  add(r, "psram", errors == 0 ? Result::Pass : Result::Fail, "%u KB, sterta %u KB, test %u KB: %u błędów",
      static_cast<unsigned>(chip / 1024), static_cast<unsigned>(heap / 1024),
      static_cast<unsigned>(cfg::kSelftestPsramBytes / 1024), static_cast<unsigned>(errors));
}

// Checks the flash size and reads its JEDEC id.
void check_flash(Report &r)
{
  uint32_t size = 0;
  if (esp_flash_get_size(nullptr, &size) != ESP_OK)
  {
    add(r, "flash", Result::Fail, "odczyt rozmiaru nieudany");
    return;
  }
  // JEDEC ID (producent + model) – od modelu zależy sposób włączania trybu HPM flash 120 MHz
  uint32_t jedec = 0;
  if (esp_flash_read_id(nullptr, &jedec) != ESP_OK)
  {
    jedec = 0;
  }
  add(r, "flash", size >= kExpectedFlash ? Result::Pass : Result::Fail, "%lu MB, JEDEC 0x%06lX",
      static_cast<unsigned long>(size / (1024 * 1024)), static_cast<unsigned long>(jedec));
}

// Reports the running and the next OTA partition and the core dump partition.
void check_partitions(Report &r)
{
  const esp_partition_t *running = esp_ota_get_running_partition();
  const esp_partition_t *next = esp_ota_get_next_update_partition(nullptr);
  const esp_partition_t *core =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, nullptr);
  if (running != nullptr && next == nullptr && !board::kVariant.ota)
  {
    // A variant without OTA (factory only, e.g. 4 MB flash) has no second slot by design.
    add(r, "partycje", core != nullptr ? Result::Pass : Result::Warn, "uruchomiony %s, bez OTA, coredump %s",
        running->label, core != nullptr ? "tak" : "brak");
    return;
  }
  if (running == nullptr || next == nullptr)
  {
    add(r, "partycje", Result::Fail, "brak slotów OTA");
    return;
  }
  add(r, "partycje", core != nullptr ? Result::Pass : Result::Warn, "uruchomiony %s, OTA do %s, coredump %s",
      running->label, next->label, core != nullptr ? "tak" : "brak");

  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(running, &state) == ESP_OK)
  {
    const bool pending = state == ESP_OTA_IMG_PENDING_VERIFY;
    add(r, "rollback", pending ? Result::Warn : Result::Pass, "%s",
        pending ? "firmware czeka na potwierdzenie" : "firmware potwierdzony");
  }
}

// Reports free NVS entries; warns below cfg::kNvsFreeEntriesWarn (Z-870).
void check_nvs(Report &r)
{
  nvs_stats_t st;
  if (nvs_get_stats(nullptr, &st) != ESP_OK)
  {
    add(r, "nvs", Result::Fail, "brak statystyk NVS");
    return;
  }
  const bool low = boot_mark::nvs_low(st.free_entries, cfg::kNvsFreeEntriesWarn);
  add(r, "nvs", low ? Result::Warn : Result::Pass, "wolne %u z %u wpisów", static_cast<unsigned>(st.free_entries),
      static_cast<unsigned>(st.total_entries));
}

// Reports free internal RAM, its minimum and the largest block; warns when low.
void check_memory(Report &r)
{
  const size_t free_b = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  const size_t min_b = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  // Timed walk of the internal heap (heap_timing.h).
  static heap_timing::Site s_site{"selftest largest"};
  const size_t largest = heap_timing::largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, s_site);
  const bool low = free_b < cfg::kHeapMinFreeInternal || largest < cfg::kHeapMinBlockInternal;
  add(r, "ram", low ? Result::Warn : Result::Pass, "wolne %u KB, min %u KB, blok %u KB",
      static_cast<unsigned>(free_b / 1024), static_cast<unsigned>(min_b / 1024), static_cast<unsigned>(largest / 1024));
}

// Checks the board I2C bus: with a display the CH422G and GT911 probes first (selftest_screen.cpp; a GT911 that
// did not start ends the check), then the bus error count.  Nothing on a board without a board I2C bus.
void check_i2c(Report &r)
{
  const bsp::Status b = bsp::status();
  if (!b.has_i2c)
  {
    return;
  }
  if (!b.i2c)
  {
    add(r, "i2c", Result::Fail, "magistrala nie wystartowała");
    return;
  }
  if constexpr (board::kFeatures.display)
  {
    if (!check_expander_touch(r))
    {
      return;
    }
  }
  const uint32_t errors = i2c_bus::error_count();
  add(r, "i2c", errors == 0 ? Result::Pass : Result::Warn, "błędy od startu: %lu",
      static_cast<unsigned long>(errors));
}

// Reports the Wi-Fi mode (only on a board with Wi-Fi, kPlan.wifi).
void check_wifi(Report &r, const net::Status &n)
{
  switch (n.mode)
  {
  case net::Mode::Sta:
    add(r, "wifi", n.rssi > -75 ? Result::Pass : Result::Warn, "%s, %s, %d dBm", n.ssid, n.ip, n.rssi);
    break;
  case net::Mode::Eth:
    // The Ethernet uplink runs (0.5.9 mode): Wi-Fi is not used by design, the ethernet item reports the link.
    add(r, "wifi", Result::Pass, "%s", "nieużywane (łącze Ethernet)");
    break;
  case net::Mode::Ap:
    add(r, "wifi", Result::Warn, "tryb AP '%s' (%s)", n.ssid, n.ip);
    break;
  case net::Mode::Connecting:
    add(r, "wifi", Result::Warn, "łączenie z '%s'", n.ssid);
    break;
  case net::Mode::Off:
    add(r, "wifi", Result::Warn, "wyłączone");
    break;
  }
}

// Reports the Ethernet link (state, address, speed and duplex, link losses, PHY state of the last register read;
// only on a board with Ethernet, kPlan.ethernet).  The verdict and text come from selftest_plan::ethernet_check().
void check_ethernet(Report &r, const net::Status &n)
{
  const net::LinkStatus *eth = nullptr;
  for (const net::LinkStatus &l : n.links)
  {
    if (l.link == net::Link::Eth)
    {
      eth = &l;
    }
  }
  if (eth == nullptr)
  {
    add(r, "ethernet", n.read ? Result::Fail : Result::Warn, "%s",
        n.read ? "brak interfejsu Ethernet" : "stan sieci niedostępny");
    return;
  }
  uint16_t regs[net::kPhyRegCount] = {};
  const bool phy_read = net::phy_registers(regs);
  static_assert(net::kPhyRegCount == net_phy::kRegCount, "selftest: PHY register counts differ");
  const selftest_plan::EthInput in{eth->state,      eth->fault,       eth->has_ip,
                                   eth->ip,         eth->speed_mbps,  eth->full_duplex,
                                   eth->link_downs, phy_read,
                                   phy_read ? net_phy::link_hint(regs) : net_phy::LinkHint::Up};
  char detail[sizeof(Check::detail)];
  const selftest_plan::Verdict v = selftest_plan::ethernet_check(in, detail, sizeof(detail));
  add(r, "ethernet", static_cast<Result>(v), "%s", detail);
}

// Reports the network checks of the board and whether the clock is synced.
void check_network(Report &r)
{
  const net::Status n = net::status();
  if constexpr (kPlan.wifi)
  {
    check_wifi(r, n);
  }
  if constexpr (kPlan.ethernet)
  {
    check_ethernet(r, n);
  }
  // The source names the last setter of the clock in Polish (time.source of /api/status, Z-783).
  if (n.time_synced)
  {
    add(r, "czas", Result::Pass, "zsynchronizowany (źródło: %s)", core_clock::time_source_label(n.time_source));
  }
  else
  {
    add(r, "czas", Result::Warn, "%s", "brak synchronizacji");
  }
}

} // namespace

// API name of a check result ("pass", "warn", "fail").
const char *result_name(Result r)
{
  switch (r)
  {
  case Result::Pass:
    return "pass";
  case Result::Warn:
    return "warn";
  case Result::Fail:
    return "fail";
  }
  return "?";
}

// Runs every check into `out` and logs the summary (any task, not from an ISR).
void run(Report &out)
{
  out = Report{};
  const uint32_t start = millis();
  if constexpr (kPlan.psram)
  {
    check_psram(out);
  }
  check_flash(out);
  check_partitions(out);
  check_nvs(out);
  check_memory(out);
  check_i2c(out);
  // The screen checks exist only on a board with a display (selftest_screen.cpp, rule G3).
  if constexpr (kPlan.screen)
  {
    check_display(out);
    check_lcd_copy(out);
  }
  check_network(out);
  out.duration_ms = millis() - start;
  LOGI(kTag, "%s: %u checks in %lu ms", result_name(out.overall), static_cast<unsigned>(out.count),
       static_cast<unsigned long>(out.duration_ms));
}

// Writes `report` as JSON (overall, duration_ms, results) into `out`.
void to_json(const Report &report, JsonObject out)
{
  out["overall"] = result_name(report.overall);
  out["duration_ms"] = report.duration_ms;
  JsonArray arr = out["results"].to<JsonArray>();
  for (size_t i = 0; i < report.count; ++i)
  {
    JsonObject o = arr.add<JsonObject>();
    o["name"] = report.checks[i].name;
    o["status"] = result_name(report.checks[i].result);
    o["detail"] = static_cast<const char *>(report.checks[i].detail);
  }
}

} // namespace diag

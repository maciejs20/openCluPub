// PSRAM probe for the KC868-A8: answers "does this module really have PSRAM?" without opening the case.
// The Arduino core probes PSRAM before setup() (psramInit: esp_psram_init + esp_psram_extram_test). This program
// records that result on kRuns boots in a row (software restarts; RTC no-init memory keeps the tally), runs its own
// pattern test over the detected PSRAM on each boot, and prints a summary. A real WROVER module answers on every
// boot with the same size; a false detection (lines GPIO16/17 floating or driven by the Ethernet PHY) is not stable.
// After the last boot it starts the Ethernet (LAN8720, address 0, MDC 23, MDIO 18, clock out on GPIO17 – the panel
// values) and prints every link and DHCP event with a time stamp, to tell a link that flaps from a missing lease.
// Single-file diagnostic: Serial output is deliberate here (not panel firmware, CLAUDE.md §5 does not apply).

#include <Arduino.h>
#include <ETH.h>
#include <esp_chip_info.h>
#include <esp_heap_caps.h>
#include <esp_psram.h>
#include <esp_system.h>
#include <soc/efuse_reg.h>

namespace
{

constexpr uint32_t kRuns = 10;              // boots in one probe session
constexpr uint32_t kMagic = 0x50535241;     // "PSRA": marks a valid tally in RTC memory
constexpr uint32_t kPatterns[] = {0x00000000u, 0xFFFFFFFFu, 0xA5A55A5Au, 0x12345678u};

// Tally kept across software restarts (lost on power-off, which starts a new session).
struct Tally
{
  uint32_t magic;
  uint32_t boot;
  uint32_t found;
  uint32_t test_ok;
  uint32_t sizes[kRuns];
};
RTC_NOINIT_ATTR Tally s_tally;

// Writes a pattern mixed with the word address into every word of the block and reads it back.
// Returns the number of mismatching words (0 = block works as memory).
uint32_t pattern_errors(volatile uint32_t *mem, size_t words, uint32_t pattern)
{
  for (size_t i = 0; i < words; ++i)
  {
    mem[i] = pattern ^ static_cast<uint32_t>(i * 2654435761u);
  }
  uint32_t errors = 0;
  for (size_t i = 0; i < words; ++i)
  {
    if (mem[i] != (pattern ^ static_cast<uint32_t>(i * 2654435761u)))
    {
      ++errors;
    }
  }
  return errors;
}

// Own test of the PSRAM heap: the largest free block, every pattern. Returns true when no word failed.
bool own_test()
{
  const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
  if (largest < 1024)
  {
    Serial.printf("  own test: no PSRAM block to test (largest %u B)\n", static_cast<unsigned>(largest));
    return false;
  }
  auto *mem = static_cast<volatile uint32_t *>(heap_caps_malloc(largest, MALLOC_CAP_SPIRAM));
  if (mem == nullptr)
  {
    Serial.println("  own test: allocation failed");
    return false;
  }
  bool ok = true;
  for (const uint32_t p : kPatterns)
  {
    const uint32_t errors = pattern_errors(mem, largest / 4, p);
    Serial.printf("  own test %u B pattern %08lx: %lu bad words\n", static_cast<unsigned>(largest),
                  static_cast<unsigned long>(p), static_cast<unsigned long>(errors));
    ok = ok && errors == 0;
  }
  heap_caps_free(const_cast<uint32_t *>(mem));
  return ok;
}

// Prints the summary of the whole session.
void summary()
{
  Serial.println();
  Serial.println("=== PSRAM PROBE SUMMARY ===");
  for (uint32_t i = 0; i < kRuns; ++i)
  {
    Serial.printf("boot %2lu: PSRAM %lu B\n", static_cast<unsigned long>(i + 1),
                  static_cast<unsigned long>(s_tally.sizes[i]));
  }
  Serial.printf("detected on %lu of %lu boots, own test passed on %lu\n", static_cast<unsigned long>(s_tally.found),
                static_cast<unsigned long>(kRuns), static_cast<unsigned long>(s_tally.test_ok));
  if (s_tally.found == kRuns && s_tally.test_ok == kRuns)
  {
    Serial.println("VERDICT: PSRAM present (module with PSRAM, e.g. WROVER)");
  }
  else if (s_tally.found == 0)
  {
    Serial.println("VERDICT: no PSRAM (module without PSRAM, e.g. WROOM)");
  }
  else
  {
    Serial.println("VERDICT: unstable detection - treat as NO usable PSRAM");
  }
  Serial.println("Power-cycle the board to run a new session. Then flash the panel firmware again.");
}

// Prints one network event with the time since boot (Arduino network event task; printing only).
void on_net_event(arduino_event_id_t event, arduino_event_info_t)
{
  const unsigned long ms = millis();
  switch (event)
  {
  case ARDUINO_EVENT_ETH_START:
    Serial.printf("[%7lu ms] ETH start\n", ms);
    break;
  case ARDUINO_EVENT_ETH_CONNECTED:
    Serial.printf("[%7lu ms] ETH link UP, %u Mb/s, %s duplex\n", ms, static_cast<unsigned>(ETH.linkSpeed()),
                  ETH.fullDuplex() ? "full" : "half");
    break;
  case ARDUINO_EVENT_ETH_DISCONNECTED:
    Serial.printf("[%7lu ms] ETH link DOWN\n", ms);
    break;
  case ARDUINO_EVENT_ETH_GOT_IP:
    Serial.printf("[%7lu ms] ETH got IP %s\n", ms, ETH.localIP().toString().c_str());
    break;
  case ARDUINO_EVENT_ETH_LOST_IP:
    Serial.printf("[%7lu ms] ETH lost IP\n", ms);
    break;
  default:
    break;
  }
}

// Starts the Ethernet with the panel's KC868-A8 values; events arrive in on_net_event().
void start_ethernet()
{
  Serial.println("\n=== ETHERNET TEST (link and DHCP events for as long as the board runs) ===");
  Network.onEvent(on_net_event);
  if (!ETH.begin(ETH_PHY_LAN8720, 0, 23, 18, -1, ETH_CLOCK_GPIO17_OUT))
  {
    Serial.println("ETH.begin failed (PHY not found or clock problem)");
  }
}

} // namespace

// One probe step per boot: chip facts, Arduino's detection, own test, then restart or summary.
void setup()
{
  Serial.begin(115200);
  delay(500);
  if (esp_reset_reason() == ESP_RST_POWERON || s_tally.magic != kMagic || s_tally.boot >= kRuns)
  {
    s_tally = Tally{kMagic, 0, 0, 0, {}};
  }
  esp_chip_info_t info{};
  esp_chip_info(&info);
  const uint32_t pkg = REG_GET_FIELD(EFUSE_BLK0_RDATA3_REG, EFUSE_RD_CHIP_PACKAGE);
  const uint32_t size = esp_psram_is_initialized() ? static_cast<uint32_t>(esp_psram_get_size()) : 0;
  Serial.printf("\n--- boot %lu/%lu: chip rev %u, package %lu, reset reason %d, PSRAM %lu B, psramFound %d\n",
                static_cast<unsigned long>(s_tally.boot + 1), static_cast<unsigned long>(kRuns),
                static_cast<unsigned>(info.revision), static_cast<unsigned long>(pkg),
                static_cast<int>(esp_reset_reason()), static_cast<unsigned long>(size), psramFound() ? 1 : 0);
  s_tally.sizes[s_tally.boot] = size;
  if (size > 0)
  {
    ++s_tally.found;
    if (own_test())
    {
      ++s_tally.test_ok;
    }
  }
  ++s_tally.boot;
  if (s_tally.boot < kRuns)
  {
    Serial.flush();
    esp_restart();
  }
  summary();
  start_ethernet();
}

// Nothing to do after the summary.
void loop()
{
  delay(1000);
}

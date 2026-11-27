// Native test of the LITE board without the fault notifier (kc868_a8 board_spec.h, feature notify, BufferLimits
// notify_*; operator 2026-11-25): builds the worst-case data with the real notifier libraries (lib/notify of
// espPlatform, lib/diag/diag_faults catalogue) and computes the LITE sizes a notifier would need: faults per message
// (the worst generic message plus the retained status message fit the esp-mqtt outbox), the file bound (worst state
// file at most 24 576 B) and the internal RAM bound (peak notifier RAM at most 16 384 B). Asserts that the RAM bound
// is 0 entries, so the board has the feature off and its sizes 0. The figures are printed for the board spec comment.
// Run: bash .claude/skills/openclu-coding/test.sh test_notify_limits
#include <unity.h>

#include <ArduinoJson.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <string_view>
#include <vector>

#include "board_types.h"
#include "fault_catalog.h"
#include "fault_inputs.h"
#include "notify_api.h"
#include "notify_config.h"
#include "notify_policy.h"
#include "notify_service.h"
#include "notify_text.h"
#include "notify_transport.h"
#include "bsp/boards/kc868_a8/board_spec.h"

namespace
{

// Live bytes and blocks taken through operator new (the std::string and std::vector memory of the notifier), with a
// size header of our own so delete knows the size.
std::size_t s_live_bytes = 0;
std::size_t s_live_blocks = 0;

// Heap overhead counted per live block on the device (assumed upper bound of the ESP-IDF heap block header and
// alignment; not measured on the board).
constexpr std::size_t kBlockOverhead = 8;

// Counting allocator of ArduinoJson: live and peak bytes of one JsonDocument.
struct CountingAllocator final : ArduinoJson::Allocator
{
  std::size_t live = 0;
  std::size_t peak = 0;
  std::size_t blocks = 0;

  // Allocates `size` bytes with a size header; tracks the live and peak bytes.
  void *allocate(std::size_t size) override
  {
    auto *raw = static_cast<std::size_t *>(std::malloc(size + sizeof(std::size_t)));
    *raw = size;
    live += size + kBlockOverhead;
    ++blocks;
    peak = std::max(peak, live);
    return raw + 1;
  }
  // Frees a block of allocate().
  void deallocate(void *pointer) override
  {
    if (pointer == nullptr)
    {
      return;
    }
    std::size_t *raw = static_cast<std::size_t *>(pointer) - 1;
    live -= *raw + kBlockOverhead;
    std::free(raw);
  }
  // Grows a block of allocate().
  void *reallocate(void *pointer, std::size_t new_size) override
  {
    void *fresh = allocate(new_size);
    if (pointer != nullptr)
    {
      const std::size_t old = *(static_cast<std::size_t *>(pointer) - 1);
      std::copy_n(static_cast<const char *>(pointer), std::min(old, new_size), static_cast<char *>(fresh));
      deallocate(pointer);
    }
    return fresh;
  }
};

// The LITE board values under test.
constexpr const board_model::BufferLimits &kLite = board_spec::kc868_a8::kSpec.limits.buffers;
constexpr uint8_t kFaultEntries = board_spec::kc868_a8::kSpec.limits.fault_entries;
// The LITE fault catalogue (image catalogue of the board's features, no startupPortal).
constexpr board_model::Features kLiteFeatures = board_spec::kc868_a8::kSpec.features;
constexpr auto kLiteCatalogue = faults::join<kLiteFeatures, false>();

// File bound of the state file (op. 2026-11-25 Q5) and internal RAM budget of the notifier (supervisor 2026-11-25).
constexpr std::size_t kStateFileMax = 24576;
// Faults per message the LITE outbox allows (largest_faults_max(), asserted in test_lite_faults_per_message).
constexpr uint8_t kLiteFaultsMax = 5;
// Delivery queue a LITE notifier would have.
constexpr uint8_t kLiteOutbox = 4;
constexpr std::size_t kRamBudget = 16384;
// Worst values of the data (platform/docs/contract.md §31): prefix 47 characters, name 20, recipient 32, ref 64,
// answer detail 200 (notify::kFieldMax), source 23 (faults::kSourceBytes - 1), segments 5.
constexpr std::size_t kPrefixLen = 47;
constexpr std::size_t kSourceLen = faults::kSourceBytes - 1;
constexpr int64_t kEpochMs = 4102444800000; // 2100-01-01: 13-digit times

// A text of `n` characters `c`.
std::string text_of(std::size_t n, char c = 'x')
{
  return std::string(n, c);
}

// The longest code of the LITE catalogue.
std::string longest_code()
{
  std::size_t best = 0;
  for (const notify::CatalogEntry &entry : kLiteCatalogue)
  {
    best = std::max(best, std::string_view(entry.code).size());
  }
  return text_of(best, 'c');
}

// `n` faults of the worst size: longest code, 40-character text, 23-character source, critical.
std::vector<notify::MsgFault> worst_faults(std::size_t n)
{
  std::vector<notify::MsgFault> list;
  for (std::size_t i = 0; i < n; ++i)
  {
    notify::MsgFault fault;
    fault.code = longest_code();
    fault.source = text_of(kSourceLen, static_cast<char>('a' + i % 26));
    fault.severity = notify::Severity::Critical;
    fault.first_seen_ms = kEpochMs;
    fault.since_ms = kEpochMs;
    fault.text = text_of(notify::kTextMax, 't');
    list.push_back(fault);
  }
  return list;
}

// The worst alert: critical, 32-character recipient, the 5-segment text, every fault of the snapshot.
notify::Message worst_message()
{
  notify::Message message;
  message.severity = notify::Severity::Critical;
  message.recipient = text_of(notify::kRecipientMax, 'r');
  message.text = text_of(notify::budget(notify::kSegmentsMax), 'm');
  message.faults = worst_faults(kFaultEntries);
  message.sent_ms = kEpochMs;
  return message;
}

// Length of an MQTT 3.1.1 remaining-length field.
std::size_t varint_len(std::size_t n)
{
  return n < 128 ? 1 : n < 16384 ? 2 : 3;
}

// Bytes of a QoS 1 PUBLISH packet (fixed header, topic, packet id, payload), as the esp-mqtt outbox stores it.
std::size_t publish_bytes(std::size_t topic, std::size_t payload)
{
  const std::size_t rest = 2 + topic + 2 + payload;
  return 1 + varint_len(rest) + rest;
}

// The worst generic payload listing at most `faults_max` faults.
std::string worst_payload(uint8_t faults_max)
{
  const notify::Message message = worst_message();
  const std::string ref = text_of(notify::kRefMax, 'f');
  const std::string name = text_of(notify::kNameMax, 'n');
  return notify::notify_payload({ ref, name, message, kEpochMs, faults_max });
}

// Outbox bytes of the worst notification (`<prefix>/notify`) plus the retained status message (`<prefix>/status`,
// "offline").
std::size_t outbox_bytes(uint8_t faults_max)
{
  const std::size_t notify = publish_bytes(kPrefixLen + 7, worst_payload(faults_max).size());
  const std::size_t status = publish_bytes(kPrefixLen + 7, 7);
  return notify + status;
}

// Largest F whose worst message fits the outbox limit (0 when none).
uint8_t largest_faults_max()
{
  uint8_t best = 0;
  for (uint8_t f = 1; f <= notify::kFaultsMax; ++f)
  {
    best = outbox_bytes(f) <= kLite.mqtt_outbox_bytes ? f : best;
  }
  return best;
}

// One worst log entry: test-free alert with every fault, ref, a 200-character error, answered.
notify::LogEntry worst_entry(std::size_t i)
{
  const notify::Message message = worst_message();
  notify::LogEntry entry;
  entry.id = std::to_string(kEpochMs) + "-" + std::to_string(i);
  entry.at_ms = kEpochMs;
  entry.severity = "critical";
  entry.recipient = message.recipient;
  entry.text = message.text;
  entry.faults = message.faults;
  entry.outcome = "configError";
  entry.ref = text_of(notify::kRefMax, 'f');
  entry.error = text_of(notify::kFieldMax, 'e');
  entry.answered_ms = kEpochMs;
  return entry;
}

// The worst policy state: one notified and one pending record per snapshot fault, every gather window open.
notify::State worst_state()
{
  notify::State state;
  state.day = "2100-01-01";
  for (const notify::MsgFault &fault : worst_faults(kFaultEntries))
  {
    const std::string key = notify::fault_key(fault.code, fault.source);
    state.notified[key] = { kEpochMs, kEpochMs, kEpochMs, kEpochMs };
    state.pending[key] = { fault.code, fault.source, fault.severity, kEpochMs, kEpochMs };
  }
  state.gather = { kEpochMs, kEpochMs, kEpochMs };
  state.recovery_gather = { kEpochMs, kEpochMs, kEpochMs };
  return state;
}

// A service core of the LITE configuration holding `n` worst log entries (loaded from a state file).
notify::detail::ServiceCore loaded_core(uint16_t n)
{
  const notify::detail::ServiceContext context = { "openclu", kLiteFaultsMax, kLiteOutbox, n, false, nullptr };
  notify::detail::ServiceCore core(context);
  std::vector<notify::LogEntry> log;
  for (uint16_t i = 0; i < n; ++i)
  {
    log.push_back(worst_entry(i));
  }
  JsonDocument file;
  file["version"] = notify::kStoreVersion;
  notify::state_to_json(worst_state(), file["state"].to<JsonObject>());
  notify::log_to_json(log, file["log"].to<JsonArray>());
  file["inFlight"].to<JsonArray>();
  TEST_ASSERT_TRUE(core.load(file.as<JsonVariantConst>()));
  return core;
}

// Bytes of the state file of a core with `n` worst entries (Service::save output, serialized).
std::size_t file_bytes(uint16_t n)
{
  JsonDocument out;
  loaded_core(n).save(out.to<JsonObject>());
  TEST_ASSERT_EQUAL_UINT32(n, out["log"].size());
  return measureJson(out);
}

// Live internal bytes of a log of `n` worst entries as the service keeps it (log_from_json of the file's log).
std::size_t log_memory(uint16_t n)
{
  std::vector<notify::LogEntry> source;
  for (uint16_t i = 0; i < n; ++i)
  {
    source.push_back(worst_entry(i));
  }
  JsonDocument json;
  notify::log_to_json(source, json.to<JsonArray>());
  source.clear();
  source.shrink_to_fit();
  const std::size_t bytes = s_live_bytes;
  const std::size_t blocks = s_live_blocks;
  const std::vector<notify::LogEntry> log = notify::log_from_json(json.as<JsonArrayConst>(), n);
  TEST_ASSERT_EQUAL_UINT32(n, log.size());
  return (s_live_bytes - bytes) + (s_live_blocks - blocks) * kBlockOverhead;
}

// The product's page facts and keys of the status head.
constexpr notify::Keys kKeys = { "notifyEnabled",  "notifyPrefix",     "notifyName", "notifyDailyCap",
                                 "notifySegments", "notifySeverities", "notifyCodes", "notifyAwaitAnswer",
                                 "notifyRecipient", "notifyMqttFormat" };
constexpr notify::Routes kRoutes = { "/api/notify", "/api/notify/catalog", "/api/notify/settings", "/api/notify/test" };

// Worst settings of the status head: longest name, prefix, the one recipient, every selectable code changed.
notify::Settings worst_settings()
{
  notify::Settings settings;
  settings.prefix = text_of(kPrefixLen, 'p');
  settings.name = text_of(notify::kNameMax, 'n');
  settings.recipient = text_of(notify::kRecipientMax, 'r');
  for (notify::SeveritySettings &severity : settings.severities)
  {
    severity.window_count = 1;
  }
  for (const notify::CatalogEntry &entry : kLiteCatalogue)
  {
    settings.codes[entry.code] = { false, notify::Severity::Critical };
  }
  return settings;
}

// Bytes of the published status block (status_json, serialized) of `n` worst entries.
std::size_t status_bytes(uint16_t n)
{
  JsonDocument out;
  loaded_core(n).status_json(worst_settings(), true, true, out.to<JsonObject>(), nullptr);
  return measureJson(out) + 1;
}

// Bytes of the status head (page facts and settings) of one GET copy.
std::size_t head_bytes(uint16_t n)
{
  notify::Config config = { kLiteCatalogue, { { "KRYT", "BLAD", "UWAGA" }, "", "", "", "t" }, 4, false, false, true,
                            n, "openClu", "openclu" };
  return notify::status_head(worst_settings(), notify::page_facts(config, kKeys, kRoutes, false)).size();
}

// Peak bytes of one publish: the JSON document of the payload (its peak, re-parsed with the counting allocator) and
// its std::string.
std::size_t publish_peak()
{
  const std::string payload = worst_payload(kLiteFaultsMax);
  CountingAllocator counter;
  {
    JsonDocument doc(&counter);
    TEST_ASSERT_FALSE(deserializeJson(doc, payload));
  }
  return counter.peak + payload.size() + 1 + kBlockOverhead;
}

// Peak internal RAM of the notifier with `n` entries: the log in memory, the published status block, one publish
// (document and text), one GET copy (head + status block) and one outbox message.
std::size_t ram_peak(uint16_t n)
{
  const std::size_t status = status_bytes(n);
  const std::size_t outbox = publish_bytes(kPrefixLen + 7, worst_payload(kLiteFaultsMax).size());
  return log_memory(n) + status + publish_peak() + (head_bytes(n) + status) + outbox;
}

// Largest N in 1..100 whose `bytes(N)` stays within `limit` (0 when none).
template <typename F> uint16_t largest_n(F bytes, std::size_t limit)
{
  uint16_t best = 0;
  for (uint16_t n = 1; n <= 100 && bytes(n) <= limit; ++n)
  {
    best = n;
  }
  return best;
}

} // namespace

// Counting operator new: a size header before the block.
void *operator new(std::size_t size)
{
  auto *raw = static_cast<std::size_t *>(std::malloc(size + sizeof(std::size_t)));
  if (raw == nullptr)
  {
    std::abort();
  }
  *raw = size;
  s_live_bytes += size;
  ++s_live_blocks;
  return raw + 1;
}
// Counting operator delete of operator new.
void operator delete(void *pointer) noexcept
{
  if (pointer == nullptr)
  {
    return;
  }
  std::size_t *raw = static_cast<std::size_t *>(pointer) - 1;
  s_live_bytes -= *raw;
  --s_live_blocks;
  std::free(raw);
}
// Sized delete: the same as operator delete.
void operator delete(void *pointer, std::size_t) noexcept
{
  operator delete(pointer);
}

// Nothing to reset: every test builds its own data.
void setUp() {}
// Nothing to clean up.
void tearDown() {}

// Faults per message: the largest F whose worst generic message plus the retained status message fit the outbox is 5.
void test_lite_faults_per_message()
{
  const uint8_t f = largest_faults_max();
  std::printf("LITE F=%u outbox(F)=%zu outbox(F+1)=%zu limit=%u payload(F)=%zu\n", f, outbox_bytes(f),
              outbox_bytes(static_cast<uint8_t>(f + 1)), static_cast<unsigned>(kLite.mqtt_outbox_bytes),
              worst_payload(f).size());
  TEST_ASSERT_EQUAL_UINT8(kLiteFaultsMax, f);
}

// The RAM bound is 0 entries (the file bound 2): the LITE board has no notifier, its sizes are 0.
void test_lite_without_notifier()
{
  const uint16_t n_file = largest_n(file_bytes, kStateFileMax);
  const uint16_t n_ram = largest_n(ram_peak, kRamBudget);
  std::printf("LITE N_file=%u file(1)=%zu file(N_file)=%zu\n", n_file, file_bytes(1), file_bytes(n_file));
  std::printf("LITE N_ram=%u log(1)=%zu status(1)=%zu head=%zu publish=%zu peak(1)=%zu peak(2)=%zu\n", n_ram,
              log_memory(1), status_bytes(1), head_bytes(1), publish_peak(), ram_peak(1), ram_peak(2));
  TEST_ASSERT_EQUAL_UINT16(2, n_file);
  TEST_ASSERT_EQUAL_UINT16(0, n_ram);
  TEST_ASSERT_FALSE(board_spec::kc868_a8::kSpec.features.notify);
  TEST_ASSERT_EQUAL_UINT16(0, kLite.notify_log_entries);
  TEST_ASSERT_EQUAL_UINT8(0, kLite.notify_faults_max);
  TEST_ASSERT_EQUAL_UINT8(0, kLite.notify_outbox);
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_lite_faults_per_message);
  RUN_TEST(test_lite_without_notifier);
  return UNITY_END();
}

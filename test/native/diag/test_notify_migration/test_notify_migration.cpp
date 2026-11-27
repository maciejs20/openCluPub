// Native test of the openClu notifier settings migration (src/notify/notify_product.h kConfig and kKeys with the
// espPlatform notify_api library, 0.47.0): a settings file written by openClu 1.24.0 (four windows per severity,
// a recipient per severity) loads with the first window of each severity and the first set recipient (critical,
// error, warning), every other setting kept, and saves in the new form.
// Run: bash .claude/skills/openclu-coding/test.sh test_notify_migration
#define OPENCLU_BOARD waveshare_s3_rs485can
#define OPENCLU_VARIANT n16r8
#include <unity.h>

#include <ArduinoJson.h>

#include <fstream>
#include <sstream>
#include <string>

#include "notify/notify_product.h"

namespace
{

// The product's API as a public build runs it (no zteBridge format) and as a private build runs it (espPlatform
// 0.51.0 kBuildConfig: kConfig with kZteFormat, Z-983).
using ProductApi = notify::Api<notify::kConfig>;
constexpr notify::Config kPrivateConfig = notify::with_zte(notify::kConfig, &notify::kZteFormat);
using PrivateApi = notify::Api<kPrivateConfig>;
constexpr const char *kFixture = "test/native/fixtures/notify_settings_1_24.json";

// The whole fixture file as text; empty when it cannot be read.
std::string fixture_text()
{
  std::ifstream in(kFixture);
  std::stringstream text;
  text << in.rdbuf();
  return text.str();
}

// Loads `text` through the product's load_stored into `out`; returns the number of refused keys.
std::size_t load(const std::string &text, notify::Settings &out)
{
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, text) == DeserializationError::Ok);
  out = notify::defaults(notify::kConfig);
  return ProductApi::load_stored(doc.as<JsonObjectConst>(), notify::kKeys, out, nullptr);
}

// Asserts one severity: enabled, its single window and its numbers.
void assert_severity(const notify::SeveritySettings &s, bool enabled, const char *window, uint32_t gather,
                     uint32_t repeat, uint16_t cap)
{
  TEST_ASSERT_EQUAL(enabled, s.enabled);
  TEST_ASSERT_EQUAL_UINT8(1, s.window_count);
  TEST_ASSERT_EQUAL_STRING(window, notify::window_text(s.windows[0]).c_str());
  TEST_ASSERT_EQUAL_UINT32(gather, s.gather_s);
  TEST_ASSERT_EQUAL_UINT32(repeat, s.repeat_s);
  TEST_ASSERT_EQUAL_UINT16(cap, s.daily_cap);
}

// Asserts every setting of the migrated fixture.
void assert_migrated(const notify::Settings &s)
{
  TEST_ASSERT_TRUE(s.enabled);
  TEST_ASSERT_EQUAL_STRING("openclu-dom", s.prefix.c_str());
  TEST_ASSERT_EQUAL_STRING("Salon", s.name.c_str());
  TEST_ASSERT_EQUAL_UINT16(9, s.daily_cap);
  TEST_ASSERT_EQUAL_UINT8(2, s.segments);
  TEST_ASSERT_EQUAL_STRING("ops", s.recipient.c_str());
  assert_severity(s.severities[0], true, "00:00-06:00", 30, 3600, 8);
  assert_severity(s.severities[1], true, "07:00-12:00", 300, 28800, 5);
  assert_severity(s.severities[2], false, "08:00-20:00", 900, 0, 3);
  TEST_ASSERT_EQUAL_UINT32(2, s.codes.size());
  TEST_ASSERT_FALSE(s.codes.at("sys.safeMode").enabled);
  TEST_ASSERT_EQUAL(notify::Severity::Error, s.codes.at("sys.safeMode").severity);
  TEST_ASSERT_TRUE(s.codes.at("sys.nvsLow").enabled);
  TEST_ASSERT_EQUAL(notify::Severity::Critical, s.codes.at("sys.nvsLow").severity);
  TEST_ASSERT_TRUE(s.await_answer);
}

} // namespace

// No shared state to reset.
void setUp() {}
// No resources to release.
void tearDown() {}

// A 1.24.0 file loads with first windows, the first set recipient (error) and every other setting, nothing refused.
void test_load_1_24_file()
{
  notify::Settings loaded;
  TEST_ASSERT_EQUAL_UINT32(0, load(fixture_text(), loaded));
  assert_migrated(loaded);
}

// The migrated settings save without windows lists or severity recipients and load back equal.
void test_migrated_round_trip()
{
  notify::Settings loaded;
  load(fixture_text(), loaded);
  JsonDocument out;
  ProductApi::to_json(loaded, notify::kKeys, out.to<JsonObject>());
  std::string saved;
  serializeJson(out, saved);
  TEST_ASSERT_TRUE(saved.find("\"windows\"") == std::string::npos);
  for (const char *sev : { "critical", "error", "warning" })
  {
    TEST_ASSERT_TRUE(out["notifySeverities"][sev]["recipient"].isUnbound());
  }
  TEST_ASSERT_EQUAL_STRING("ops", out["notifyRecipient"].as<const char *>());
  TEST_ASSERT_TRUE(loaded.contract == notify::Contract::Generic);
  TEST_ASSERT_TRUE(out["notifyMqttFormat"].isUnbound());
  notify::Settings again;
  TEST_ASSERT_EQUAL_UINT32(0, load(saved, again));
  assert_migrated(again);
}

// A private build writes the migrated settings with the format `generic` (the product default); a public build
// reads a file with `zte` stored by a private build as generic and reports the key once (Z-983).
void test_format_private_and_public()
{
  notify::Settings loaded;
  load(fixture_text(), loaded);
  JsonDocument out;
  PrivateApi::to_json(loaded, notify::kKeys, out.to<JsonObject>());
  TEST_ASSERT_EQUAL_STRING("generic", out["notifyMqttFormat"].as<const char *>());
  out["notifyMqttFormat"] = "zte";
  std::string stored;
  serializeJson(out, stored);
  notify::Settings as_private;
  TEST_ASSERT_EQUAL_UINT32(0, PrivateApi::load_stored(out.as<JsonObjectConst>(), notify::kKeys,
                                                      as_private, nullptr));
  TEST_ASSERT_TRUE(as_private.contract == notify::Contract::ZteOrder);
  notify::Settings as_public;
  TEST_ASSERT_EQUAL_UINT32(1, load(stored, as_public));
  TEST_ASSERT_TRUE(as_public.contract == notify::Contract::Generic);
  TEST_ASSERT_EQUAL_STRING("ops", as_public.recipient.c_str());
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_load_1_24_file);
  RUN_TEST(test_migrated_round_trip);
  RUN_TEST(test_format_private_and_public);
  return UNITY_END();
}

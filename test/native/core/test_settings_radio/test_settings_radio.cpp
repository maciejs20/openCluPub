// Tests of the radio fields of the settings model (lib/core/settings_model settings_radio.cpp, settings_diff.cpp):
// wifi_roaming and light_sleep defaults, type check, JSON output, save -> load from scratch, the field groups that
// leave them out (boards without Wi-Fi, boards with Ethernet) and their change group kChangedRadio.
// Run: bash .claude/skills/openclu-coding/test.sh test_settings_radio

#include <unity.h>

#include <ArduinoJson.h>

#include "settings_diff.h"
#include "settings_model.h"

using settings::Error;
using settings::Settings;

namespace
{

const settings::Seed kSeed{"panel", "dom", "haslo-wifi-123", 0, "pool.ntp.org"};

// Field set of a board without Wi-Fi: neither radio field.
constexpr settings::FieldSet kNoWifi{.wifi_roaming = false, .light_sleep = false};
// Field set of a board with Wi-Fi and Ethernet: roaming only.
constexpr settings::FieldSet kWifiEth{.wifi_roaming = true, .light_sleep = false};

// Default settings of the tests.
Settings defaults()
{
  return settings::make_defaults(kSeed);
}

// Parses `json` into `doc`; fails the test on a parse error.
JsonObjectConst parse(JsonDocument &doc, const char *json)
{
  TEST_ASSERT_TRUE_MESSAGE(deserializeJson(doc, json) == DeserializationError::Ok, json);
  return doc.as<JsonObjectConst>();
}

} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// Factory values: both off; they validate.
void test_defaults_off()
{
  const Settings d = defaults();
  TEST_ASSERT_FALSE(d.wifi_roaming);
  TEST_ASSERT_FALSE(d.light_sleep);
  TEST_ASSERT_TRUE(settings::validate(d).ok());
}

// A patch with both true sets both.
void test_apply_true()
{
  JsonDocument doc;
  Settings out = defaults();
  TEST_ASSERT_TRUE(settings::apply_json(defaults(), parse(doc, R"({"wifi_roaming":true,"light_sleep":true})"), out)
                       .ok());
  TEST_ASSERT_TRUE(out.wifi_roaming);
  TEST_ASSERT_TRUE(out.light_sleep);
}

// The web form path reads both fields too.
void test_web_path_reads()
{
  JsonDocument doc;
  Settings out = defaults();
  TEST_ASSERT_TRUE(
      settings::apply_web_json(defaults(), parse(doc, R"({"wifi_roaming":true,"light_sleep":true})"), out).ok());
  TEST_ASSERT_TRUE(out.wifi_roaming);
  TEST_ASSERT_TRUE(out.light_sleep);
}

// A non-boolean wifi_roaming is refused with its field name; the output stays untouched.
void test_roaming_wrong_type()
{
  JsonDocument doc;
  Settings out = defaults();
  const settings::ValidationResult r = settings::apply_json(defaults(), parse(doc, R"({"wifi_roaming":1})"), out);
  TEST_ASSERT_EQUAL(static_cast<int>(Error::FieldTypeMismatch), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("wifi_roaming", r.field);
  TEST_ASSERT_FALSE(out.wifi_roaming);
}

// A non-boolean light_sleep is refused with its field name.
void test_light_sleep_wrong_type()
{
  JsonDocument doc;
  Settings out = defaults();
  const settings::ValidationResult r = settings::apply_json(defaults(), parse(doc, R"({"light_sleep":"tak"})"), out);
  TEST_ASSERT_EQUAL(static_cast<int>(Error::FieldTypeMismatch), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("light_sleep", r.field);
}

// The JSON output carries both fields, with and without secrets.
void test_to_json()
{
  Settings s = defaults();
  s.wifi_roaming = true;
  for (const settings::Secrets secrets : {settings::Secrets::Omit, settings::Secrets::Include})
  {
    JsonDocument doc;
    settings::to_json(s, doc.to<JsonObject>(), secrets);
    TEST_ASSERT_TRUE(doc["wifi_roaming"].is<bool>());
    TEST_ASSERT_TRUE(doc["wifi_roaming"].as<bool>());
    TEST_ASSERT_TRUE(doc["light_sleep"].is<bool>());
    TEST_ASSERT_FALSE(doc["light_sleep"].as<bool>());
  }
}

// Save -> load from scratch keeps both values.
void test_store_round_trip()
{
  Settings s = defaults();
  s.wifi_roaming = true;
  s.light_sleep = true;
  JsonDocument stored;
  settings::to_json(s, stored.to<JsonObject>(), settings::Secrets::Include);
  char text[4096];
  serializeJson(stored, text, sizeof(text));
  JsonDocument back;
  Settings loaded = defaults();
  TEST_ASSERT_TRUE(settings::apply_stored_json(defaults(), parse(back, text), loaded).ok());
  TEST_ASSERT_TRUE(loaded.wifi_roaming);
  TEST_ASSERT_TRUE(loaded.light_sleep);
}

// A stored record of an older firmware without the keys loads with both off.
void test_old_record_defaults()
{
  JsonDocument doc;
  Settings loaded = defaults();
  TEST_ASSERT_TRUE(settings::apply_stored_json(defaults(), parse(doc, R"({"hostname":"panel-2"})"), loaded).ok());
  TEST_ASSERT_FALSE(loaded.wifi_roaming);
  TEST_ASSERT_FALSE(loaded.light_sleep);
}

// Without Wi-Fi neither key is written, and both are ignored (not read, not checked) on input.
void test_no_wifi_group_absent()
{
  JsonDocument out;
  settings::to_json<kNoWifi>(defaults(), out.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_FALSE(out["wifi_roaming"].is<JsonVariantConst>());
  TEST_ASSERT_FALSE(out["light_sleep"].is<JsonVariantConst>());
  JsonDocument doc;
  Settings s = defaults();
  TEST_ASSERT_TRUE(
      settings::apply_json<kNoWifi>(defaults(), parse(doc, R"({"wifi_roaming":1,"light_sleep":true})"), s).ok());
  TEST_ASSERT_FALSE(s.wifi_roaming);
  TEST_ASSERT_FALSE(s.light_sleep);
}

// With Wi-Fi and Ethernet only wifi_roaming exists.
void test_wifi_eth_roaming_only()
{
  JsonDocument out;
  settings::to_json<kWifiEth>(defaults(), out.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_TRUE(out["wifi_roaming"].is<bool>());
  TEST_ASSERT_FALSE(out["light_sleep"].is<JsonVariantConst>());
  JsonDocument doc;
  Settings s = defaults();
  TEST_ASSERT_TRUE(
      settings::apply_json<kWifiEth>(defaults(), parse(doc, R"({"wifi_roaming":true,"light_sleep":true})"), s).ok());
  TEST_ASSERT_TRUE(s.wifi_roaming);
  TEST_ASSERT_FALSE(s.light_sleep);
}

// A change of either field is exactly kChangedRadio; equal settings give 0.
void test_diff_radio()
{
  const Settings a = defaults();
  Settings b = a;
  TEST_ASSERT_EQUAL_UINT32(0u, settings::diff(a, b));
  b.wifi_roaming = true;
  TEST_ASSERT_EQUAL_UINT32(settings::kChangedRadio, settings::diff(a, b));
  b = a;
  b.light_sleep = true;
  TEST_ASSERT_EQUAL_UINT32(settings::kChangedRadio, settings::diff(a, b));
  b.wifi_roaming = true;
  TEST_ASSERT_EQUAL_UINT32(settings::kChangedRadio, settings::diff(a, b));
}

// Unity runner.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_defaults_off);
  RUN_TEST(test_apply_true);
  RUN_TEST(test_web_path_reads);
  RUN_TEST(test_roaming_wrong_type);
  RUN_TEST(test_light_sleep_wrong_type);
  RUN_TEST(test_to_json);
  RUN_TEST(test_store_round_trip);
  RUN_TEST(test_old_record_defaults);
  RUN_TEST(test_no_wifi_group_absent);
  RUN_TEST(test_wifi_eth_roaming_only);
  RUN_TEST(test_diff_radio);
  return UNITY_END();
}

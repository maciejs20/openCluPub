// Tests of the MQTT alarm gateway fields and the MQTT channel group split of the settings model
// (lib/core/settings_model settings_gate_alarm.cpp, settings_mqtt.cpp; docs/gate-alarm/alarm.md 6.4, 7.2): defaults,
// prefix and code boundaries, the secret code (keep, remove, gate_alarm_code_set), the overlap rule, the groups absent
// in other images (G6), the changed-group bit and save -> load from scratch of the stored record.
// Run: bash .claude/skills/openclu-coding/test.sh test_settings_gate_alarm

#include <unity.h>

#include <ArduinoJson.h>

#include <cstring>
#include <string>

#include "settings_diff.h"
#include "settings_model.h"

using settings::Error;
using settings::Settings;

namespace
{

const settings::Seed kSeed{"panel", "dom", "haslo-wifi-123", 0, "pool.ntp.org"};

// Field set of the gatealarm image: CLU without identity, MQTT broker without channels, the gateway group.
constexpr settings::FieldSet kGate{.clu = true,
                                   .mqtt = true,
                                   .tfbus = false,
                                   .portal = false,
                                   .identity = false,
                                   .mqtt_channels = false,
                                   .gate_alarm = true};

// Default settings of the tests.
Settings defaults()
{
  return settings::make_defaults(kSeed);
}

// Parses `json` and applies it on `base` with the gatealarm field set; fails the test on a parse error.
settings::ValidationResult apply_on(const Settings &base, const char *json, Settings &out)
{
  JsonDocument doc;
  TEST_ASSERT_TRUE_MESSAGE(deserializeJson(doc, json) == DeserializationError::Ok, json);
  return settings::apply_json<kGate>(base, doc.as<JsonObjectConst>(), out);
}

// Applies `json` on the defaults with the gatealarm field set.
settings::ValidationResult apply(const char *json, Settings &out)
{
  return apply_on(defaults(), json, out);
}

// Asserts that `json` is refused with `error` on field `field`.
void expect_refused(const char *json, Error error, const char *field)
{
  Settings out = defaults();
  const settings::ValidationResult r = apply(json, out);
  TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(error), static_cast<int>(r.error), json);
  TEST_ASSERT_EQUAL_STRING_MESSAGE(field, r.field, json);
}

// The prefix patch {"gate_alarm_pub_prefix":"<n characters>"}.
std::string prefix_patch(std::size_t n)
{
  return std::string("{\"gate_alarm_pub_prefix\":\"") + std::string(n, 'p') + "\"}";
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

// Factory values: both prefixes empty (not configured), every switch off, no code; they validate.
void test_defaults()
{
  const Settings d = defaults();
  TEST_ASSERT_EQUAL_STRING("", d.gate_alarm_pub_prefix);
  TEST_ASSERT_EQUAL_STRING("", d.gate_alarm_sub_prefix);
  TEST_ASSERT_FALSE(d.gate_alarm_arm);
  TEST_ASSERT_FALSE(d.gate_alarm_disarm);
  TEST_ASSERT_FALSE(d.gate_alarm_outputs);
  TEST_ASSERT_FALSE(d.gate_alarm_scenes);
  TEST_ASSERT_EQUAL_STRING("", d.gate_alarm_code);
  TEST_ASSERT_TRUE(settings::validate<kGate>(d).ok());
}

// Every field is applied; one trailing '/' of a prefix is removed.
void test_apply_fields()
{
  Settings s = defaults();
  TEST_ASSERT_TRUE(apply("{\"gate_alarm_pub_prefix\":\"hub/pub/\",\"gate_alarm_sub_prefix\":\"hub/sub\","
                         "\"gate_alarm_arm\":true,\"gate_alarm_disarm\":true,\"gate_alarm_outputs\":true,"
                         "\"gate_alarm_scenes\":true,\"gate_alarm_code\":\"1234\"}",
                         s)
                       .ok());
  TEST_ASSERT_EQUAL_STRING("hub/pub", s.gate_alarm_pub_prefix);
  TEST_ASSERT_EQUAL_STRING("hub/sub", s.gate_alarm_sub_prefix);
  TEST_ASSERT_TRUE(s.gate_alarm_arm);
  TEST_ASSERT_TRUE(s.gate_alarm_disarm);
  TEST_ASSERT_TRUE(s.gate_alarm_outputs);
  TEST_ASSERT_TRUE(s.gate_alarm_scenes);
  TEST_ASSERT_EQUAL_STRING("1234", s.gate_alarm_code);
}

// Prefix length: 64 characters accepted, 65 refused (FieldTooLong), 64 plus a trailing '/' accepted.
void test_prefix_length()
{
  Settings s = defaults();
  TEST_ASSERT_TRUE(apply(prefix_patch(64).c_str(), s).ok());
  TEST_ASSERT_EQUAL(64, std::strlen(s.gate_alarm_pub_prefix));
  expect_refused(prefix_patch(65).c_str(), Error::FieldTooLong, "gate_alarm_pub_prefix");
  const std::string slash = std::string("{\"gate_alarm_pub_prefix\":\"") + std::string(64, 'p') + "/\"}";
  TEST_ASSERT_TRUE(apply(slash.c_str(), s).ok());
  TEST_ASSERT_EQUAL(64, std::strlen(s.gate_alarm_pub_prefix));
}

// Prefix rule of mqtt_prefix: wildcards, spaces, empty levels and "/" alone refused with the field; wrong type too.
void test_prefix_invalid()
{
  expect_refused("{\"gate_alarm_pub_prefix\":\"a/+/b\"}", Error::GateAlarmPrefixInvalid, "gate_alarm_pub_prefix");
  expect_refused("{\"gate_alarm_sub_prefix\":\"a/#\"}", Error::GateAlarmPrefixInvalid, "gate_alarm_sub_prefix");
  expect_refused("{\"gate_alarm_sub_prefix\":\"a b\"}", Error::GateAlarmPrefixInvalid, "gate_alarm_sub_prefix");
  expect_refused("{\"gate_alarm_pub_prefix\":\"a//b\"}", Error::GateAlarmPrefixInvalid, "gate_alarm_pub_prefix");
  expect_refused("{\"gate_alarm_pub_prefix\":\"/\"}", Error::GateAlarmPrefixInvalid, "gate_alarm_pub_prefix");
  expect_refused("{\"gate_alarm_pub_prefix\":\"a\\u0000b\"}", Error::GateAlarmPrefixInvalid,
                 "gate_alarm_pub_prefix");
  expect_refused("{\"gate_alarm_pub_prefix\":5}", Error::FieldTypeMismatch, "gate_alarm_pub_prefix");
  expect_refused("{\"gate_alarm_arm\":\"yes\"}", Error::FieldTypeMismatch, "gate_alarm_arm");
}

// An empty prefix is allowed (not configured) and clears a stored one.
void test_prefix_empty_allowed()
{
  Settings s = defaults();
  TEST_ASSERT_TRUE(apply("{\"gate_alarm_pub_prefix\":\"hub/pub\"}", s).ok());
  Settings out = s;
  TEST_ASSERT_TRUE(apply_on(s, "{\"gate_alarm_pub_prefix\":\"\"}", out).ok());
  TEST_ASSERT_EQUAL_STRING("", out.gate_alarm_pub_prefix);
}

// Code: "0" and "99999" accepted; "123456" (6 digits), "12a" and a longer text refused with the field.
void test_code_boundaries()
{
  Settings s = defaults();
  TEST_ASSERT_TRUE(apply("{\"gate_alarm_code\":\"0\"}", s).ok());
  TEST_ASSERT_EQUAL_STRING("0", s.gate_alarm_code);
  TEST_ASSERT_TRUE(apply("{\"gate_alarm_code\":\"99999\"}", s).ok());
  TEST_ASSERT_EQUAL_STRING("99999", s.gate_alarm_code);
  expect_refused("{\"gate_alarm_code\":\"123456\"}", Error::GateAlarmCodeInvalid, "gate_alarm_code");
  expect_refused("{\"gate_alarm_code\":\"12a\"}", Error::GateAlarmCodeInvalid, "gate_alarm_code");
  expect_refused("{\"gate_alarm_code\":\"1234567890\"}", Error::GateAlarmCodeInvalid, "gate_alarm_code");
  expect_refused("{\"gate_alarm_code\":12}", Error::FieldTypeMismatch, "gate_alarm_code");
}

// Code secret: "" keeps the stored code, "-" removes it.
void test_code_keep_and_remove()
{
  Settings s = defaults();
  TEST_ASSERT_TRUE(apply("{\"gate_alarm_code\":\"4321\"}", s).ok());
  Settings kept = s;
  TEST_ASSERT_TRUE(apply_on(s, "{\"gate_alarm_code\":\"\"}", kept).ok());
  TEST_ASSERT_EQUAL_STRING("4321", kept.gate_alarm_code);
  Settings removed = s;
  TEST_ASSERT_TRUE(apply_on(s, "{\"gate_alarm_code\":\"-\"}", removed).ok());
  TEST_ASSERT_EQUAL_STRING("", removed.gate_alarm_code);
}

// The JSON output: every gateway key; the code never with Secrets::Omit (only gate_alarm_code_set), itself with
// Secrets::Include.
void test_to_json_secret()
{
  Settings s = defaults();
  TEST_ASSERT_TRUE(apply("{\"gate_alarm_pub_prefix\":\"hub/pub\",\"gate_alarm_code\":\"777\"}", s).ok());
  JsonDocument omit;
  settings::to_json<kGate>(s, omit.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_FALSE(omit["gate_alarm_code"].is<JsonVariantConst>());
  TEST_ASSERT_TRUE(omit["gate_alarm_code_set"].as<bool>());
  TEST_ASSERT_EQUAL_STRING("hub/pub", omit["gate_alarm_pub_prefix"].as<const char *>());
  TEST_ASSERT_EQUAL_STRING("", omit["gate_alarm_sub_prefix"].as<const char *>());
  for (const char *key : {"gate_alarm_arm", "gate_alarm_disarm", "gate_alarm_outputs", "gate_alarm_scenes"})
  {
    TEST_ASSERT_TRUE_MESSAGE(omit[key].is<bool>(), key);
    TEST_ASSERT_FALSE_MESSAGE(omit[key].as<bool>(), key);
  }
  std::string text;
  serializeJson(omit, text);
  TEST_ASSERT_EQUAL(std::string::npos, text.find("777"));
  JsonDocument incl;
  settings::to_json<kGate>(s, incl.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_EQUAL_STRING("777", incl["gate_alarm_code"].as<const char *>());
  TEST_ASSERT_FALSE(incl["gate_alarm_code_set"].is<JsonVariantConst>());
  Settings none = defaults();
  JsonDocument empty;
  settings::to_json<kGate>(none, empty.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_FALSE(empty["gate_alarm_code_set"].as<bool>());
}

// Overlap of <P> and <S>: equal or a topic-level prefix refused on gate_alarm_sub_prefix; "a/b" vs "a/bc" accepted.
void test_overlap_pub_sub()
{
  expect_refused("{\"gate_alarm_pub_prefix\":\"hub\",\"gate_alarm_sub_prefix\":\"hub\"}",
                 Error::GateAlarmPrefixOverlap, "gate_alarm_sub_prefix");
  expect_refused("{\"gate_alarm_pub_prefix\":\"hub\",\"gate_alarm_sub_prefix\":\"hub/sub\"}",
                 Error::GateAlarmPrefixOverlap, "gate_alarm_sub_prefix");
  expect_refused("{\"gate_alarm_pub_prefix\":\"hub/pub\",\"gate_alarm_sub_prefix\":\"hub\"}",
                 Error::GateAlarmPrefixOverlap, "gate_alarm_sub_prefix");
  Settings s = defaults();
  TEST_ASSERT_TRUE(apply("{\"gate_alarm_pub_prefix\":\"a/b\",\"gate_alarm_sub_prefix\":\"a/bc\"}", s).ok());
}

// Overlap with the effective mqtt_prefix: the configured one, and "/cluBridge/<hostname>" when it is empty.
void test_overlap_mqtt_prefix()
{
  expect_refused("{\"mqtt_prefix\":\"home\",\"gate_alarm_pub_prefix\":\"home/hub\"}", Error::GateAlarmPrefixOverlap,
                 "gate_alarm_pub_prefix");
  expect_refused("{\"mqtt_prefix\":\"home/x\",\"gate_alarm_sub_prefix\":\"home\"}", Error::GateAlarmPrefixOverlap,
                 "gate_alarm_sub_prefix");
  expect_refused("{\"gate_alarm_pub_prefix\":\"/cluBridge\"}", Error::GateAlarmPrefixOverlap,
                 "gate_alarm_pub_prefix");
  expect_refused("{\"gate_alarm_sub_prefix\":\"/cluBridge/panel/hub\"}", Error::GateAlarmPrefixOverlap,
                 "gate_alarm_sub_prefix");
  Settings s = defaults();
  TEST_ASSERT_TRUE(apply("{\"gate_alarm_pub_prefix\":\"/cluBridge/panel2\"}", s).ok());
}

// Save -> load from scratch of the stored record keeps every gateway field, the code included.
void test_store_round_trip()
{
  Settings s = defaults();
  TEST_ASSERT_TRUE(apply("{\"gate_alarm_pub_prefix\":\"hub/pub\",\"gate_alarm_sub_prefix\":\"hub/sub\","
                         "\"gate_alarm_arm\":true,\"gate_alarm_outputs\":true,\"gate_alarm_scenes\":true,"
                         "\"gate_alarm_code\":\"55555\"}",
                         s)
                       .ok());
  JsonDocument stored;
  settings::to_json<kGate>(s, stored.to<JsonObject>(), settings::Secrets::Include);
  std::string text;
  serializeJson(stored, text);
  JsonDocument back;
  TEST_ASSERT_TRUE(deserializeJson(back, text) == DeserializationError::Ok);
  Settings loaded = defaults();
  TEST_ASSERT_TRUE(settings::apply_stored_json<kGate>(defaults(), back.as<JsonObjectConst>(), loaded).ok());
  TEST_ASSERT_EQUAL_STRING("hub/pub", loaded.gate_alarm_pub_prefix);
  TEST_ASSERT_EQUAL_STRING("hub/sub", loaded.gate_alarm_sub_prefix);
  TEST_ASSERT_TRUE(loaded.gate_alarm_arm);
  TEST_ASSERT_FALSE(loaded.gate_alarm_disarm);
  TEST_ASSERT_TRUE(loaded.gate_alarm_outputs);
  TEST_ASSERT_TRUE(loaded.gate_alarm_scenes);
  TEST_ASSERT_EQUAL_STRING("55555", loaded.gate_alarm_code);
}

// G6: the full image (kAllFields) neither reads, checks nor writes the gateway keys.
void test_gate_group_absent_in_full_image()
{
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, "{\"gate_alarm_pub_prefix\":\"a/+\",\"gate_alarm_code\":\"x\","
                                        "\"gate_alarm_arm\":true}") == DeserializationError::Ok);
  Settings out = defaults();
  TEST_ASSERT_TRUE(settings::apply_json(defaults(), doc.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_EQUAL_STRING("", out.gate_alarm_pub_prefix);
  TEST_ASSERT_FALSE(out.gate_alarm_arm);
  Settings bad = defaults();
  std::strcpy(bad.gate_alarm_code, "zz");
  TEST_ASSERT_TRUE(settings::validate(bad).ok());
  JsonDocument json;
  settings::to_json(bad, json.to<JsonObject>(), settings::Secrets::Include);
  for (const char *key : {"gate_alarm_pub_prefix", "gate_alarm_sub_prefix", "gate_alarm_arm", "gate_alarm_disarm",
                          "gate_alarm_outputs", "gate_alarm_scenes", "gate_alarm_code", "gate_alarm_code_set"})
  {
    TEST_ASSERT_FALSE_MESSAGE(json[key].is<JsonVariantConst>(), key);
  }
}

// G6: the gatealarm image neither reads, checks nor writes the MQTT channel keys; the broker keys stay.
void test_channel_group_absent_in_gate_image()
{
  Settings s = defaults();
  TEST_ASSERT_TRUE(apply("{\"mqtt_timeout_s\":999999,\"mqtt_mirror_outputs\":true,\"mqtt_temps_enabled\":true,"
                         "\"mqtt_temps_period_s\":1,\"mqtt_keepalive_s\":30}",
                         s)
                       .ok());
  TEST_ASSERT_EQUAL_UINT32(settings::kMqttTimeoutDefaultS, s.mqtt_timeout_s);
  TEST_ASSERT_FALSE(s.mqtt_mirror_outputs);
  TEST_ASSERT_FALSE(s.mqtt_temps_enabled);
  TEST_ASSERT_EQUAL_UINT32(30, s.mqtt_keepalive_s);
  Settings bad = defaults();
  bad.mqtt_temps_period_s = 1;
  TEST_ASSERT_TRUE(settings::validate<kGate>(bad).ok());
  JsonDocument json;
  settings::to_json<kGate>(bad, json.to<JsonObject>(), settings::Secrets::Include);
  for (const char *key :
       {"mqtt_timeout_s", "mqtt_mirror_outputs", "mqtt_mirror_inputs", "mqtt_temps_enabled", "mqtt_temps_period_s"})
  {
    TEST_ASSERT_FALSE_MESSAGE(json[key].is<JsonVariantConst>(), key);
  }
  TEST_ASSERT_TRUE(json["mqtt_url"].is<const char *>());
}

// The full image keeps reading and checking the MQTT channel keys (the split changes no behaviour there).
void test_channel_group_in_full_image()
{
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, "{\"mqtt_timeout_s\":86401}") == DeserializationError::Ok);
  Settings out = defaults();
  const settings::ValidationResult r = settings::apply_json(defaults(), doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_EQUAL(static_cast<int>(Error::MqttTimeoutOutOfRange), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("mqtt_timeout_s", r.field);
}

// Every gateway field raises kChangedGateAlarm and nothing else.
void test_diff_bit()
{
  const Settings a = defaults();
  Settings b = a;
  TEST_ASSERT_EQUAL_UINT32(0, settings::diff(a, b));
  std::strcpy(b.gate_alarm_pub_prefix, "x");
  TEST_ASSERT_EQUAL_UINT32(settings::kChangedGateAlarm, settings::diff(a, b));
  b = a;
  std::strcpy(b.gate_alarm_sub_prefix, "y");
  TEST_ASSERT_EQUAL_UINT32(settings::kChangedGateAlarm, settings::diff(a, b));
  for (bool Settings::*f : {&Settings::gate_alarm_arm, &Settings::gate_alarm_disarm, &Settings::gate_alarm_outputs,
                            &Settings::gate_alarm_scenes})
  {
    b = a;
    b.*f = true;
    TEST_ASSERT_EQUAL_UINT32(settings::kChangedGateAlarm, settings::diff(a, b));
  }
  b = a;
  std::strcpy(b.gate_alarm_code, "1");
  TEST_ASSERT_EQUAL_UINT32(settings::kChangedGateAlarm, settings::diff(a, b));
}

// Polish messages of the three new errors.
void test_error_messages()
{
  TEST_ASSERT_EQUAL_STRING(
      "prefiks bramki alarmowej: do 64 znaków ASCII bez spacji, '+', '#' i pustych poziomów, albo puste",
      settings::error_message(Error::GateAlarmPrefixInvalid));
  TEST_ASSERT_EQUAL_STRING(
      "prefiksy bramki alarmowej i prefiks MQTT nie mogą się pokrywać (żaden nie może zaczynać drugiego)",
      settings::error_message(Error::GateAlarmPrefixOverlap));
  TEST_ASSERT_EQUAL_STRING("kod bramki alarmowej: 1-5 cyfr", settings::error_message(Error::GateAlarmCodeInvalid));
}

// Unity runner.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_defaults);
  RUN_TEST(test_apply_fields);
  RUN_TEST(test_prefix_length);
  RUN_TEST(test_prefix_invalid);
  RUN_TEST(test_prefix_empty_allowed);
  RUN_TEST(test_code_boundaries);
  RUN_TEST(test_code_keep_and_remove);
  RUN_TEST(test_to_json_secret);
  RUN_TEST(test_overlap_pub_sub);
  RUN_TEST(test_overlap_mqtt_prefix);
  RUN_TEST(test_store_round_trip);
  RUN_TEST(test_gate_group_absent_in_full_image);
  RUN_TEST(test_channel_group_absent_in_gate_image);
  RUN_TEST(test_channel_group_in_full_image);
  RUN_TEST(test_diff_bit);
  RUN_TEST(test_error_messages);
  return UNITY_END();
}

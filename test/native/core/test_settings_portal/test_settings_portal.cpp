// Tests of the startupPortal fields of the settings model (lib/core/settings_model settings_portal.cpp): defaults,
// URL and token checks with their error fields, the secret token (keep, set, remove, portal_token_set), the JSON
// output, and save -> load from scratch of the stored record.
// Run: bash .claude/skills/openclu-coding/test.sh test_settings_portal

#include <unity.h>

#include <ArduinoJson.h>

#include <cstdio>
#include <cstring>

#include "settings_model.h"

using settings::Error;
using settings::Settings;

namespace
{

const settings::Seed kSeed{"panel", "dom", "haslo-wifi-123", 0, "pool.ntp.org"};

// Default settings of the tests.
Settings defaults()
{
  return settings::make_defaults(kSeed);
}

// Parses `json` and applies it on `base`; fails the test on a parse error.
settings::ValidationResult apply_on(const Settings &base, const char *json, Settings &out)
{
  JsonDocument doc;
  TEST_ASSERT_TRUE_MESSAGE(deserializeJson(doc, json) == DeserializationError::Ok, json);
  return settings::apply_json(base, doc.as<JsonObjectConst>(), out);
}

// Applies `json` on the defaults.
settings::ValidationResult apply(const char *json, Settings &out)
{
  return apply_on(defaults(), json, out);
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

// Factory values: on, discovery (no URL), no token; they validate.
void test_defaults()
{
  const Settings d = defaults();
  TEST_ASSERT_TRUE(d.portal_enabled);
  TEST_ASSERT_EQUAL_STRING("", d.portal_url);
  TEST_ASSERT_EQUAL_STRING("", d.portal_token);
  TEST_ASSERT_TRUE(settings::validate(d).ok());
}

// A valid URL, the switch and a token are applied.
void test_apply_valid_fields()
{
  Settings out = defaults();
  const settings::ValidationResult r =
      apply("{\"portal_enabled\":false,\"portal_url\":\"http://10.77.11.2:8098\",\"portal_token\":\"t0k3n\"}", out);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_FALSE(out.portal_enabled);
  TEST_ASSERT_EQUAL_STRING("http://10.77.11.2:8098", out.portal_url);
  TEST_ASSERT_EQUAL_STRING("t0k3n", out.portal_token);
}

// An invalid URL (path, scheme) is refused with PortalUrlInvalid on "portal_url"; the output stays untouched.
void test_invalid_url()
{
  for (const char *json : {"{\"portal_url\":\"http://h/api\"}", "{\"portal_url\":\"https://h\"}",
                           "{\"portal_url\":\"h:8098\"}"})
  {
    Settings out = defaults();
    const settings::ValidationResult r = apply(json, out);
    TEST_ASSERT_EQUAL(static_cast<int>(Error::PortalUrlInvalid), static_cast<int>(r.error));
    TEST_ASSERT_EQUAL_STRING("portal_url", r.field);
    TEST_ASSERT_EQUAL_STRING("", out.portal_url);
  }
}

// A URL longer than the field is FieldTooLong; a wrong type FieldTypeMismatch.
void test_url_length_and_type()
{
  char json[200];
  char url[portal_reg::kUrlMax + 2];
  std::memset(url, 'a', sizeof(url) - 1);
  url[sizeof(url) - 1] = '\0';
  std::snprintf(json, sizeof(json), "{\"portal_url\":\"%s\"}", url);
  Settings out = defaults();
  TEST_ASSERT_EQUAL(static_cast<int>(Error::FieldTooLong), static_cast<int>(apply(json, out).error));
  TEST_ASSERT_EQUAL(static_cast<int>(Error::FieldTypeMismatch),
                    static_cast<int>(apply("{\"portal_enabled\":1}", out).error));
}

// A token with a space or over 64 characters is refused with PortalTokenInvalid / FieldTooLong.
void test_invalid_token()
{
  Settings out = defaults();
  settings::ValidationResult r = apply("{\"portal_token\":\"a b\"}", out);
  TEST_ASSERT_EQUAL(static_cast<int>(Error::PortalTokenInvalid), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("portal_token", r.field);
  char json[120];
  char token[portal_reg::kTokenMax + 2];
  std::memset(token, 'x', sizeof(token) - 1);
  token[sizeof(token) - 1] = '\0';
  std::snprintf(json, sizeof(json), "{\"portal_token\":\"%s\"}", token);
  TEST_ASSERT_EQUAL(static_cast<int>(Error::FieldTooLong), static_cast<int>(apply(json, out).error));
  token[portal_reg::kTokenMax] = '\0';
  std::snprintf(json, sizeof(json), "{\"portal_token\":\"%s\"}", token);
  TEST_ASSERT_TRUE(apply(json, out).ok());
  TEST_ASSERT_EQUAL_size_t(portal_reg::kTokenMax, std::strlen(out.portal_token));
}

// The secret token: an empty value keeps it, a missing key keeps it, "-" removes it.
void test_token_keep_and_remove()
{
  Settings with = defaults();
  TEST_ASSERT_TRUE(apply("{\"portal_token\":\"secret\"}", with).ok());
  Settings out = with;
  TEST_ASSERT_TRUE(apply_on(with, "{\"portal_token\":\"\"}", out).ok());
  TEST_ASSERT_EQUAL_STRING("secret", out.portal_token);
  TEST_ASSERT_TRUE(apply_on(with, "{\"portal_url\":\"\"}", out).ok());
  TEST_ASSERT_EQUAL_STRING("secret", out.portal_token);
  TEST_ASSERT_TRUE(apply_on(with, "{\"portal_token\":\"-\"}", out).ok());
  TEST_ASSERT_EQUAL_STRING("", out.portal_token);
}

// API output: portal_enabled, portal_url and only portal_token_set (no token); the stored record has the token.
void test_to_json_secrets()
{
  Settings s = defaults();
  TEST_ASSERT_TRUE(apply("{\"portal_url\":\"http://docker.lan\",\"portal_token\":\"abc\"}", s).ok());
  JsonDocument api;
  settings::to_json(s, api.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_TRUE(api["portal_enabled"].as<bool>());
  TEST_ASSERT_EQUAL_STRING("http://docker.lan", api["portal_url"].as<const char *>());
  TEST_ASSERT_TRUE(api["portal_token_set"].as<bool>());
  TEST_ASSERT_TRUE(api["portal_token"].isNull());
  JsonDocument stored;
  settings::to_json(s, stored.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_EQUAL_STRING("abc", stored["portal_token"].as<const char *>());
  TEST_ASSERT_TRUE(stored["portal_token_set"].isNull());
  JsonDocument none;
  settings::to_json(defaults(), none.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_FALSE(none["portal_token_set"].as<bool>());
}

// Save -> new state from scratch -> load gives the same portal fields (stored record path).
void test_store_round_trip()
{
  Settings s = defaults();
  TEST_ASSERT_TRUE(
      apply("{\"portal_enabled\":false,\"portal_url\":\"http://10.0.0.5:9000\",\"portal_token\":\"tk\"}", s).ok());
  JsonDocument stored;
  settings::to_json(s, stored.to<JsonObject>(), settings::Secrets::Include);
  char text[2048];
  serializeJson(stored, text, sizeof(text));
  JsonDocument back;
  TEST_ASSERT_TRUE(deserializeJson(back, text) == DeserializationError::Ok);
  Settings loaded = defaults();
  TEST_ASSERT_TRUE(settings::apply_stored_json(defaults(), back.as<JsonObjectConst>(), loaded).ok());
  TEST_ASSERT_FALSE(loaded.portal_enabled);
  TEST_ASSERT_EQUAL_STRING("http://10.0.0.5:9000", loaded.portal_url);
  TEST_ASSERT_EQUAL_STRING("tk", loaded.portal_token);
}

// A stored record of an older firmware without the portal keys loads with the portal defaults.
void test_old_record_defaults()
{
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, "{\"hostname\":\"panel-2\"}") == DeserializationError::Ok);
  Settings loaded = defaults();
  TEST_ASSERT_TRUE(settings::apply_stored_json(defaults(), doc.as<JsonObjectConst>(), loaded).ok());
  TEST_ASSERT_TRUE(loaded.portal_enabled);
  TEST_ASSERT_EQUAL_STRING("", loaded.portal_url);
  TEST_ASSERT_EQUAL_STRING("", loaded.portal_token);
}

// The web form path (apply_web_json) reads the portal fields too.
void test_web_path_reads_portal()
{
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, "{\"portal_enabled\":false}") == DeserializationError::Ok);
  Settings out = defaults();
  TEST_ASSERT_TRUE(settings::apply_web_json(defaults(), doc.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_FALSE(out.portal_enabled);
}

// Field set of a build without the startupPortal registration (no PLATFORM_STARTUP_PORTAL, Z-932).
constexpr settings::FieldSet kNoPortal{.clu = true, .mqtt = true, .tfbus = false, .portal = false};

// Without the portal group the JSON output carries no portal key, with and without secrets.
void test_no_portal_to_json()
{
  Settings s = defaults();
  TEST_ASSERT_TRUE(apply("{\"portal_url\":\"http://docker.lan\",\"portal_token\":\"abc\"}", s).ok());
  for (const settings::Secrets secrets : {settings::Secrets::Omit, settings::Secrets::Include})
  {
    JsonDocument doc;
    settings::to_json<kNoPortal>(s, doc.to<JsonObject>(), secrets);
    for (const char *key : {"portal_enabled", "portal_url", "portal_token", "portal_token_set"})
    {
      TEST_ASSERT_FALSE_MESSAGE(doc[key].is<JsonVariantConst>(), key);
    }
    TEST_ASSERT_EQUAL_STRING("panel", doc["hostname"].as<const char *>());
  }
}

// Without the portal group the portal keys are ignored (not read, not checked): an invalid URL is no error and the
// defaults stay, on the patch, the web form and the stored-record paths.
void test_no_portal_ignores_keys()
{
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, "{\"portal_enabled\":false,\"portal_url\":\"https://bad/x\","
                                        "\"portal_token\":\"a b\"}") == DeserializationError::Ok);
  const JsonObjectConst in = doc.as<JsonObjectConst>();
  Settings out = defaults();
  TEST_ASSERT_TRUE(settings::apply_json<kNoPortal>(defaults(), in, out).ok());
  TEST_ASSERT_TRUE(out.portal_enabled);
  TEST_ASSERT_EQUAL_STRING("", out.portal_url);
  TEST_ASSERT_EQUAL_STRING("", out.portal_token);
  Settings web = defaults();
  TEST_ASSERT_TRUE(settings::apply_web_json<kNoPortal>(defaults(), in, web).ok());
  TEST_ASSERT_TRUE(web.portal_enabled);
  Settings stored = defaults();
  TEST_ASSERT_TRUE(settings::apply_stored_json<kNoPortal>(defaults(), in, stored).ok());
  TEST_ASSERT_EQUAL_STRING("", stored.portal_url);
}

// Without the portal group a portal value that would be invalid is not checked; with it, it is refused.
void test_no_portal_not_validated()
{
  Settings s = defaults();
  std::snprintf(s.portal_url, sizeof s.portal_url, "%s", "ftp://x");
  TEST_ASSERT_TRUE(settings::validate<kNoPortal>(s).ok());
  TEST_ASSERT_EQUAL(static_cast<int>(Error::PortalUrlInvalid), static_cast<int>(settings::validate(s).error));
}

// Polish messages of the two new errors.
void test_error_messages()
{
  TEST_ASSERT_EQUAL_STRING("adres portalu: http://host[:port] bez ścieżki albo puste (wyszukiwanie)",
                           settings::error_message(Error::PortalUrlInvalid));
  TEST_ASSERT_EQUAL_STRING("token portalu: do 64 znaków ASCII bez spacji",
                           settings::error_message(Error::PortalTokenInvalid));
}

// Unity runner.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_defaults);
  RUN_TEST(test_apply_valid_fields);
  RUN_TEST(test_invalid_url);
  RUN_TEST(test_url_length_and_type);
  RUN_TEST(test_invalid_token);
  RUN_TEST(test_token_keep_and_remove);
  RUN_TEST(test_to_json_secrets);
  RUN_TEST(test_store_round_trip);
  RUN_TEST(test_old_record_defaults);
  RUN_TEST(test_web_path_reads_portal);
  RUN_TEST(test_error_messages);
  RUN_TEST(test_no_portal_to_json);
  RUN_TEST(test_no_portal_ignores_keys);
  RUN_TEST(test_no_portal_not_validated);
  return UNITY_END();
}

// Tests for the settings model (lib/core/settings_model): validation, JSON serialisation,
// partial updates and IP address logic.  Run on PC with pio test -e native.
#include <unity.h>

#include <string>

#include <initializer_list>

#include <ArduinoJson.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "clu_status.h"
#include "grenton_devices.h"
#include "settings_model.h"
#include "smartpanel_skins.h"

using settings::Error;
using settings::Settings;

namespace
{

const settings::Seed kSeed{"grenton-panel", "dom", "haslo-wifi-123", 0, "pool.ntp.org"};

// Returns the default settings for all tests.
Settings defaults()
{
  return settings::make_defaults(kSeed);
}

// Helper: parses `json` and applies it on top of defaults(); fails the test on parse error.
settings::ValidationResult apply(const char *json, Settings &out)
{
  JsonDocument doc;
  TEST_ASSERT_TRUE_MESSAGE(deserializeJson(doc, json) == DeserializationError::Ok, json);
  return settings::apply_json(defaults(), doc.as<JsonObjectConst>(), out);
}

// Helper: like apply() but uses apply_stored_json (NVS read path, with migration).
settings::ValidationResult apply_stored(const char *json, Settings &out)
{
  JsonDocument doc;
  TEST_ASSERT_TRUE_MESSAGE(deserializeJson(doc, json) == DeserializationError::Ok, json);
  return settings::apply_stored_json(defaults(), doc.as<JsonObjectConst>(), out);
}

// Helper: like apply() but uses apply_web_json (web-form path, skips om_ip_*).
settings::ValidationResult apply_web(const char *json, Settings &out)
{
  JsonDocument doc;
  TEST_ASSERT_TRUE_MESSAGE(deserializeJson(doc, json) == DeserializationError::Ok, json);
  return settings::apply_web_json(defaults(), doc.as<JsonObjectConst>(), out);
}

// Helper: asserts that `r` reports the same error kind as `expected`.
void assert_error(Error expected, const settings::ValidationResult &r)
{
  TEST_ASSERT_EQUAL_STRING(settings::error_message(expected), settings::error_message(r.error));
}

} // namespace

// Unity framework: called before/after each test.
void setUp() {}
void tearDown() {}

// Board choices of the tests: a Wi-Fi board (Waveshare, devkit) and an Ethernet-only board.
settings::NetChoices wifi_choices()
{
  settings::NetChoices c;
  c.eth = false;
  c.wifi = true;
  c.ap_fallback = true;
  c.ap_service = false;
  c.ap_off = true;
  return c;
}

// Ethernet-only board: eth + service.
settings::NetChoices eth_choices()
{
  settings::NetChoices c;
  c.eth = true;
  c.wifi = false;
  c.ap_fallback = false;
  c.ap_service = true;
  c.ap_off = false;
  return c;
}

// Stored "wifi"/"fallback" on an Ethernet board: each field takes the board default "eth"/"service", the other stored
// fields stay.
void test_fallback_net_both_fields()
{
  settings::Seed eth = kSeed;
  eth.eth_board = true;
  const Settings d = settings::make_defaults(eth);
  Settings s = defaults();
  std::strcpy(s.hostname, "eth-test");
  const uint8_t r = settings::fallback_net(s, d, eth_choices());
  TEST_ASSERT_EQUAL_UINT8(settings::kNetFallbackUplink | settings::kNetFallbackAp, r);
  TEST_ASSERT_EQUAL_STRING("eth", s.net_uplink);
  TEST_ASSERT_EQUAL_STRING("service", s.ap_mode);
  TEST_ASSERT_EQUAL_STRING("eth-test", s.hostname);
}

// Only the refused field is replaced: a valid "eth" stays with a refused "fallback"; nothing refused gives 0.
void test_fallback_net_per_field()
{
  settings::Seed eth = kSeed;
  eth.eth_board = true;
  const Settings d = settings::make_defaults(eth);
  Settings s = d;
  std::strcpy(s.ap_mode, "fallback");
  TEST_ASSERT_EQUAL_UINT8(settings::kNetFallbackAp, settings::fallback_net(s, d, eth_choices()));
  TEST_ASSERT_EQUAL_STRING("eth", s.net_uplink);
  TEST_ASSERT_EQUAL_STRING("service", s.ap_mode);
  Settings ok = d;
  TEST_ASSERT_EQUAL_UINT8(0, settings::fallback_net(ok, d, eth_choices()));
  Settings w = defaults();
  std::strcpy(w.net_uplink, "eth");
  TEST_ASSERT_EQUAL_UINT8(settings::kNetFallbackUplink, settings::fallback_net(w, defaults(), wifi_choices()));
  TEST_ASSERT_EQUAL_STRING("wifi", w.net_uplink);
  TEST_ASSERT_EQUAL_STRING("fallback", w.ap_mode);
}

// Defaults per board flag: "wifi"/"fallback" without Ethernet, "eth"/"service" with it; both valid on their board.
void test_net_uplink_defaults_per_board()
{
  const Settings w = defaults();
  TEST_ASSERT_EQUAL_STRING("wifi", w.net_uplink);
  TEST_ASSERT_EQUAL_STRING("fallback", w.ap_mode);
  TEST_ASSERT_TRUE(settings::validate_net(w, wifi_choices()).ok());
  settings::Seed eth = kSeed;
  eth.eth_board = true;
  const Settings e = settings::make_defaults(eth);
  TEST_ASSERT_EQUAL_STRING("eth", e.net_uplink);
  TEST_ASSERT_EQUAL_STRING("service", e.ap_mode);
  TEST_ASSERT_TRUE(settings::validate(e).ok());
  TEST_ASSERT_TRUE(settings::validate_net(e, eth_choices()).ok());
}

// Same settings JSON on every board (G6): the defaults of an Ethernet board (RMII or W5500) and of a Wi-Fi board give
// the same keys in the same order, with and without secrets; only the network values differ.
void test_settings_json_same_keys_eth_and_wifi_board()
{
  settings::Seed eth = kSeed;
  eth.eth_board = true;
  const Settings boards[2] = {defaults(), settings::make_defaults(eth)};
  for (const settings::Secrets mode : {settings::Secrets::Omit, settings::Secrets::Include})
  {
    JsonDocument docs[2];
    for (int i = 0; i < 2; ++i)
    {
      settings::to_json(boards[i], docs[i].to<JsonObject>(), mode);
    }
    const JsonObject w = docs[0].as<JsonObject>();
    const JsonObject e = docs[1].as<JsonObject>();
    TEST_ASSERT_EQUAL_size_t(w.size(), e.size());
    JsonObject::iterator ie = e.begin();
    for (JsonPair kv : w)
    {
      TEST_ASSERT_EQUAL_STRING(kv.key().c_str(), (*ie).key().c_str());
      ++ie;
    }
    TEST_ASSERT_EQUAL_STRING("eth", e["net_uplink"].as<const char *>());
    TEST_ASSERT_EQUAL_STRING("wifi", w["net_uplink"].as<const char *>());
  }
}

// Value texts: every value accepted, another text refused with its field and message.
void test_net_uplink_ap_mode_values()
{
  Settings out;
  TEST_ASSERT_TRUE(apply("{\"net_uplink\":\"auto\",\"ap_mode\":\"off\"}", out).ok());
  TEST_ASSERT_EQUAL_STRING("auto", out.net_uplink);
  TEST_ASSERT_EQUAL_STRING("off", out.ap_mode);
  TEST_ASSERT_TRUE(apply("{\"net_uplink\":\"eth\",\"ap_mode\":\"service\"}", out).ok());
  settings::ValidationResult r = apply("{\"net_uplink\":\"lte\"}", out);
  assert_error(Error::NetUplinkInvalid, r);
  TEST_ASSERT_EQUAL_STRING("net_uplink", r.field);
  TEST_ASSERT_EQUAL_STRING("łącze sieciowe: auto, eth lub wifi", settings::error_message(r.error));
  r = apply("{\"ap_mode\":\"always\"}", out);
  assert_error(Error::ApModeInvalid, r);
  TEST_ASSERT_EQUAL_STRING("ap_mode", r.field);
  TEST_ASSERT_EQUAL_STRING("punkt dostępowy: fallback, service lub off", settings::error_message(r.error));
  r = apply("{\"ap_mode\":\"fallbackx\"}", out);
  TEST_ASSERT_FALSE(r.ok());
}

// A board without TLS refuses an "mqtts://" broker ("TLS niedostępny na tej płytce", field mqtt_url) and accepts
// "mqtt://"; a board with TLS accepts both.
void test_mqtts_refused_without_tls()
{
  Settings s = defaults();
  std::strcpy(s.mqtt_url, "mqtts://broker.local:8883");
  settings::NetChoices no_tls = wifi_choices();
  no_tls.mqtt_tls = false;
  const settings::ValidationResult r = settings::validate_net(s, no_tls);
  assert_error(Error::MqttTlsUnavailable, r);
  TEST_ASSERT_EQUAL_STRING("mqtt_url", r.field);
  TEST_ASSERT_EQUAL_STRING("TLS niedostępny na tej płytce", settings::error_message(r.error));
  TEST_ASSERT_TRUE(settings::validate_net(s, wifi_choices()).ok());
  std::strcpy(s.mqtt_url, "mqtt://broker.local:1883");
  TEST_ASSERT_TRUE(settings::validate_net(s, no_tls).ok());
  s.mqtt_url[0] = '\0';
  TEST_ASSERT_TRUE(settings::validate_net(s, no_tls).ok());
}

// Board choices: Wi-Fi board refuses eth, auto and service ("niedostępne na tej płytce"); the Ethernet board without
// PSRAM refuses wifi and auto for lack of RAM, and fallback/off as unavailable.
void test_net_uplink_board_validation()
{
  Settings s = defaults();
  std::strcpy(s.net_uplink, "eth");
  settings::ValidationResult r = settings::validate_net(s, wifi_choices());
  TEST_ASSERT_EQUAL_STRING("net_uplink", r.field);
  TEST_ASSERT_EQUAL_STRING("niedostępne na tej płytce", settings::error_message(r.error));
  std::strcpy(s.net_uplink, "auto");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::NetUnavailable),
                        static_cast<int>(settings::validate_net(s, wifi_choices()).error));
  std::strcpy(s.net_uplink, "wifi");
  std::strcpy(s.ap_mode, "service");
  r = settings::validate_net(s, wifi_choices());
  TEST_ASSERT_EQUAL_STRING("ap_mode", r.field);
  TEST_ASSERT_EQUAL_STRING("niedostępne na tej płytce", settings::error_message(r.error));
  std::strcpy(s.ap_mode, "off");
  TEST_ASSERT_TRUE(settings::validate_net(s, wifi_choices()).ok());

  r = settings::validate_net(s, eth_choices());
  TEST_ASSERT_EQUAL_STRING("net_uplink", r.field);
  TEST_ASSERT_EQUAL_STRING("niedostępne na tej płytce", settings::error_message(r.error));
  std::strcpy(s.net_uplink, "auto");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::NetUnavailable),
                        static_cast<int>(settings::validate_net(s, eth_choices()).error));
  std::strcpy(s.net_uplink, "eth");
  r = settings::validate_net(s, eth_choices());
  TEST_ASSERT_EQUAL_STRING("ap_mode", r.field);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::NetUnavailable), static_cast<int>(r.error));
  std::strcpy(s.ap_mode, "fallback");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::NetUnavailable),
                        static_cast<int>(settings::validate_net(s, eth_choices()).error));
  settings::NetChoices both = wifi_choices();
  both.eth = true;
  std::strcpy(s.net_uplink, "auto");
  std::strcpy(s.ap_mode, "off");
  TEST_ASSERT_TRUE(settings::validate_net(s, both).ok());
}

// Saved and loaded: the two fields survive to_json (NVS) and apply_stored_json on top of the other board's defaults;
// a stored JSON without them (older firmware) keeps the defaults.
void test_net_uplink_round_trip()
{
  Settings s = defaults();
  std::strcpy(s.net_uplink, "auto");
  std::strcpy(s.ap_mode, "off");
  JsonDocument doc;
  settings::to_json(s, doc.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_EQUAL_STRING("auto", doc["net_uplink"].as<const char *>());
  TEST_ASSERT_EQUAL_STRING("off", doc["ap_mode"].as<const char *>());
  settings::Seed eth = kSeed;
  eth.eth_board = true;
  Settings loaded;
  TEST_ASSERT_TRUE(settings::apply_stored_json(settings::make_defaults(eth), doc.as<JsonObjectConst>(), loaded).ok());
  TEST_ASSERT_EQUAL_STRING("auto", loaded.net_uplink);
  TEST_ASSERT_EQUAL_STRING("off", loaded.ap_mode);
  Settings old;
  TEST_ASSERT_TRUE(apply_stored("{\"hostname\":\"p1\"}", old).ok());
  TEST_ASSERT_EQUAL_STRING("wifi", old.net_uplink);
  TEST_ASSERT_EQUAL_STRING("fallback", old.ap_mode);
}

// grenton_identity: default "clu"; "gate-modbus" accepted; any other text refused with the Polish message; the value
// survives save -> load.
void test_grenton_identity_values_and_round_trip()
{
  TEST_ASSERT_FALSE(settings::identity_is_gate(defaults()));
  Settings out;
  TEST_ASSERT_TRUE(apply("{\"clu_identity\":\"gate-modbus\"}", out).ok());
  TEST_ASSERT_TRUE(settings::identity_is_gate(out));
  const settings::ValidationResult r = apply("{\"clu_identity\":\"gate\"}", out);
  assert_error(Error::GrentonIdentityInvalid, r);
  TEST_ASSERT_EQUAL_STRING("clu_identity", r.field);
  TEST_ASSERT_EQUAL_STRING("tożsamość w Object Managerze: clu albo gate-modbus", settings::error_message(r.error));
  assert_error(Error::FieldTooLong, apply("{\"clu_identity\":\"gate-modbus1\"}", out));
  Settings s = defaults();
  s.grenton_identity = settings::GrentonIdentity::GateModbus;
  JsonDocument doc;
  settings::to_json(s, doc.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_EQUAL_STRING("gate-modbus", doc["clu_identity"].as<const char *>());
  Settings loaded;
  TEST_ASSERT_TRUE(settings::apply_stored_json(defaults(), doc.as<JsonObjectConst>(), loaded).ok());
  TEST_ASSERT_TRUE(settings::identity_is_gate(loaded));
  Settings old;
  TEST_ASSERT_TRUE(apply_stored("{\"hostname\":\"p1\"}", old).ok());
  TEST_ASSERT_FALSE(settings::identity_is_gate(old));
  JsonDocument clu;
  settings::to_json(defaults(), clu.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_EQUAL_STRING("clu", clu["clu_identity"].as<const char *>());
}

// "gate-modbus" only on a board with the modbus feature ("bramka Modbus niedostępna na tej płytce"); "clu" always.
void test_grenton_identity_per_feature_flag()
{
  Settings s = defaults();
  TEST_ASSERT_TRUE(settings::validate_identity(s, false).ok());
  TEST_ASSERT_TRUE(settings::validate_identity(s, true).ok());
  s.grenton_identity = settings::GrentonIdentity::GateModbus;
  TEST_ASSERT_TRUE(settings::validate_identity(s, true).ok());
  const settings::ValidationResult r = settings::validate_identity(s, false);
  assert_error(Error::GrentonIdentityUnavailable, r);
  TEST_ASSERT_EQUAL_STRING("clu_identity", r.field);
  TEST_ASSERT_EQUAL_STRING("bramka Modbus niedostępna na tej płytce", settings::error_message(r.error));
}

// fallback_identity: a stored "gate-modbus" in a build without Modbus runs as "clu" and is listed as reset (Z-991).
void test_fallback_identity_gate_without_modbus()
{
  Settings s = defaults();
  s.grenton_identity = settings::GrentonIdentity::GateModbus;
  settings::ReplacedFields rep;
  TEST_ASSERT_TRUE(settings::fallback_identity(s, false, rep));
  TEST_ASSERT_TRUE(s.grenton_identity == settings::GrentonIdentity::Clu);
  TEST_ASSERT_EQUAL_UINT8(1, rep.count);
  TEST_ASSERT_EQUAL_STRING("clu_identity", rep.names[0]);
  // Second call: already "clu", nothing more listed.
  TEST_ASSERT_FALSE(settings::fallback_identity(s, false, rep));
  TEST_ASSERT_EQUAL_UINT8(1, rep.count);
}

// fallback_identity: an allowed identity stays, nothing listed; a full list still gets the identity changed.
void test_fallback_identity_keeps_allowed_and_full_list()
{
  Settings s = defaults();
  settings::ReplacedFields rep;
  TEST_ASSERT_FALSE(settings::fallback_identity(s, false, rep));
  s.grenton_identity = settings::GrentonIdentity::GateModbus;
  TEST_ASSERT_FALSE(settings::fallback_identity(s, true, rep));
  TEST_ASSERT_TRUE(s.grenton_identity == settings::GrentonIdentity::GateModbus);
  TEST_ASSERT_EQUAL_UINT8(0, rep.count);
  rep.count = settings::kStoredFieldResetMax;
  TEST_ASSERT_TRUE(settings::fallback_identity(s, false, rep));
  TEST_ASSERT_TRUE(s.grenton_identity == settings::GrentonIdentity::Clu);
  TEST_ASSERT_EQUAL_UINT8(settings::kStoredFieldResetMax, rep.count);
}

// Defaults produced by make_defaults() pass validate().
void test_defaults_are_valid()
{
  TEST_ASSERT_TRUE(settings::validate(defaults()).ok());
}

// Defaults with no secrets (empty SSID/passwords) are also valid.
void test_defaults_without_secrets_are_valid()
{
  // empty SSID and passwords must pass validation
  const settings::Seed empty{"grenton-panel", "", "", 0, "pool.ntp.org"};
  TEST_ASSERT_TRUE(settings::validate(settings::make_defaults(empty)).ok());
}

// The factory seed of every image has an empty Wi-Fi name and Wi-Fi password and no admin password (Z-931, Z-915).
void test_factory_seed_has_no_network_and_no_password()
{
  const settings::Settings s = settings::make_defaults(settings::factory_seed("openclu", 0, "pool.ntp.org"));
  TEST_ASSERT_EQUAL_STRING("", s.wifi_ssid);
  TEST_ASSERT_EQUAL_STRING("", s.wifi_pass);
  TEST_ASSERT_EQUAL_UINT32(0, s.admin_hash.iterations);
  TEST_ASSERT_EQUAL_STRING("", s.legacy_admin_pass);
  TEST_ASSERT_EQUAL_STRING("openclu", s.hostname);
  TEST_ASSERT_EQUAL_STRING("pool.ntp.org", s.ntp_server);
  TEST_ASSERT_TRUE(settings::validate(s).ok());
}

// hostname_valid() accepts valid names and rejects empty, leading/trailing dash, underscore, space.
void test_hostname_rules()
{
  TEST_ASSERT_TRUE(settings::hostname_valid("panel-1"));
  TEST_ASSERT_FALSE(settings::hostname_valid(""));
  TEST_ASSERT_FALSE(settings::hostname_valid("-panel"));
  TEST_ASSERT_FALSE(settings::hostname_valid("panel-"));
  TEST_ASSERT_FALSE(settings::hostname_valid("panel_1"));
  TEST_ASSERT_FALSE(settings::hostname_valid("panel 1"));
  TEST_ASSERT_FALSE(settings::hostname_valid("a234567890123456789012345678901234")); // 34 chars
}

// A partial JSON update changes only the given fields; others stay at defaults.
void test_partial_update_changes_only_given_fields()
{
  Settings out = defaults();
  TEST_ASSERT_TRUE(apply(R"({"screen_off_s":120})", out).ok());
  TEST_ASSERT_EQUAL_UINT32(120, out.screen_off_s);
  TEST_ASSERT_EQUAL_STRING("dom", out.wifi_ssid);
  TEST_ASSERT_EQUAL_STRING("haslo-wifi-123", out.wifi_pass);
}

// Unknown JSON keys are silently ignored.
void test_unknown_keys_are_ignored()
{
  Settings out = defaults();
  TEST_ASSERT_TRUE(apply(R"({"future_option":1,"hostname":"kuchnia"})", out).ok());
  TEST_ASSERT_EQUAL_STRING("kuchnia", out.hostname);
}

// An invalid patch leaves `out` unchanged (apply is atomic).
void test_invalid_update_leaves_output_untouched()
{
  Settings out = defaults();
  out.screen_off_s = 77;
  auto r = apply(R"({"screen_off_s":5})", out);
  assert_error(Error::ScreenOffOutOfRange, r);
  TEST_ASSERT_EQUAL_STRING("screen_off_s", r.field);
  TEST_ASSERT_EQUAL_UINT32(77, out.screen_off_s);
}

// A wrong JSON type (e.g. string for a number) returns FieldTypeMismatch.
void test_type_mismatch_is_reported()
{
  Settings out = defaults();
  auto r = apply(R"({"screen_off_s":"60"})", out);
  assert_error(Error::FieldTypeMismatch, r);
  TEST_ASSERT_EQUAL_STRING("screen_off_s", r.field);
  assert_error(Error::FieldTypeMismatch, apply(R"({"screen_off_s":-1})", out));
  assert_error(Error::FieldTypeMismatch, apply(R"({"deep_sleep_auto":1})", out));
  assert_error(Error::FieldTypeMismatch, apply(R"({"hostname":5})", out));
}

// A string longer than the field buffer returns FieldTooLong.
void test_too_long_string_is_rejected()
{
  Settings out = defaults();
  auto r = apply(R"({"wifi_ssid":"123456789012345678901234567890123"})", out); // 33 znaki
  assert_error(Error::FieldTooLong, r);
  TEST_ASSERT_EQUAL_STRING("wifi_ssid", r.field);
}

// Wi-Fi password validation: WPA2 rules (open, ASCII 8-63, hex 64).
void test_wifi_password_rules()
{
  Settings out = defaults();
  TEST_ASSERT_TRUE(apply(R"({"wifi_pass":""})", out).ok()); // sieć otwarta
  TEST_ASSERT_EQUAL_STRING("", out.wifi_pass);
  assert_error(Error::WifiPassInvalid, apply(R"({"wifi_pass":"short"})", out));
  // 64 hex digits (valid WPA2-PSK)
  TEST_ASSERT_TRUE(
      apply(R"({"wifi_pass":"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"})", out).ok());
  // 64 znaki, ale nie hex
  assert_error(Error::WifiPassInvalid,
               apply(R"({"wifi_pass":"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdeZ"})", out));
}

// The password fields of a form or patch body change nothing (Z-915): only the stored record and settings_admin.h
// set them.
void test_password_fields_ignored_outside_stored()
{
  Settings out = defaults();
  TEST_ASSERT_TRUE(apply(R"({"admin_pass":"nowe-haslo-1!"})", out).ok());
  TEST_ASSERT_EQUAL_STRING("", out.legacy_admin_pass);
  TEST_ASSERT_TRUE(apply(R"({"admin_hash":{"iterations":10000}})", out).ok());
  TEST_ASSERT_EQUAL_UINT32(0, out.admin_hash.iterations);
}

// Power timing fields (screen_off_s, deep_sleep_s, wake_interval_s) enforce range-or-zero.
void test_power_ranges()
{
  Settings out = defaults();
  TEST_ASSERT_TRUE(apply(R"({"screen_off_s":0,"deep_sleep_s":0,"wake_interval_s":0})", out).ok());
  TEST_ASSERT_TRUE(apply(R"({"screen_off_s":10,"deep_sleep_s":30,"wake_interval_s":60})", out).ok());
  assert_error(Error::DeepSleepOutOfRange, apply(R"({"deep_sleep_s":29})", out));
  assert_error(Error::WakeIntervalOutOfRange, apply(R"({"wake_interval_s":59})", out));
  assert_error(Error::ScreenOffOutOfRange, apply(R"({"screen_off_s":86401})", out));
}

// time_zone (uint) and ntp_server (string) are validated; out-of-range / empty NTP is rejected.
void test_time_zone_and_ntp_validation()
{
  Settings out = defaults();
  TEST_ASSERT_TRUE(apply(R"({"time_zone":27,"ntp_server":"10.0.0.1"})", out).ok());
  TEST_ASSERT_EQUAL_UINT32(27, out.time_zone);
  assert_error(Error::TimeZoneInvalid, apply(R"({"time_zone":28})", out));
  assert_error(Error::FieldTypeMismatch, apply(R"({"time_zone":-1})", out));
  assert_error(Error::FieldTypeMismatch, apply(R"({"time_zone":"0"})", out));
  assert_error(Error::NtpServerInvalid, apply(R"({"ntp_server":"bad host"})", out));
  TEST_ASSERT_EQUAL_UINT32(27, out.time_zone);
}

// Ustawienia sprzed 0.1.78 miały tekstowe `tz` z regułą POSIX.
void test_legacy_tz_is_migrated()
{
  Settings out = defaults();
  TEST_ASSERT_TRUE(apply(R"({"tz":"EST5EDT,M3.2.0,M11.1.0"})", out).ok());
  TEST_ASSERT_EQUAL_UINT32(15, out.time_zone);
  out.time_zone = 5;
  TEST_ASSERT_TRUE(apply(R"({"tz":"<+03>-3"})", out).ok());
  TEST_ASSERT_EQUAL_UINT32(0, out.time_zone);
  TEST_ASSERT_TRUE(apply(R"({"tz":"UTC0","time_zone":2})", out).ok());
  TEST_ASSERT_EQUAL_UINT32(2, out.time_zone);
}

// time_zones::kCount entries are in the table; each produces a non-empty POSIX rule string.
void test_time_zone_table()
{
  TEST_ASSERT_EQUAL_UINT32(28, time_zones::kCount);
  TEST_ASSERT_EQUAL_STRING("Europe/Warsaw", time_zones::name(0));
  TEST_ASSERT_EQUAL_STRING("CET-1CEST,M3.5.0,M10.5.0/3", time_zones::rule(0));
  TEST_ASSERT_EQUAL_STRING("Pacific Time", time_zones::name(21));
  TEST_ASSERT_EQUAL_STRING("SAST-2", time_zones::rule(27));
  TEST_ASSERT_NULL(time_zones::rule(28));
  TEST_ASSERT_NULL(time_zones::name(28));
  TEST_ASSERT_TRUE(time_zones::valid(0));
  TEST_ASSERT_FALSE(time_zones::valid(-1));
  TEST_ASSERT_FALSE(time_zones::valid(28));
  for (std::uint32_t i = 0; i < time_zones::kCount; ++i)
  {
    TEST_ASSERT_EQUAL_UINT32(i, time_zones::from_rule(time_zones::rule(i)));
  }
  TEST_ASSERT_EQUAL_UINT32(0, time_zones::from_rule(nullptr));
  TEST_ASSERT_EQUAL_UINT32(0, time_zones::from_rule("XYZ0"));
}

// to_json with Secrets::Omit returns wifi_pass_set/admin_pass_set booleans instead of passwords (the defaults have no
// admin password, Z-915).
void test_json_without_secrets_hides_passwords()
{
  JsonDocument doc;
  settings::to_json(defaults(), doc.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_TRUE(doc["wifi_pass"].isNull());
  TEST_ASSERT_TRUE(doc["admin_pass"].isNull());
  TEST_ASSERT_TRUE(doc["wifi_pass_set"].as<bool>());
  TEST_ASSERT_FALSE(doc["admin_pass_set"].as<bool>());
  TEST_ASSERT_TRUE(doc["clu_pass"].isNull());
  TEST_ASSERT_FALSE(doc["clu_pass_set"].as<bool>()); // the defaults have no Secret Key (generated at start)
  TEST_ASSERT_TRUE(doc["grenton_enabled"].isNull());
}

// WB-2: with a Secret Key, Secrets::Omit gives only grenton_pass_set; Secrets::Include carries the key (backup) and it
// comes back through apply_json, without the _set flag.
void test_json_with_secrets_carries_grenton_pass()
{
  Settings src = defaults();
  TEST_ASSERT_TRUE(apply(R"({"clu_pass":"TestKey!"})", src).ok());
  JsonDocument omit;
  settings::to_json(src, omit.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_TRUE(omit["clu_pass"].isNull());
  TEST_ASSERT_TRUE(omit["clu_pass_set"].as<bool>());
  JsonDocument doc;
  settings::to_json(src, doc.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_EQUAL_STRING(src.grenton_pass, doc["clu_pass"].as<const char *>());
  TEST_ASSERT_TRUE(doc["clu_pass_set"].isNull());
  const settings::Seed empty{"x", "", "", 0, "pool.ntp.org"};
  Settings dst = settings::make_defaults(empty);
  TEST_ASSERT_TRUE(settings::apply_json(dst, doc.as<JsonObjectConst>(), dst).ok());
  TEST_ASSERT_EQUAL_STRING(src.grenton_pass, dst.grenton_pass);
}

// Round-trip with Secrets::Include: to_json → apply_json gives back the same settings.
void test_round_trip_with_secrets()
{
  Settings src = defaults();
  src.screen_off_s = 300;
  src.deep_sleep_s = 3600;
  src.deep_sleep_auto = true;
  src.wake_interval_s = 900;
  src.time_zone = 22;
  JsonDocument doc;
  settings::to_json(src, doc.to<JsonObject>(), settings::Secrets::Include);

  const settings::Seed empty{"x", "", "", 0, "pool.ntp.org"};
  Settings dst = settings::make_defaults(empty);
  TEST_ASSERT_TRUE(settings::apply_json(dst, doc.as<JsonObjectConst>(), dst).ok());
  TEST_ASSERT_EQUAL_STRING(src.hostname, dst.hostname);
  TEST_ASSERT_EQUAL_STRING(src.wifi_pass, dst.wifi_pass);
  TEST_ASSERT_EQUAL_UINT32(22, dst.time_zone);
  TEST_ASSERT_EQUAL_UINT32(300, dst.screen_off_s);
  TEST_ASSERT_EQUAL_UINT32(3600, dst.deep_sleep_s);
  TEST_ASSERT_TRUE(dst.deep_sleep_auto);
  TEST_ASSERT_EQUAL_UINT32(900, dst.wake_interval_s);
}

// Grenton settings validation: pass and sn rules; a stored or posted grenton_enabled (true or false) is ignored.
void test_grenton_settings()
{
  Settings out = defaults();
  TEST_ASSERT_TRUE(apply(R"({"clu_pass":"TestKey!","grenton_enabled":false,"clu_sn":16909060})", out).ok());
  TEST_ASSERT_EQUAL_UINT32(16909060, out.grenton_sn);
  TEST_ASSERT_EQUAL_STRING("TestKey!", out.grenton_pass);
  assert_error(Error::GrentonPassInvalid, apply(R"({"clu_pass":"krotki"})", out));
  Settings bare = defaults();
  TEST_ASSERT_TRUE(apply(R"({"grenton_enabled":true})", bare).ok());
  TEST_ASSERT_EQUAL_STRING("", bare.grenton_pass);
}

// Secret Key of POST /api/config at its length boundaries (op. 2026-11-26): 7 and 9 characters and a space are refused
// with field clu_pass; exactly 8 printable characters are taken.
void test_grenton_pass_length_boundaries()
{
  Settings out = defaults();
  TEST_ASSERT_TRUE(apply(R"({"clu_pass":"Abcdefg8"})", out).ok());
  TEST_ASSERT_EQUAL_STRING("Abcdefg8", out.grenton_pass);
  for (const char *body : {R"({"clu_pass":"Abcdef7"})", R"({"clu_pass":"Abcdefgh9"})", R"({"clu_pass":"Abc defg"})"})
  {
    Settings next = out;
    const settings::ValidationResult r = apply(body, next);
    TEST_ASSERT_FALSE(r.ok());
    TEST_ASSERT_EQUAL_STRING("clu_pass", r.field);
  }
}

// CLU serial number of POST /api/config at its boundaries: 0 (derived from the MAC, „Z adresu MAC”), 1 and
// 2147483647 are taken; 2147483648 is refused with field clu_sn.
void test_grenton_sn_boundaries()
{
  Settings out = defaults();
  TEST_ASSERT_TRUE(apply(R"({"clu_sn":0})", out).ok());
  TEST_ASSERT_EQUAL_UINT32(0, out.grenton_sn);
  TEST_ASSERT_TRUE(apply(R"({"clu_sn":1})", out).ok());
  TEST_ASSERT_TRUE(apply(R"({"clu_sn":2147483647})", out).ok());
  TEST_ASSERT_EQUAL_UINT32(2147483647u, out.grenton_sn);
  Settings next = out;
  const settings::ValidationResult r = apply(R"({"clu_sn":2147483648})", next);
  assert_error(Error::GrentonSnInvalid, r);
  TEST_ASSERT_EQUAL_STRING("clu_sn", r.field);
}

// GET /api/config serial number fields: stored 0 gives clu_sn_auto true, clu_sn and clu_sn_mac both the derived number;
// an own number keeps clu_sn and still gets clu_sn_mac.
void test_clu_sn_answer()
{
  JsonDocument derived;
  settings::add_clu_sn_answer(derived.to<JsonObject>(), 0, 1164473660u);
  TEST_ASSERT_TRUE(derived["clu_sn_auto"].as<bool>());
  TEST_ASSERT_EQUAL_UINT32(1164473660u, derived["clu_sn"].as<uint32_t>());
  TEST_ASSERT_EQUAL_UINT32(1164473660u, derived["clu_sn_mac"].as<uint32_t>());
  JsonDocument own;
  own["clu_sn"] = 4242;
  settings::add_clu_sn_answer(own.as<JsonObject>(), 4242, 1164473660u);
  TEST_ASSERT_FALSE(own["clu_sn_auto"].as<bool>());
  TEST_ASSERT_EQUAL_UINT32(4242, own["clu_sn"].as<uint32_t>());
  TEST_ASSERT_EQUAL_UINT32(1164473660u, own["clu_sn_mac"].as<uint32_t>());
}

// derive_grenton_pass(): same seed → same valid key, another seed → another key, empty seed → false.
void test_grenton_pass_derive()
{
  const uint8_t a[] = {0x24, 0x6f, 0x28, 0x01, 0x02, 0x03, 0xaa};
  const uint8_t b[] = {0x24, 0x6f, 0x28, 0x01, 0x02, 0x04, 0xaa};
  const uint8_t d[] = {0x11, 0x22};
  char k1[9];
  char k2[9];
  char k3[9];
  TEST_ASSERT_TRUE(settings::derive_grenton_pass(a, sizeof a, d, sizeof d, k1));
  TEST_ASSERT_TRUE(settings::derive_grenton_pass(a, sizeof a, d, sizeof d, k2));
  TEST_ASSERT_TRUE(settings::derive_grenton_pass(b, sizeof b, d, sizeof d, k3));
  TEST_ASSERT_EQUAL_STRING(k1, k2);
  TEST_ASSERT_TRUE(std::strcmp(k1, k3) != 0);
  TEST_ASSERT_EQUAL_UINT32(8, std::strlen(k1));
  for (const char *c = k1; *c != '\0'; ++c)
  {
    TEST_ASSERT_NOT_NULL(std::strchr(settings::kGrentonPassChars, *c));
  }
  TEST_ASSERT_FALSE(settings::derive_grenton_pass(a, 0, d, sizeof d, k1));
  TEST_ASSERT_EQUAL_STRING("", k1);
}

// derive_grenton_pass(): the same MAC seed with another device seed gives another key; an empty device seed is
// refused.
void test_grenton_pass_derive_device_seed()
{
  const uint8_t mac[] = {0x24, 0x6f, 0x28, 0x01, 0x02, 0x03};
  const uint8_t d1[] = {0x01, 0x02, 0x03, 0x04};
  const uint8_t d2[] = {0x01, 0x02, 0x03, 0x05};
  char k1[9];
  char k2[9];
  TEST_ASSERT_TRUE(settings::derive_grenton_pass(mac, sizeof mac, d1, sizeof d1, k1));
  TEST_ASSERT_TRUE(settings::derive_grenton_pass(mac, sizeof mac, d2, sizeof d2, k2));
  TEST_ASSERT_TRUE(std::strcmp(k1, k2) != 0);
  TEST_ASSERT_FALSE(settings::derive_grenton_pass(mac, sizeof mac, d1, 0, k1));
  TEST_ASSERT_EQUAL_STRING("", k1);
  TEST_ASSERT_FALSE(settings::derive_grenton_pass(mac, sizeof mac, nullptr, sizeof d1, k2));
  TEST_ASSERT_EQUAL_STRING("", k2);
}

// Secret Key action: loaded + empty and missing record → generate and save; unreadable → derive in memory; a key
// present or settings skipped (crash escalation) → nothing.
void test_secret_key_action()
{
  using settings::SecretKeyAction;
  using settings::StoredState;
  TEST_ASSERT_TRUE(settings::secret_key_action(StoredState::Loaded, true) == SecretKeyAction::GenerateAndSave);
  TEST_ASSERT_TRUE(settings::secret_key_action(StoredState::Missing, true) == SecretKeyAction::GenerateAndSave);
  TEST_ASSERT_TRUE(settings::secret_key_action(StoredState::Unreadable, true) == SecretKeyAction::DeriveFromMac);
  TEST_ASSERT_TRUE(settings::secret_key_action(StoredState::Skipped, true) == SecretKeyAction::None);
  TEST_ASSERT_TRUE(settings::secret_key_action(StoredState::Loaded, false) == SecretKeyAction::None);
  TEST_ASSERT_TRUE(settings::secret_key_action(StoredState::Unreadable, false) == SecretKeyAction::None);
}

// A loaded or missing record is always saved; an unreadable or skipped one only by a user save.
void test_may_save()
{
  using settings::SaveSource;
  using settings::StoredState;
  TEST_ASSERT_TRUE(settings::may_save(StoredState::Loaded, SaveSource::User));
  TEST_ASSERT_TRUE(settings::may_save(StoredState::Loaded, SaveSource::Automatic));
  TEST_ASSERT_TRUE(settings::may_save(StoredState::Missing, SaveSource::User));
  TEST_ASSERT_TRUE(settings::may_save(StoredState::Missing, SaveSource::Automatic));
  TEST_ASSERT_TRUE(settings::may_save(StoredState::Unreadable, SaveSource::User));
  TEST_ASSERT_TRUE(settings::may_save(StoredState::Skipped, SaveSource::User));
  TEST_ASSERT_FALSE(settings::may_save(StoredState::Unreadable, SaveSource::Automatic));
  TEST_ASSERT_FALSE(settings::may_save(StoredState::Skipped, SaveSource::Automatic));
}

// Stub random sources for make_grenton_pass(): a counter, all-0xFF words and a fixed word.
uint32_t s_rand_counter = 0;
// Counter source: every byte of word n is n.
uint32_t rand_counter()
{
  return s_rand_counter++ * 0x01010101u;
}
// Every byte 0xFF: above the bias limit, never accepted.
uint32_t rand_all_ff()
{
  return 0xffffffffu;
}
// Bytes 0x00, 0x54, 0x55, 0xfe: hex digits 0, 4, 5, E.
uint32_t rand_edges()
{
  return 0xfe55'5400u;
}

// The generated-key charset: uppercase hex 0-9 A-F (Z-1003), 16 characters, all printable for the CLU (F-06).
void test_grenton_pass_charset()
{
  TEST_ASSERT_EQUAL_STRING("0123456789ABCDEF", settings::kGrentonPassChars);
}

// make_grenton_pass(): 8 uppercase hex characters, byte -> index mod 16 (every byte usable, no bias with 16
// symbols), the key validates.
void test_grenton_pass_generate()
{
  char key[9];
  s_rand_counter = 0;
  TEST_ASSERT_TRUE(settings::make_grenton_pass(rand_counter, key));
  TEST_ASSERT_EQUAL_UINT32(8, std::strlen(key));
  Settings s = defaults();
  std::memcpy(s.grenton_pass, key, sizeof key);
  TEST_ASSERT_TRUE(settings::validate(s).ok());
  TEST_ASSERT_TRUE(settings::make_grenton_pass(rand_edges, key));
  TEST_ASSERT_EQUAL_STRING("045E045E", key);
  TEST_ASSERT_TRUE(settings::make_grenton_pass(rand_all_ff, key));
  TEST_ASSERT_EQUAL_STRING("FFFFFFFF", key);
}

// ArduinoJson 7.3+ treats `const char[N]` as a literal and keeps only the pointer, so Settings fields must be
// copied into the document (the source may be temporary).
// to_json copies string values: modifying the source Settings after the call must not corrupt the document.
void test_json_copies_strings_from_temporary()
{
  JsonDocument doc;
  {
    Settings s = defaults();
    settings::to_json(s, doc.to<JsonObject>(), settings::Secrets::Include);
    std::memset(s.hostname, 'x', sizeof(s.hostname) - 1);
    std::memset(s.wifi_ssid, 'x', sizeof(s.wifi_ssid) - 1);
    std::memset(s.ntp_server, 'x', sizeof(s.ntp_server) - 1);
    std::memset(s.wifi_pass, 'x', sizeof(s.wifi_pass) - 1);
  }
  TEST_ASSERT_EQUAL_STRING("grenton-panel", doc["hostname"].as<const char *>());
  TEST_ASSERT_EQUAL_STRING("dom", doc["wifi_ssid"].as<const char *>());
  TEST_ASSERT_EQUAL_UINT32(0, doc["time_zone"].as<std::uint32_t>());
  TEST_ASSERT_EQUAL_STRING("pool.ntp.org", doc["ntp_server"].as<const char *>());
  TEST_ASSERT_EQUAL_STRING("haslo-wifi-123", doc["wifi_pass"].as<const char *>());
}

// IP settings: mode, static address validation, om_ip_* fields are documented and round-trip.
void test_ip_settings()
{
  Settings s = defaults();
  // The default mode is "clu" (D-06: OM may set an address at once)
  TEST_ASSERT_EQUAL_STRING("clu", s.ip_mode);
  TEST_ASSERT_EQUAL_STRING("", s.ip_addr);

  // Poprawny static IP
  JsonDocument doc;
  doc["ip_mode"] = "static";
  doc["ip_addr"] = "192.168.1.50";
  doc["ip_mask"] = "255.255.255.0";
  doc["ip_gw"] = "192.168.1.1";
  doc["ip_dns1"] = "8.8.8.8";
  Settings out;
  settings::ValidationResult r = settings::apply_web_json(s, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL_STRING("static", out.ip_mode);
  TEST_ASSERT_EQUAL_STRING("192.168.1.50", out.ip_addr);
  TEST_ASSERT_EQUAL_STRING("255.255.255.0", out.ip_mask);

  // Static z niepoprawnym IP
  doc["ip_addr"] = "999.1.1.1";
  r = settings::apply_web_json(s, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_EQUAL(Error::IpAddrInvalid, r.error);

  // Static z nieciągłą maską
  doc["ip_addr"] = "192.168.1.50";
  doc["ip_mask"] = "255.0.255.0";
  r = settings::apply_web_json(s, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_EQUAL(Error::IpMaskInvalid, r.error);

  // Niepoprawny tryb IP
  doc["ip_mode"] = "invalid";
  doc["ip_mask"] = "255.255.255.0";
  r = settings::apply_web_json(s, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_EQUAL(Error::IpModeInvalid, r.error);

  // Static bez maski - błąd IpMaskInvalid
  doc["ip_mode"] = "static";
  doc["ip_addr"] = "192.168.1.50";
  doc["ip_mask"] = "";
  doc["ip_gw"] = "";
  doc["ip_dns1"] = "";
  doc["ip_dns2"] = "";
  r = settings::apply_web_json(s, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_EQUAL(Error::IpMaskInvalid, r.error);

  // Removed mode "dhcp" with empty fields: accepted as "clu"
  doc["ip_mode"] = "dhcp";
  doc["ip_addr"] = "";
  doc["ip_mask"] = "";
  doc["ip_gw"] = "";
  doc["ip_dns1"] = "";
  doc["ip_dns2"] = "";
  r = settings::apply_web_json(s, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL_STRING("clu", out.ip_mode);

  // 0.0.0.0 jako ip_addr - błąd
  doc["ip_mode"] = "static";
  doc["ip_addr"] = "0.0.0.0";
  doc["ip_mask"] = "255.255.255.0";
  r = settings::apply_web_json(s, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_EQUAL(Error::IpAddrInvalid, r.error);

  // 255.255.255.255 jako ip_addr - błąd
  doc["ip_addr"] = "255.255.255.255";
  r = settings::apply_web_json(s, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_EQUAL(Error::IpAddrInvalid, r.error);

  // Zera wiodące (01.2.3.4) - błąd
  doc["ip_addr"] = "01.2.3.4";
  r = settings::apply_web_json(s, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_EQUAL(Error::IpAddrInvalid, r.error);

  // Zera wiodące w bramie - błąd
  doc["ip_addr"] = "192.168.1.50";
  doc["ip_mask"] = "255.255.255.0";
  doc["ip_gw"] = "01.2.3.4";
  r = settings::apply_web_json(s, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_EQUAL(Error::IpGwInvalid, r.error);

  // Zera wiodące w DNS - błąd
  doc["ip_gw"] = "192.168.1.1";
  doc["ip_dns1"] = "01.2.3.4";
  r = settings::apply_web_json(s, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_EQUAL(Error::IpDns1Invalid, r.error);
}

// The removed ip_mode "dhcp" (posted, patched or stored) becomes "clu" with the OM address cleared; an empty
// mode too.  A mode outside "clu" / "static" is rejected.
void test_ip_mode_dhcp()
{
  Settings out;
  TEST_ASSERT_TRUE(apply(R"({"ip_mode":"dhcp"})", out).ok());
  TEST_ASSERT_EQUAL_STRING("clu", out.ip_mode);
  TEST_ASSERT_TRUE(apply_stored(R"({"ip_mode":"dhcp","om_ip_addr":"10.77.12.101","om_ip_mask":"255.255.255.0",)"
                                R"("om_ip_gw":"10.77.12.1","om_ip_dns1":"10.77.12.1","om_ip_dns2":"8.8.8.8"})",
                                out)
                       .ok());
  TEST_ASSERT_EQUAL_STRING("clu", out.ip_mode);
  TEST_ASSERT_EQUAL_STRING("", out.om_ip_addr);
  TEST_ASSERT_EQUAL_STRING("", out.om_ip_mask);
  TEST_ASSERT_EQUAL_STRING("", out.om_ip_gw);
  TEST_ASSERT_EQUAL_STRING("", out.om_ip_dns1);
  TEST_ASSERT_EQUAL_STRING("", out.om_ip_dns2);
  TEST_ASSERT_TRUE(apply(R"({"ip_mode":""})", out).ok());
  TEST_ASSERT_EQUAL_STRING("clu", out.ip_mode);
  TEST_ASSERT_EQUAL(Error::IpModeInvalid, apply(R"({"ip_mode":"auto"})", out).error);
  // Pure function: "static" and "clu" stay.
  Settings s = defaults();
  std::snprintf(s.om_ip_addr, sizeof(s.om_ip_addr), "10.77.12.101");
  TEST_ASSERT_FALSE(settings::migrate_dhcp_mode(s));
  TEST_ASSERT_EQUAL_STRING("10.77.12.101", s.om_ip_addr);
  std::snprintf(s.ip_mode, sizeof(s.ip_mode), "dhcp");
  TEST_ASSERT_TRUE(settings::migrate_dhcp_mode(s));
  TEST_ASSERT_EQUAL_STRING("clu", s.ip_mode);
  TEST_ASSERT_EQUAL_STRING("", s.om_ip_addr);
}

// clear_om_address() empties every om_ip_* field and tells whether any was set.
void test_clear_om_address()
{
  Settings s = defaults();
  TEST_ASSERT_FALSE(settings::clear_om_address(s));
  std::snprintf(s.om_ip_dns2, sizeof(s.om_ip_dns2), "8.8.8.8");
  TEST_ASSERT_TRUE(settings::clear_om_address(s));
  TEST_ASSERT_EQUAL_STRING("", s.om_ip_dns2);
  std::snprintf(s.om_ip_addr, sizeof(s.om_ip_addr), "10.77.12.101");
  std::snprintf(s.om_ip_mask, sizeof(s.om_ip_mask), "255.255.255.0");
  std::snprintf(s.om_ip_gw, sizeof(s.om_ip_gw), "10.77.12.1");
  std::snprintf(s.om_ip_dns1, sizeof(s.om_ip_dns1), "10.77.12.1");
  TEST_ASSERT_TRUE(settings::clear_om_address(s));
  TEST_ASSERT_EQUAL_STRING("", s.om_ip_addr);
  TEST_ASSERT_EQUAL_STRING("", s.om_ip_mask);
  TEST_ASSERT_EQUAL_STRING("", s.om_ip_gw);
  TEST_ASSERT_EQUAL_STRING("", s.om_ip_dns1);
  TEST_ASSERT_TRUE(settings::effective_ip(s).dhcp);
}

// ip_mode "static" requires ip_addr and ip_mask; ip_addr alone is rejected.
void test_ip_mode_static_requires_addr_and_mask()
{
  Settings out;
  // Brak adresu → błąd
  TEST_ASSERT_EQUAL(settings::Error::IpAddrInvalid, apply_web(R"({"ip_mode":"static"})", out).error);
  // Brak maski → błąd
  TEST_ASSERT_EQUAL(settings::Error::IpMaskInvalid,
    apply_web(R"({"ip_mode":"static","ip_addr":"192.168.1.10"})", out).error);
  // Poprawny static
  TEST_ASSERT_TRUE(apply_web(R"({"ip_mode":"static","ip_addr":"192.168.1.10","ip_mask":"255.255.255.0"})", out).ok());
  TEST_ASSERT_EQUAL_STRING("static", out.ip_mode);
}

// ip_mode "clu" without om_ip_* is valid (DHCP until OM assigns).
void test_ip_mode_grenton_no_addr_is_valid()
{
  Settings out;
  // Tryb grenton bez adresu = działa jak DHCP, jest poprawny
  TEST_ASSERT_TRUE(apply(R"({"ip_mode":"clu"})", out).ok());
  TEST_ASSERT_EQUAL_STRING("clu", out.ip_mode);
  TEST_ASSERT_EQUAL_STRING("", out.om_ip_addr);
}

// ip_mode "clu" with all om_ip_* fields is valid.
void test_ip_mode_grenton_with_addr_valid()
{
  Settings out;
  TEST_ASSERT_TRUE(apply(
    R"({"ip_mode":"clu","om_ip_addr":"10.77.12.100","om_ip_mask":"255.255.255.0","om_ip_gw":"10.77.12.1"})",
    out).ok());
  TEST_ASSERT_EQUAL_STRING("clu", out.ip_mode);
  TEST_ASSERT_EQUAL_STRING("10.77.12.100", out.om_ip_addr);
  TEST_ASSERT_EQUAL_STRING("255.255.255.0", out.om_ip_mask);
}

// ip_mode "clu" with om_ip_addr but a non-contiguous mask is rejected.
void test_ip_mode_grenton_bad_mask_rejected()
{
  Settings out;
  // Nieciągła maska w om_ip_mask
  auto r = apply(R"({"ip_mode":"clu","om_ip_addr":"10.77.12.100","om_ip_mask":"255.0.255.0"})", out);
  TEST_ASSERT_EQUAL(settings::Error::OmIpMaskInvalid, r.error);
  TEST_ASSERT_EQUAL_STRING("om_ip_mask", r.field);
}

// ip_mode "clu" rejects om_ip_addr of 0.0.0.0 (not a valid host address).
void test_ip_mode_grenton_zero_addr_rejected()
{
  Settings out;
  // 0.0.0.0 jako om_ip_addr
  auto r = apply(R"({"ip_mode":"clu","om_ip_addr":"0.0.0.0","om_ip_mask":"255.255.255.0"})", out);
  TEST_ASSERT_EQUAL(settings::Error::OmIpAddrInvalid, r.error);
}

// Settings from v0.1.81 (no om_ip_addr key, ip_mode static) are migrated to grenton mode.
void test_migration_0_1_81_static_migrates_to_grenton()
{
  // JSON z 0.1.81: tryb "static", adresy w ip_*, brak jakichkolwiek kluczy om_*
  Settings out;
  const char *json_0_1_81 =
      R"({"ip_mode":"static","ip_addr":"10.77.12.100","ip_mask":"255.255.255.0",)"
      R"("ip_gw":"10.77.12.1","ip_dns1":"8.8.8.8"})";
  TEST_ASSERT_TRUE(apply_stored(json_0_1_81, out).ok());
  // Po migracji tryb zmieniony na "clu", adres przepisany do om_*, a ip_* wyczyszczone
  TEST_ASSERT_EQUAL_STRING("clu", out.ip_mode);
  TEST_ASSERT_EQUAL_STRING("10.77.12.100", out.om_ip_addr);
  TEST_ASSERT_EQUAL_STRING("255.255.255.0", out.om_ip_mask);
  TEST_ASSERT_EQUAL_STRING("10.77.12.1", out.om_ip_gw);
  TEST_ASSERT_EQUAL_STRING("8.8.8.8", out.om_ip_dns1);
  TEST_ASSERT_EQUAL_STRING("", out.ip_addr);
  TEST_ASSERT_EQUAL_STRING("", out.ip_mask);
  TEST_ASSERT_EQUAL_STRING("", out.ip_gw);
  TEST_ASSERT_EQUAL_STRING("", out.ip_dns1);
}

// Settings from v0.1.82 with ip_mode "static" and om_ip_addr key stay static.
void test_migration_0_1_82_static_stays_static()
{
  // JSON z 0.1.82: tryb "static", adresy w ip_*, klucze om_* obecne ale puste
  Settings out;
  const char *json_0_1_82 =
      R"({"ip_mode":"static","ip_addr":"192.168.1.50","ip_mask":"255.255.255.0","ip_gw":"192.168.1.1",)"
      R"("om_ip_addr":"","om_ip_mask":"","om_ip_gw":"","om_ip_dns1":"","om_ip_dns2":""})";
  TEST_ASSERT_TRUE(apply_stored(json_0_1_82, out).ok());
  // Tryb pozostaje "static", ip_* zachowane, om_* puste
  TEST_ASSERT_EQUAL_STRING("static", out.ip_mode);
  TEST_ASSERT_EQUAL_STRING("192.168.1.50", out.ip_addr);
  TEST_ASSERT_EQUAL_STRING("255.255.255.0", out.ip_mask);
  TEST_ASSERT_EQUAL_STRING("192.168.1.1", out.ip_gw);
  TEST_ASSERT_EQUAL_STRING("", out.om_ip_addr);
}

// Settings from v0.1.82 with ip_mode "clu" and om_ip_addr stay in grenton mode.
void test_migration_0_1_82_grenton_stays_grenton()
{
  // JSON z 0.1.82 w trybie "clu" z adresem z OM
  Settings out;
  const char *json_grenton =
      R"({"ip_mode":"clu","ip_addr":"","ip_mask":"",)"
      R"("om_ip_addr":"10.77.12.200","om_ip_mask":"255.255.255.0","om_ip_gw":"10.77.12.1"})";
  TEST_ASSERT_TRUE(apply_stored(json_grenton, out).ok());
  TEST_ASSERT_EQUAL_STRING("clu", out.ip_mode);
  TEST_ASSERT_EQUAL_STRING("10.77.12.200", out.om_ip_addr);
  TEST_ASSERT_EQUAL_STRING("255.255.255.0", out.om_ip_mask);
  TEST_ASSERT_EQUAL_STRING("10.77.12.1", out.om_ip_gw);
  TEST_ASSERT_EQUAL_STRING("", out.ip_addr);
}

// A partial update that changes only time_zone keeps ip_mode "static" with its address.
void test_partial_ip_mode_static_keeps_static_addr()
{
  // Ekran panelu: zmiana częściowa {"ip_mode":"static"} na bazie DHCP z zapisanym adresem stałym,
  // Object Manager nie nadał adresu – nie może to wyglądać na zapis z 0.1.81
  Settings base = defaults();
  std::snprintf(base.ip_mode, sizeof(base.ip_mode), "clu");
  std::snprintf(base.ip_addr, sizeof(base.ip_addr), "192.168.1.50");
  std::snprintf(base.ip_mask, sizeof(base.ip_mask), "255.255.255.0");
  std::snprintf(base.ip_gw, sizeof(base.ip_gw), "192.168.1.1");
  JsonDocument doc;
  deserializeJson(doc, R"({"ip_mode":"static"})");
  Settings out;
  TEST_ASSERT_TRUE(settings::apply_json(base, doc.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_EQUAL_STRING("static", out.ip_mode);
  TEST_ASSERT_EQUAL_STRING("192.168.1.50", out.ip_addr);
  TEST_ASSERT_EQUAL_STRING("255.255.255.0", out.ip_mask);
  TEST_ASSERT_EQUAL_STRING("192.168.1.1", out.ip_gw);
  TEST_ASSERT_EQUAL_STRING("", out.om_ip_addr);
}

// A partial update that changes only time_zone keeps other fields (including ip_mode) unchanged.
void test_partial_time_zone_keeps_static_mode()
{
  // Czas z Object Managera (OnInit): zmiana częściowa bez "om_ip_addr" na bazie trybu "static"
  Settings base = defaults();
  std::snprintf(base.ip_mode, sizeof(base.ip_mode), "static");
  std::snprintf(base.ip_addr, sizeof(base.ip_addr), "192.168.1.50");
  std::snprintf(base.ip_mask, sizeof(base.ip_mask), "255.255.255.0");
  JsonDocument doc;
  deserializeJson(doc, R"({"time_zone":1})");
  Settings out;
  TEST_ASSERT_TRUE(settings::apply_json(base, doc.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_EQUAL_STRING("static", out.ip_mode);
  TEST_ASSERT_EQUAL_STRING("192.168.1.50", out.ip_addr);
  TEST_ASSERT_EQUAL_STRING("255.255.255.0", out.ip_mask);
  TEST_ASSERT_EQUAL_STRING("", out.om_ip_addr);
}

// apply_web_json ignores om_ip_* keys (those fields are read-only from the web form).
void test_apply_web_json_ignores_om_ip_fields()
{
  Settings base = defaults();
  std::snprintf(base.om_ip_addr, sizeof(base.om_ip_addr), "10.77.12.77");
  std::snprintf(base.om_ip_mask, sizeof(base.om_ip_mask), "255.255.255.0");

  JsonDocument doc;
  deserializeJson(doc, R"({"hostname":"nowy-panel","om_ip_addr":"1.2.3.4","om_ip_mask":"255.0.0.0"})");
  Settings out;
  const auto r = settings::apply_web_json(base, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL_STRING("nowy-panel", out.hostname);
  // om_ip_* pozostają nienaruszone z base
  TEST_ASSERT_EQUAL_STRING("10.77.12.77", out.om_ip_addr);
  TEST_ASSERT_EQUAL_STRING("255.255.255.0", out.om_ip_mask);
}

// apply_web_json updates user-editable fields (hostname, ip_mode, etc.) normally.
void test_apply_web_json_updates_user_fields()
{
  Settings base = defaults();
  JsonDocument doc;
  deserializeJson(doc, R"({"ip_mode":"static","ip_addr":"192.168.1.15","ip_mask":"255.255.255.0"})");
  Settings out;
  const auto r = settings::apply_web_json(base, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL_STRING("static", out.ip_mode);
  TEST_ASSERT_EQUAL_STRING("192.168.1.15", out.ip_addr);
  TEST_ASSERT_EQUAL_STRING("255.255.255.0", out.ip_mask);
}

// evaluate_ip_mode_choice: 0 = Grenton (always allowed, clears the OM address), 1 = static (requires ip_addr),
// anything else rejected.
void test_ui_ip_mode_choice()
{
  Settings s = defaults();
  auto d0 = settings::evaluate_ip_mode_choice(0, s);
  TEST_ASSERT_TRUE(d0.allowed);
  TEST_ASSERT_EQUAL_STRING("clu", d0.mode);
  TEST_ASSERT_TRUE(d0.clear_om);

  s.ip_addr[0] = '\0';
  auto d1_empty = settings::evaluate_ip_mode_choice(1, s);
  TEST_ASSERT_FALSE(d1_empty.allowed);
  TEST_ASSERT_NOT_NULL(d1_empty.error_msg_pl);

  std::snprintf(s.ip_addr, sizeof(s.ip_addr), "192.168.1.10");
  auto d1_filled = settings::evaluate_ip_mode_choice(1, s);
  TEST_ASSERT_TRUE(d1_filled.allowed);
  TEST_ASSERT_EQUAL_STRING("static", d1_filled.mode);
  TEST_ASSERT_FALSE(d1_filled.clear_om);

  // Index 2 (the old „Z Grentona”) no longer exists.
  TEST_ASSERT_FALSE(settings::evaluate_ip_mode_choice(2, s).allowed);
  TEST_ASSERT_FALSE(settings::evaluate_ip_mode_choice(99, s).allowed);
}

// ipv4_valid octet classes: leading zero, 256, empty octet, 3 and 5 octets, trailing dot, other characters.
void test_ipv4_valid_octet_classes()
{
  using settings::Ipv4Check;
  TEST_ASSERT_TRUE(settings::ipv4_valid("1.02.3.4", Ipv4Check::Basic));
  TEST_ASSERT_FALSE(settings::ipv4_valid("1.02.3.4", Ipv4Check::StrictGwDns));
  TEST_ASSERT_FALSE(settings::ipv4_valid("1.2.3.04", Ipv4Check::StrictAddr));
  TEST_ASSERT_TRUE(settings::ipv4_valid("1.0.3.0", Ipv4Check::StrictGwDns));
  TEST_ASSERT_TRUE(settings::ipv4_valid("1.2.3.255", Ipv4Check::Basic));
  TEST_ASSERT_FALSE(settings::ipv4_valid("1.2.3.256", Ipv4Check::Basic));
  TEST_ASSERT_FALSE(settings::ipv4_valid("256.2.3.4", Ipv4Check::Basic));
  TEST_ASSERT_FALSE(settings::ipv4_valid("1..3.4", Ipv4Check::Basic));
  TEST_ASSERT_FALSE(settings::ipv4_valid(".1.2.3", Ipv4Check::Basic));
  TEST_ASSERT_FALSE(settings::ipv4_valid("1.2.3", Ipv4Check::Basic));
  TEST_ASSERT_FALSE(settings::ipv4_valid("1.2.3.4.5", Ipv4Check::Basic));
  TEST_ASSERT_FALSE(settings::ipv4_valid("1.2.3.4.", Ipv4Check::Basic));
  TEST_ASSERT_FALSE(settings::ipv4_valid("1.2.3.4 ", Ipv4Check::Basic));
  TEST_ASSERT_FALSE(settings::ipv4_valid("1.2.x.4", Ipv4Check::Basic));
  TEST_ASSERT_FALSE(settings::ipv4_valid("", Ipv4Check::Basic, false));
  TEST_ASSERT_TRUE(settings::ipv4_valid("", Ipv4Check::Basic, true));
  TEST_ASSERT_TRUE(settings::ipv4_valid(nullptr, Ipv4Check::Basic, true));
}

// parse_ipv4, ipv4_valid and ipv4_mask_valid cover the format edge cases.
void test_parse_ipv4_and_validators()
{
  uint32_t ip = 0;
  TEST_ASSERT_TRUE(settings::parse_ipv4("10.77.12.1", ip));
  TEST_ASSERT_EQUAL_HEX32(0x0a4D0c01u, ip);

  TEST_ASSERT_FALSE(settings::parse_ipv4("10.77.12.300", ip));
  TEST_ASSERT_FALSE(settings::parse_ipv4("invalid", ip));

  // StrictAddr
  TEST_ASSERT_TRUE(settings::ipv4_valid("10.77.0.255", settings::Ipv4Check::StrictAddr));
  TEST_ASSERT_FALSE(settings::ipv4_valid("0.0.0.0", settings::Ipv4Check::StrictAddr));
  TEST_ASSERT_FALSE(settings::ipv4_valid("255.255.255.255", settings::Ipv4Check::StrictAddr));
  TEST_ASSERT_FALSE(settings::ipv4_valid("01.02.03.04", settings::Ipv4Check::StrictAddr));

  // Masks
  TEST_ASSERT_TRUE(settings::ipv4_mask_valid("255.255.255.0"));
  TEST_ASSERT_TRUE(settings::ipv4_mask_valid("255.255.0.0"));
  TEST_ASSERT_FALSE(settings::ipv4_mask_valid("255.0.255.0"));
  TEST_ASSERT_FALSE(settings::ipv4_mask_valid("0.0.0.0"));
}

// The default mode is "clu" (without an OM address it works as DHCP)
void test_default_ip_mode_is_grenton()
{
  Settings s = defaults();
  TEST_ASSERT_EQUAL_STRING("clu", s.ip_mode);
  TEST_ASSERT_EQUAL_STRING("", s.om_ip_addr);
}

// effective_ip: static mode without an address → DHCP
void test_effective_ip_dhcp()
{
  Settings s = defaults();
  std::strncpy(s.ip_mode, "static", sizeof(s.ip_mode) - 1);
  const settings::EffectiveIp eff = settings::effective_ip(s);
  TEST_ASSERT_TRUE(eff.dhcp);
  TEST_ASSERT_EQUAL_STRING("", eff.addr);
}

// effective_ip: tryb grenton bez adresu → DHCP
void test_effective_ip_grenton_no_addr()
{
  Settings s = defaults();
  std::snprintf(s.ip_mode, sizeof(s.ip_mode), "clu");
  s.om_ip_addr[0] = '\0';
  const settings::EffectiveIp eff = settings::effective_ip(s);
  TEST_ASSERT_TRUE(eff.dhcp);
}

// effective_ip: tryb grenton z adresem → statyczny z polami om_*
void test_effective_ip_grenton_with_addr()
{
  Settings s = defaults();
  std::snprintf(s.ip_mode, sizeof(s.ip_mode), "clu");
  std::strncpy(s.om_ip_addr, "10.77.12.100", sizeof(s.om_ip_addr) - 1);
  std::strncpy(s.om_ip_mask, "255.255.255.0", sizeof(s.om_ip_mask) - 1);
  std::strncpy(s.om_ip_gw, "10.77.12.1", sizeof(s.om_ip_gw) - 1);
  std::strncpy(s.om_ip_dns1, "8.8.8.8", sizeof(s.om_ip_dns1) - 1);
  const settings::EffectiveIp eff = settings::effective_ip(s);
  TEST_ASSERT_FALSE(eff.dhcp);
  TEST_ASSERT_EQUAL_STRING("10.77.12.100", eff.addr);
  TEST_ASSERT_EQUAL_STRING("255.255.255.0", eff.mask);
  TEST_ASSERT_EQUAL_STRING("10.77.12.1", eff.gw);
  TEST_ASSERT_EQUAL_STRING("8.8.8.8", eff.dns1);
  TEST_ASSERT_EQUAL_STRING("", eff.dns2);
}

// effective_ip: tryb static → statyczny z polami ip_*
void test_effective_ip_static()
{
  Settings s = defaults();
  std::strncpy(s.ip_mode, "static", sizeof(s.ip_mode) - 1);
  std::strncpy(s.ip_addr, "192.168.1.10", sizeof(s.ip_addr) - 1);
  std::strncpy(s.ip_mask, "255.255.255.0", sizeof(s.ip_mask) - 1);
  std::strncpy(s.ip_gw, "192.168.1.1", sizeof(s.ip_gw) - 1);
  const settings::EffectiveIp eff = settings::effective_ip(s);
  TEST_ASSERT_FALSE(eff.dhcp);
  TEST_ASSERT_EQUAL_STRING("192.168.1.10", eff.addr);
}

// effective_ip: pusty dns2 daje puste, nie "0.0.0.0"
void test_effective_ip_empty_dns2_stays_empty()
{
  Settings s = defaults();
  std::snprintf(s.ip_mode, sizeof(s.ip_mode), "clu");
  std::strncpy(s.om_ip_addr, "10.0.0.1", sizeof(s.om_ip_addr) - 1);
  std::strncpy(s.om_ip_mask, "255.255.255.0", sizeof(s.om_ip_mask) - 1);
  // dns2 celowo puste
  s.om_ip_dns2[0] = '\0';
  const settings::EffectiveIp eff = settings::effective_ip(s);
  TEST_ASSERT_FALSE(eff.dhcp);
  TEST_ASSERT_EQUAL_STRING("", eff.dns2);
}

// screen_mode default is "smartpanel".
void test_screen_mode_default_is_smartpanel()
{
  const Settings s = defaults();
  TEST_ASSERT_EQUAL_STRING("smartpanel", s.screen_mode);
}

// smartpanel_skin default is "leather".
void test_smartpanel_skin_default_is_leather()
{
  const Settings s = defaults();
  TEST_ASSERT_EQUAL_STRING("leather", s.smartpanel_skin);
}

// screen_mode can be set to "service".
void test_screen_mode_service_is_valid()
{
  Settings out;
  const auto r = apply(R"({"screen_mode":"service"})", out);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL_STRING("service", out.screen_mode);
}

// screen_mode rejects an invalid value; output stays on default.
void test_screen_mode_invalid_is_rejected()
{
  Settings out;
  const auto r = apply(R"({"screen_mode":"bad"})", out);
  assert_error(Error::ScreenModeInvalid, r);
  TEST_ASSERT_EQUAL_STRING("screen_mode", r.field);
  // output left untouched (apply_json contract: unchanged on error)
  TEST_ASSERT_EQUAL_STRING("smartpanel", defaults().screen_mode);
}

// smartpanel_skin accepts every skin id of the table (seven since 0.3.3).
void test_smartpanel_skin_valid_ids()
{
  for (int i = 0; i < smartpanel_skins::kSkinCount; ++i)
  {
    const char *id = smartpanel_skins::kSkins[i].id;
    char json[64];
    std::snprintf(json, sizeof(json), R"({"smartpanel_skin":"%s"})", id);
    Settings out;
    const auto r = apply(json, out);
    TEST_ASSERT_TRUE_MESSAGE(r.ok(), id);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(id, out.smartpanel_skin, id);
  }
}

// smartpanel_skin rejects an unknown id; output stays on default.
void test_smartpanel_skin_invalid_is_rejected()
{
  Settings out;
  const auto r = apply(R"({"smartpanel_skin":"bad-skin"})", out);
  assert_error(Error::SmartpanelSkinInvalid, r);
  TEST_ASSERT_EQUAL_STRING("smartpanel_skin", r.field);

  // Assert "wood" fails specifically (Z-122 requirement)
  const auto r2 = apply(R"({"smartpanel_skin":"wood"})", out);
  assert_error(Error::SmartpanelSkinInvalid, r2);
  TEST_ASSERT_EQUAL_STRING("smartpanel_skin", r2.field);
}

// The seven skin ids of 0.3.3 are all accepted by validation, and the removed "light-wood" is not.
void test_smartpanel_skin_ids_0_3_3()
{
  const char *ids[] = {"black", "carbon", "concrete", "dark-wood", "leather", "titanium", "white"};
  TEST_ASSERT_EQUAL_INT(7, smartpanel_skins::kSkinCount);
  for (const char *id : ids)
  {
    char json[64];
    std::snprintf(json, sizeof(json), R"({"smartpanel_skin":"%s"})", id);
    Settings out;
    TEST_ASSERT_TRUE_MESSAGE(apply(json, out).ok(), id);
  }
  Settings out;
  const auto r = apply(R"({"smartpanel_skin":"light-wood"})", out);
  assert_error(Error::SmartpanelSkinInvalid, r);
  TEST_ASSERT_EQUAL_STRING("smartpanel_skin", r.field);
}

// The validation message names every current skin id and no longer "light-wood".
void test_smartpanel_skin_message_lists_ids()
{
  const char *msg = settings::error_message(Error::SmartpanelSkinInvalid);
  TEST_ASSERT_EQUAL_STRING("wygląd SmartPanel: leather, dark-wood, carbon, concrete, titanium, black lub white", msg);
  for (int i = 0; i < smartpanel_skins::kSkinCount; ++i)
  {
    TEST_ASSERT_NOT_NULL_MESSAGE(std::strstr(msg, smartpanel_skins::kSkins[i].id), smartpanel_skins::kSkins[i].id);
  }
  TEST_ASSERT_NULL(std::strstr(msg, "light-wood"));
}

// Stored settings with the removed skin "light-wood": the load succeeds, the skin becomes the default (leather),
// the other stored fields stay, and the caller is told the skin was replaced.
void test_smartpanel_skin_stored_light_wood_falls_back()
{
  JsonDocument doc;
  deserializeJson(doc, R"({"smartpanel_skin":"light-wood","screen_mode":"service","screen_off_s":300})");
  Settings out;
  bool replaced = false;
  const auto r = settings::apply_stored_json(defaults(), doc.as<JsonObjectConst>(), out, &replaced);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_TRUE(replaced);
  TEST_ASSERT_EQUAL_STRING("leather", out.smartpanel_skin);
  TEST_ASSERT_EQUAL_STRING("service", out.screen_mode);
  TEST_ASSERT_EQUAL_UINT32(300u, out.screen_off_s);
  // Without the out-parameter the fallback still happens.
  Settings out2;
  TEST_ASSERT_TRUE(apply_stored(R"({"smartpanel_skin":"light-wood"})", out2).ok());
  TEST_ASSERT_EQUAL_STRING("leather", out2.smartpanel_skin);
}

// A Wi-Fi network change clears the OM address (web form and API patch), so „grenton” takes DHCP; the same network
// or stored settings keep it.
void test_network_change_in_grenton_mode_goes_dhcp()
{
  Settings base = defaults();
  JsonDocument doc;
  deserializeJson(doc, R"({"ip_mode":"clu","om_ip_addr":"10.77.12.101","om_ip_mask":"255.255.255.0",)"
                       R"("om_ip_gw":"10.77.12.254"})");
  TEST_ASSERT_TRUE(settings::apply_json(base, doc.as<JsonObjectConst>(), base).ok());
  Settings out;
  deserializeJson(doc, R"({"wifi_ssid":"inna-siec","wifi_pass":"haslo-inne-123"})");
  TEST_ASSERT_TRUE(settings::apply_json(base, doc.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_EQUAL_STRING("clu", out.ip_mode);
  TEST_ASSERT_EQUAL_STRING("", out.om_ip_addr);
  TEST_ASSERT_EQUAL_STRING("", out.om_ip_mask);
  TEST_ASSERT_EQUAL_STRING("", out.om_ip_gw);
  TEST_ASSERT_TRUE(settings::effective_ip(out).dhcp);
  // The web form sends the whole group, ip_mode included: the address is cleared too.
  deserializeJson(doc, R"({"wifi_ssid":"inna-siec","ip_mode":"clu"})");
  TEST_ASSERT_TRUE(settings::apply_web_json(base, doc.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_EQUAL_STRING("", out.om_ip_addr);
  // Same network: address kept.
  deserializeJson(doc, R"({"hostname":"kuchnia"})");
  TEST_ASSERT_TRUE(settings::apply_json(base, doc.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_EQUAL_STRING("10.77.12.101", out.om_ip_addr);
  // `out` may be the same object as `base`.
  Settings same = base;
  deserializeJson(doc, R"({"wifi_ssid":"inna-siec"})");
  TEST_ASSERT_TRUE(settings::apply_json(same, doc.as<JsonObjectConst>(), same).ok());
  TEST_ASSERT_EQUAL_STRING("", same.om_ip_addr);
  TEST_ASSERT_EQUAL_STRING("inna-siec", same.wifi_ssid);
  // Stored settings: never cleared.
  deserializeJson(doc, R"({"ip_mode":"clu","wifi_ssid":"inna-siec"})");
  TEST_ASSERT_TRUE(settings::apply_stored_json(base, doc.as<JsonObjectConst>(), out, nullptr).ok());
  TEST_ASSERT_EQUAL_STRING("10.77.12.101", out.om_ip_addr);
}

// A stored hostname of firmware up to 0.3.5 is kept as it is since 0.10.0 (the old factory-name migration was removed
// with the trademark word, op. 2026-11-05): a stored name is user data.
void test_stored_old_default_hostname_kept()
{
  const settings::Seed seed{"panel", "dom", "haslo-wifi-123", 0, "pool.ntp.org"};
  const Settings base = settings::make_defaults(seed);
  JsonDocument doc;
  deserializeJson(doc, R"({"hostname":"grenton-panel","screen_off_s":300})");
  Settings out;
  TEST_ASSERT_TRUE(settings::apply_stored_json(base, doc.as<JsonObjectConst>(), out, nullptr).ok());
  TEST_ASSERT_EQUAL_STRING("grenton-panel", out.hostname);
  TEST_ASSERT_EQUAL_UINT32(300u, out.screen_off_s);
}

// rename_legacy_names(): the three CLU keys of firmware up to 0.9.x move to their new names with their values, the
// old keys are gone, the old address mode becomes "clu"; a second call finds nothing (op. 2026-11-05).
void test_rename_legacy_names_moves_values()
{
  JsonDocument doc;
  deserializeJson(doc, R"({"grenton_sn":16909060,"grenton_pass":"TestKey!","grenton_identity":"gate-modbus",)"
                       R"("ip_mode":"grenton","hostname":"kuchnia"})");
  TEST_ASSERT_TRUE(settings::rename_legacy_names(doc.as<JsonObject>()));
  std::string json;
  serializeJson(doc, json);
  TEST_ASSERT_EQUAL_STRING(R"({"ip_mode":"clu","hostname":"kuchnia","clu_sn":16909060,"clu_pass":"TestKey!",)"
                           R"("clu_identity":"gate-modbus"})",
                           json.c_str());
  TEST_ASSERT_FALSE(settings::rename_legacy_names(doc.as<JsonObject>()));
}

// A new key already present wins over the old one, which is removed anyway.
void test_rename_legacy_names_new_key_wins()
{
  JsonDocument doc;
  deserializeJson(doc, R"({"clu_sn":5,"grenton_sn":7})");
  TEST_ASSERT_TRUE(settings::rename_legacy_names(doc.as<JsonObject>()));
  std::string json;
  serializeJson(doc, json);
  TEST_ASSERT_EQUAL_STRING(R"({"clu_sn":5})", json.c_str());
}

// Nothing to rename: current names, "static" mode, a null old key, an empty object and a non-object leave the
// document as it is and return false.
void test_rename_legacy_names_nothing_to_rename()
{
  JsonDocument doc;
  deserializeJson(doc, R"({"clu_sn":5,"ip_mode":"static"})");
  TEST_ASSERT_FALSE(settings::rename_legacy_names(doc.as<JsonObject>()));
  deserializeJson(doc, R"({"grenton_sn":null,"ip_mode":"clu"})");
  TEST_ASSERT_FALSE(settings::rename_legacy_names(doc.as<JsonObject>()));
  deserializeJson(doc, "{}");
  TEST_ASSERT_FALSE(settings::rename_legacy_names(doc.as<JsonObject>()));
  deserializeJson(doc, "[1]");
  TEST_ASSERT_FALSE(settings::rename_legacy_names(doc.as<JsonObject>()));
  deserializeJson(doc, R"({"ip_mode":5})");
  TEST_ASSERT_FALSE(settings::rename_legacy_names(doc.as<JsonObject>()));
}

// Migration round trip: a stored record of 0.9.x is renamed, loaded and saved (to_json with secrets); a fresh load
// of the saved record keeps serial number, Secret Key, identity and mode, and the saved record has no old key.
void test_rename_legacy_names_round_trip()
{
  JsonDocument stored;
  deserializeJson(stored, R"({"grenton_sn":16909060,"grenton_pass":"TestKey!","grenton_identity":"clu",)"
                          R"("ip_mode":"grenton","om_ip_addr":"10.77.12.101","om_ip_mask":"255.255.255.0"})");
  TEST_ASSERT_TRUE(settings::rename_legacy_names(stored.as<JsonObject>()));
  const Settings base = defaults();
  Settings loaded;
  TEST_ASSERT_TRUE(settings::apply_stored_json(base, stored.as<JsonObjectConst>(), loaded, nullptr).ok());
  JsonDocument saved;
  settings::to_json(loaded, saved.to<JsonObject>(), settings::Secrets::Include);
  for (JsonPairConst kv : saved.as<JsonObjectConst>())
  {
    TEST_ASSERT_TRUE_MESSAGE(std::strncmp(kv.key().c_str(), "grenton", 7) != 0, kv.key().c_str());
  }
  TEST_ASSERT_FALSE(settings::rename_legacy_names(saved.as<JsonObject>()));
  Settings fresh;
  TEST_ASSERT_TRUE(settings::apply_stored_json(base, saved.as<JsonObjectConst>(), fresh, nullptr).ok());
  TEST_ASSERT_EQUAL_UINT32(16909060u, fresh.grenton_sn);
  TEST_ASSERT_EQUAL_STRING("TestKey!", fresh.grenton_pass);
  TEST_ASSERT_EQUAL_STRING("clu", fresh.ip_mode);
  TEST_ASSERT_EQUAL_STRING("10.77.12.101", fresh.om_ip_addr);
  TEST_ASSERT_FALSE(settings::identity_is_gate(fresh));
}

// Stored settings with a current skin keep it and report no replacement.
void test_smartpanel_skin_stored_valid_kept()
{
  JsonDocument doc;
  deserializeJson(doc, R"({"smartpanel_skin":"carbon"})");
  Settings out;
  bool replaced = true;
  TEST_ASSERT_TRUE(settings::apply_stored_json(defaults(), doc.as<JsonObjectConst>(), out, &replaced).ok());
  TEST_ASSERT_FALSE(replaced);
  TEST_ASSERT_EQUAL_STRING("carbon", out.smartpanel_skin);
}

// screen_mode and smartpanel_skin round-trip through to_json/apply_json.
void test_screen_settings_round_trip()
{
  Settings s = defaults();
  std::strncpy(s.screen_mode, "service", sizeof(s.screen_mode) - 1);
  std::strncpy(s.smartpanel_skin, "dark-wood", sizeof(s.smartpanel_skin) - 1);

  JsonDocument doc;
  settings::to_json(s, doc.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_EQUAL_STRING("service", doc["screen_mode"].as<const char *>());
  TEST_ASSERT_EQUAL_STRING("dark-wood", doc["smartpanel_skin"].as<const char *>());

  Settings out;
  const auto r = settings::apply_json(defaults(), doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL_STRING("service", out.screen_mode);
  TEST_ASSERT_EQUAL_STRING("dark-wood", out.smartpanel_skin);
}

// cpu_clock default is "auto" since 2.0.0 (Z-1012, op. 2026-12-02), with the current default revision.
void test_cpu_clock_default_is_auto()
{
  TEST_ASSERT_EQUAL_STRING("auto", defaults().cpu_clock);
  TEST_ASSERT_EQUAL_UINT8(settings::kCpuClockRev, defaults().cpu_clock_rev);
}

// Z-1012: a stored record from before 2.0.0 (no revision) with "240" moves to "auto" once.
void test_cpu_clock_stored_240_moves_to_auto()
{
  Settings out;
  TEST_ASSERT_TRUE(apply_stored(R"({"cpu_clock":"240"})", out).ok());
  TEST_ASSERT_EQUAL_STRING("auto", out.cpu_clock);
  TEST_ASSERT_EQUAL_UINT8(settings::kCpuClockRev, out.cpu_clock_rev);
}

// Z-1012: an old record with another clock keeps it; a record with the revision keeps a chosen "240".
void test_cpu_clock_migration_keeps_choices()
{
  Settings out;
  TEST_ASSERT_TRUE(apply_stored(R"({"cpu_clock":"160"})", out).ok());
  TEST_ASSERT_EQUAL_STRING("160", out.cpu_clock);
  TEST_ASSERT_TRUE(apply_stored(R"({"cpu_clock":"240","cpu_clock_rev":1})", out).ok());
  TEST_ASSERT_EQUAL_STRING("240", out.cpu_clock);
  TEST_ASSERT_FALSE(settings::migrate_cpu_clock(out));
}

// Z-1012: the revision is stored (Secrets::Include) and never sent to the API (Secrets::Omit).
void test_cpu_clock_rev_stored_only()
{
  JsonDocument stored;
  settings::to_json(defaults(), stored.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_EQUAL_UINT8(settings::kCpuClockRev, stored["cpu_clock_rev"].as<uint8_t>());
  JsonDocument api;
  settings::to_json(defaults(), api.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_TRUE(api["cpu_clock_rev"].isNull());
}

// cpu_clock accepts exactly "80", "160", "240" and "auto".
void test_cpu_clock_accepts_every_value()
{
  const char *const values[] = {"80", "160", "240", "auto"};
  for (const char *v : values)
  {
    JsonDocument doc;
    doc["cpu_clock"] = v;
    Settings out;
    const auto r = settings::apply_json(defaults(), doc.as<JsonObjectConst>(), out);
    TEST_ASSERT_TRUE_MESSAGE(r.ok(), v);
    TEST_ASSERT_EQUAL_STRING(v, out.cpu_clock);
  }
}

// cpu_clock rejects other texts (empty, other clock, upper case) with its field and message.
void test_cpu_clock_rejects_other_values()
{
  const char *const values[] = {"", "120", "AUTO", "24"};
  for (const char *v : values)
  {
    JsonDocument doc;
    doc["cpu_clock"] = v;
    Settings out;
    const auto r = settings::apply_json(defaults(), doc.as<JsonObjectConst>(), out);
    assert_error(Error::CpuClockInvalid, r);
    TEST_ASSERT_EQUAL_STRING("cpu_clock", r.field);
  }
  TEST_ASSERT_EQUAL_STRING("taktowanie procesora: 80, 160, 240 albo auto",
                           settings::error_message(Error::CpuClockInvalid));
}

// cpu_clock too long for its buffer or of the wrong type is refused.
void test_cpu_clock_too_long_or_wrong_type()
{
  Settings out;
  assert_error(Error::FieldTooLong, apply(R"({"cpu_clock":"autos"})", out));
  assert_error(Error::FieldTypeMismatch, apply(R"({"cpu_clock":240})", out));
}

// cpu_clock survives the stored record: save with secrets -> fresh defaults -> load.
void test_cpu_clock_stored_round_trip()
{
  Settings s = defaults();
  std::snprintf(s.cpu_clock, sizeof(s.cpu_clock), "%s", "auto");
  JsonDocument doc;
  settings::to_json(s, doc.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_EQUAL_STRING("auto", doc["cpu_clock"].as<const char *>());
  Settings out;
  const auto r = settings::apply_stored_json(defaults(), doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL_STRING("auto", out.cpu_clock);
}


// Every Error value has its own message from the table (Z-113: the switch became a table); the texts of
// the first, a middle and the last value are exact, a value past the enum gives "?".
void test_error_message_table_covers_every_error()
{
  const auto last = static_cast<int>(settings::Error::OutOfMemory);
  for (int e = 0; e <= last; ++e)
  {
    TEST_ASSERT_NOT_EQUAL(0, std::strcmp("?", settings::error_message(static_cast<settings::Error>(e))));
    for (int f = 0; f < e; ++f)
    {
      TEST_ASSERT_NOT_EQUAL(0, std::strcmp(settings::error_message(static_cast<settings::Error>(f)),
                                           settings::error_message(static_cast<settings::Error>(e))));
    }
  }
  TEST_ASSERT_EQUAL_STRING("ok", settings::error_message(settings::Error::None));
  TEST_ASSERT_EQUAL_STRING("tryb IP: clu lub static",
                           settings::error_message(settings::Error::IpModeInvalid));
  TEST_ASSERT_EQUAL_STRING("wartość za długa", settings::error_message(settings::Error::FieldTooLong));
  TEST_ASSERT_EQUAL_STRING("?", settings::error_message(static_cast<settings::Error>(last + 1)));
}
// MQTT defaults: disabled, no URL, keepalive 60 s, certificate bundle; valid.
void test_mqtt_defaults()
{
  const Settings s = defaults();
  TEST_ASSERT_FALSE(s.mqtt_enabled);
  TEST_ASSERT_EQUAL_STRING("", s.mqtt_url);
  TEST_ASSERT_EQUAL_STRING("", s.mqtt_prefix);
  TEST_ASSERT_EQUAL_UINT32(60, s.mqtt_keepalive_s);
  TEST_ASSERT_EQUAL_STRING("bundle", s.mqtt_tls_verify);
  TEST_ASSERT_TRUE(settings::validate(s).ok());
}

// Enabling needs a URL; the URL must be mqtt:// or mqtts:// with a port.
void test_mqtt_url_rules()
{
  Settings out;
  assert_error(Error::MqttEnableNeedsUrl, apply(R"({"mqtt_enabled":true})", out));
  TEST_ASSERT_TRUE(apply(R"({"mqtt_enabled":true,"mqtt_url":"mqtt://192.168.1.5:1883"})", out).ok());
  TEST_ASSERT_TRUE(out.mqtt_enabled);
  TEST_ASSERT_TRUE(apply(R"({"mqtt_url":"mqtts://broker.lan:8883"})", out).ok());
  assert_error(Error::MqttUrlInvalid, apply(R"({"mqtt_url":"http://broker.lan:8883"})", out));
  assert_error(Error::MqttUrlInvalid, apply(R"({"mqtt_url":"mqtt://broker.lan"})", out));
  const settings::ValidationResult r = apply(R"({"mqtt_url":"mqtt://h:70000"})", out);
  TEST_ASSERT_EQUAL_STRING("mqtt_url", r.field);
}

// Keepalive 10..3600 s, boundaries included.
void test_mqtt_keepalive_range()
{
  Settings out;
  TEST_ASSERT_TRUE(apply(R"({"mqtt_keepalive_s":10})", out).ok());
  TEST_ASSERT_TRUE(apply(R"({"mqtt_keepalive_s":3600})", out).ok());
  assert_error(Error::MqttKeepaliveOutOfRange, apply(R"({"mqtt_keepalive_s":9})", out));
  assert_error(Error::MqttKeepaliveOutOfRange, apply(R"({"mqtt_keepalive_s":3601})", out));
}

// Prefix, client id and certificate mode.
void test_mqtt_prefix_client_id_tls_mode()
{
  Settings out;
  TEST_ASSERT_TRUE(apply(R"({"mqtt_prefix":"dom/panel1","mqtt_client_id":"panel_1"})", out).ok());
  assert_error(Error::MqttPrefixInvalid, apply(R"({"mqtt_prefix":"dom/#"})", out));
  assert_error(Error::MqttClientIdInvalid, apply(R"({"mqtt_client_id":"panel 1"})", out));
  TEST_ASSERT_TRUE(apply(R"({"mqtt_tls_verify":"ca"})", out).ok());
  TEST_ASSERT_TRUE(apply(R"({"mqtt_tls_verify":"none"})", out).ok());
  assert_error(Error::MqttTlsVerifyInvalid, apply(R"({"mqtt_tls_verify":"off"})", out));
  assert_error(Error::FieldTooLong,
               apply(R"({"mqtt_client_id":"a23456789012345678901234567890123"})", out));
}

// The password is a secret: only mqtt_pass_set in the API, an empty value keeps it, and it survives
// a save with secrets and a load into fresh settings.
void test_mqtt_password_secret_and_round_trip()
{
  Settings out;
  TEST_ASSERT_TRUE(apply(R"({"mqtt_enabled":true,"mqtt_url":"mqtts://b:8883","mqtt_user":"panel",
                           "mqtt_pass":"tajne-haslo","mqtt_prefix":"dom/p","mqtt_client_id":"p1",
                           "mqtt_keepalive_s":30,"mqtt_tls_verify":"none"})", out).ok());
  JsonDocument api;
  settings::to_json(out, api.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_TRUE(api["mqtt_pass"].isNull());
  TEST_ASSERT_TRUE(api["mqtt_pass_set"].as<bool>());
  TEST_ASSERT_EQUAL_STRING("panel", api["mqtt_user"].as<const char *>());

  Settings kept;
  JsonDocument patch;
  deserializeJson(patch, R"({"mqtt_pass":""})");
  TEST_ASSERT_TRUE(settings::apply_web_json(out, patch.as<JsonObjectConst>(), kept).ok());
  TEST_ASSERT_EQUAL_STRING("tajne-haslo", kept.mqtt_pass);

  JsonDocument stored;
  settings::to_json(out, stored.to<JsonObject>(), settings::Secrets::Include);
  const settings::Seed empty{"x", "", "", 0, "pool.ntp.org"};
  Settings loaded = settings::make_defaults(empty);
  TEST_ASSERT_TRUE(settings::apply_stored_json(loaded, stored.as<JsonObjectConst>(), loaded).ok());
  TEST_ASSERT_TRUE(loaded.mqtt_enabled);
  TEST_ASSERT_EQUAL_STRING("mqtts://b:8883", loaded.mqtt_url);
  TEST_ASSERT_EQUAL_STRING("panel", loaded.mqtt_user);
  TEST_ASSERT_EQUAL_STRING("tajne-haslo", loaded.mqtt_pass);
  TEST_ASSERT_EQUAL_STRING("dom/p", loaded.mqtt_prefix);
  TEST_ASSERT_EQUAL_STRING("p1", loaded.mqtt_client_id);
  TEST_ASSERT_EQUAL_UINT32(30, loaded.mqtt_keepalive_s);
  TEST_ASSERT_EQUAL_STRING("none", loaded.mqtt_tls_verify);
}

// The MQTT "no data" time (D-41): default 240 s, 0 (never) and 86400 accepted, 86401 refused with the
// field name and the Polish message.
void test_mqtt_timeout_default_and_range()
{
  TEST_ASSERT_EQUAL_UINT32(240, defaults().mqtt_timeout_s);
  Settings out;
  TEST_ASSERT_TRUE(apply(R"({"mqtt_timeout_s":0})", out).ok());
  TEST_ASSERT_EQUAL_UINT32(0, out.mqtt_timeout_s);
  TEST_ASSERT_TRUE(apply(R"({"mqtt_timeout_s":86400})", out).ok());
  TEST_ASSERT_EQUAL_UINT32(86400, out.mqtt_timeout_s);
  const settings::ValidationResult r = apply(R"({"mqtt_timeout_s":86401})", out);
  assert_error(Error::MqttTimeoutOutOfRange, r);
  TEST_ASSERT_EQUAL_STRING("mqtt_timeout_s", r.field);
  TEST_ASSERT_EQUAL_STRING("czas braku danych MQTT: 0-86400 s", settings::error_message(Error::MqttTimeoutOutOfRange));
  TEST_ASSERT_FALSE(apply(R"({"mqtt_timeout_s":-1})", out).ok());
}

// The MQTT "no data" time is in the API JSON and survives a save and a load into fresh settings; stored
// settings of an older firmware without the field load with the default 240 s.
void test_mqtt_timeout_round_trip()
{
  Settings out;
  TEST_ASSERT_TRUE(apply(R"({"mqtt_timeout_s":90})", out).ok());
  JsonDocument api;
  settings::to_json(out, api.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_EQUAL_UINT32(90, api["mqtt_timeout_s"].as<uint32_t>());
  JsonDocument stored;
  settings::to_json(out, stored.to<JsonObject>(), settings::Secrets::Include);
  const settings::Seed empty{"x", "", "", 0, "pool.ntp.org"};
  Settings loaded = settings::make_defaults(empty);
  TEST_ASSERT_TRUE(settings::apply_stored_json(loaded, stored.as<JsonObjectConst>(), loaded).ok());
  TEST_ASSERT_EQUAL_UINT32(90, loaded.mqtt_timeout_s);
  stored.remove("mqtt_timeout_s");
  Settings old = settings::make_defaults(empty);
  TEST_ASSERT_TRUE(settings::apply_stored_json(old, stored.as<JsonObjectConst>(), old).ok());
  TEST_ASSERT_EQUAL_UINT32(240, old.mqtt_timeout_s);
}

// Mirror and temperature switches: off by default, period 60 s; JSON in and out; no base topic any more.
void test_mqtt_publish_defaults()
{
  const Settings d = defaults();
  TEST_ASSERT_FALSE(d.mqtt_mirror_outputs);
  TEST_ASSERT_FALSE(d.mqtt_mirror_inputs);
  TEST_ASSERT_FALSE(d.mqtt_temps_enabled);
  TEST_ASSERT_EQUAL_UINT32(60, d.mqtt_temps_period_s);
  JsonDocument json;
  settings::to_json(d, json.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_FALSE(json[settings::kOldMqttTempsBaseKey].is<const char *>());
  Settings out;
  TEST_ASSERT_TRUE(apply(R"({"mqtt_mirror_outputs":true,"mqtt_mirror_inputs":true,"mqtt_temps_enabled":true})", out)
                       .ok());
  TEST_ASSERT_TRUE(out.mqtt_mirror_outputs);
  TEST_ASSERT_TRUE(out.mqtt_mirror_inputs);
  TEST_ASSERT_TRUE(out.mqtt_temps_enabled);
  TEST_ASSERT_FALSE(apply(R"({"mqtt_mirror_inputs":1})", out).ok());
}

// Temperature period 10-3600 s: both bounds accepted, 9 and 3601 refused with the field and the Polish message.
void test_mqtt_temps_period_range()
{
  Settings out;
  TEST_ASSERT_TRUE(apply(R"({"mqtt_temps_period_s":10})", out).ok());
  TEST_ASSERT_EQUAL_UINT32(10, out.mqtt_temps_period_s);
  TEST_ASSERT_TRUE(apply(R"({"mqtt_temps_period_s":3600})", out).ok());
  settings::ValidationResult r = apply(R"({"mqtt_temps_period_s":9})", out);
  assert_error(Error::MqttTempsPeriodOutOfRange, r);
  TEST_ASSERT_EQUAL_STRING("mqtt_temps_period_s", r.field);
  r = apply(R"({"mqtt_temps_period_s":3601})", out);
  assert_error(Error::MqttTempsPeriodOutOfRange, r);
  TEST_ASSERT_EQUAL_STRING("co ile temperatury MQTT: 10-3600 s",
                           settings::error_message(Error::MqttTempsPeriodOutOfRange));
}

// The one prefix (operator 2026-10-19): a leading '/' accepted, one trailing '/' collapsed (also when it is the 65th
// character), "//", "/" alone, '+', '#', a space and a NUL inside refused with the field and the Polish message; 64
// characters fit, 65 do not.
void test_mqtt_prefix_rule()
{
  Settings out;
  TEST_ASSERT_TRUE(apply(R"({"mqtt_prefix":"/kc868"})", out).ok());
  TEST_ASSERT_EQUAL_STRING("/kc868", out.mqtt_prefix);
  TEST_ASSERT_TRUE(apply(R"({"mqtt_prefix":"/kc868/"})", out).ok());
  TEST_ASSERT_EQUAL_STRING("/kc868", out.mqtt_prefix);
  TEST_ASSERT_TRUE(apply(R"({"mqtt_prefix":"dom/"})", out).ok());
  TEST_ASSERT_EQUAL_STRING("dom", out.mqtt_prefix);
  TEST_ASSERT_TRUE(apply(R"({"mqtt_prefix":""})", out).ok());
  TEST_ASSERT_EQUAL_STRING("", out.mqtt_prefix);
  for (const char *bad : {R"({"mqtt_prefix":"/"})", R"({"mqtt_prefix":"//kc868"})", R"({"mqtt_prefix":"a//b"})",
                          R"({"mqtt_prefix":"a//"})", R"({"mqtt_prefix":"a/+"})", R"({"mqtt_prefix":"a/#"})",
                          R"({"mqtt_prefix":"a b"})", R"({"mqtt_prefix":"a\u0000+"})"})
  {
    const settings::ValidationResult r = apply(bad, out);
    assert_error(Error::MqttPrefixInvalid, r);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("mqtt_prefix", r.field, bad);
  }
  TEST_ASSERT_EQUAL_STRING("prefiks tematów MQTT: znaki ASCII bez spacji, '+', '#' i pustych poziomów ('//'), "
                           "nie sam '/'",
                           settings::error_message(Error::MqttPrefixInvalid));
  char prefix[70];
  char json[128];
  std::memset(prefix, 'a', 64);
  prefix[64] = '\0';
  std::snprintf(json, sizeof json, "{\"mqtt_prefix\":\"%s\"}", prefix);
  TEST_ASSERT_TRUE(apply(json, out).ok());
  TEST_ASSERT_EQUAL_UINT(64, std::strlen(out.mqtt_prefix));
  std::snprintf(json, sizeof json, "{\"mqtt_prefix\":\"%s/\"}", prefix);
  TEST_ASSERT_TRUE(apply(json, out).ok());
  TEST_ASSERT_EQUAL_UINT(64, std::strlen(out.mqtt_prefix));
  prefix[64] = 'a';
  prefix[65] = '\0';
  std::snprintf(json, sizeof json, "{\"mqtt_prefix\":\"%s\"}", prefix);
  assert_error(Error::FieldTooLong, apply(json, out));
  std::snprintf(json, sizeof json, "{\"mqtt_prefix\":\"%s/\"}", prefix);
  assert_error(Error::FieldTooLong, apply(json, out));
  assert_error(Error::FieldTypeMismatch, apply(R"({"mqtt_prefix":5})", out));
}

// 1-Wire correction switch (operator 2026-10-19): off by default, a bool only, kept through a save and a load into
// fresh settings; a store without the key (older firmware) loads it off.
void test_ow_calibration_field()
{
  const Settings d = defaults();
  TEST_ASSERT_FALSE(d.ow_calibration);
  Settings out;
  TEST_ASSERT_TRUE(apply(R"({"ow_calibration":true})", out).ok());
  TEST_ASSERT_TRUE(out.ow_calibration);
  Settings bad;
  const settings::ValidationResult r = apply(R"({"ow_calibration":"tak"})", bad);
  TEST_ASSERT_FALSE(r.ok());
  TEST_ASSERT_EQUAL_STRING("ow_calibration", r.field);
  JsonDocument stored;
  settings::to_json(out, stored.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_TRUE(stored["ow_calibration"].as<bool>());
  const settings::Seed empty{"x", "", "", 0, "pool.ntp.org"};
  Settings loaded = settings::make_defaults(empty);
  TEST_ASSERT_TRUE(settings::apply_stored_json(loaded, stored.as<JsonObjectConst>(), loaded).ok());
  TEST_ASSERT_TRUE(loaded.ow_calibration);
  stored.remove("ow_calibration");
  Settings old = settings::make_defaults(empty);
  TEST_ASSERT_TRUE(settings::apply_stored_json(old, stored.as<JsonObjectConst>(), old).ok());
  TEST_ASSERT_FALSE(old.ow_calibration);
}

// An error in an earlier field stops the read before the switch: the whole patch is refused with that field.
void test_ow_calibration_after_error()
{
  Settings out;
  const settings::ValidationResult r = apply(R"({"mqtt_keepalive_s":"x","ow_calibration":true})", out);
  TEST_ASSERT_FALSE(r.ok());
  TEST_ASSERT_EQUAL_STRING("mqtt_keepalive_s", r.field);
}

// Migration of the temperature base topic (0.2.52-0.5.4) into the one prefix: with the temperatures on the base wins
// (the board 10.77.11.48 case: prefix "kc868/temps", base "/kc868" -> "/kc868"), a trailing '/' is collapsed; with the
// temperatures off, an invalid base or an equal one the prefix stays; the same through a patch (an old backup); the
// next save no longer carries the base, so a later load keeps a prefix changed after the migration.
void test_mqtt_temps_base_migration()
{
  Settings out;
  TEST_ASSERT_TRUE(apply_stored(R"({"mqtt_prefix":"kc868/temps","mqtt_temps_enabled":true,)"
                                R"("mqtt_temps_base":"/kc868"})",
                                out)
                       .ok());
  TEST_ASSERT_EQUAL_STRING("/kc868", out.mqtt_prefix);
  TEST_ASSERT_TRUE(apply_stored(R"({"mqtt_temps_enabled":true,"mqtt_temps_base":"/dom/kc868/"})", out).ok());
  TEST_ASSERT_EQUAL_STRING("/dom/kc868", out.mqtt_prefix);
  TEST_ASSERT_TRUE(
      apply_stored(R"({"mqtt_prefix":"kc868/temps","mqtt_temps_enabled":false,"mqtt_temps_base":"/kc868"})", out)
          .ok());
  TEST_ASSERT_EQUAL_STRING("kc868/temps", out.mqtt_prefix);
  TEST_ASSERT_TRUE(apply_stored(R"({"mqtt_prefix":"dom/p","mqtt_temps_base":"/kc868"})", out).ok());
  TEST_ASSERT_EQUAL_STRING("dom/p", out.mqtt_prefix);
  for (const char *bad : {R"({"mqtt_prefix":"dom/p","mqtt_temps_enabled":true,"mqtt_temps_base":"/"})",
                          R"({"mqtt_prefix":"dom/p","mqtt_temps_enabled":true,"mqtt_temps_base":"a//b"})",
                          R"({"mqtt_prefix":"dom/p","mqtt_temps_enabled":true,"mqtt_temps_base":"a/+"})",
                          R"({"mqtt_prefix":"dom/p","mqtt_temps_enabled":true,"mqtt_temps_base":"a\u0000b"})",
                          R"({"mqtt_prefix":"dom/p","mqtt_temps_enabled":true,"mqtt_temps_base":7})"})
  {
    TEST_ASSERT_TRUE_MESSAGE(apply_stored(bad, out).ok(), bad);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("dom/p", out.mqtt_prefix, bad);
  }
  char base[70];
  char json[160];
  std::memset(base, 'b', 65);
  base[65] = '\0';
  std::snprintf(json, sizeof json, R"({"mqtt_prefix":"dom/p","mqtt_temps_enabled":true,"mqtt_temps_base":"%s"})",
                base);
  TEST_ASSERT_TRUE(apply_stored(json, out).ok());
  TEST_ASSERT_EQUAL_STRING("dom/p", out.mqtt_prefix);
  base[64] = '/';
  std::snprintf(json, sizeof json, R"({"mqtt_prefix":"dom/p","mqtt_temps_enabled":true,"mqtt_temps_base":"%s"})",
                base);
  TEST_ASSERT_TRUE(apply_stored(json, out).ok());
  TEST_ASSERT_EQUAL_UINT(64, std::strlen(out.mqtt_prefix));
  // Same base as the prefix: nothing to change (migrate_temps_base reports false).
  JsonDocument same;
  TEST_ASSERT_TRUE(deserializeJson(same, R"({"mqtt_temps_base":"/kc868"})") == DeserializationError::Ok);
  Settings s = defaults();
  s.mqtt_temps_enabled = true;
  std::snprintf(s.mqtt_prefix, sizeof s.mqtt_prefix, "%s", "/kc868");
  TEST_ASSERT_FALSE(settings::migrate_temps_base(same.as<JsonObjectConst>(), s));
  std::snprintf(s.mqtt_prefix, sizeof s.mqtt_prefix, "%s", "x");
  TEST_ASSERT_TRUE(settings::migrate_temps_base(same.as<JsonObjectConst>(), s));
  TEST_ASSERT_EQUAL_STRING("/kc868", s.mqtt_prefix);
  // A backup restore (patch) migrates the same way.
  TEST_ASSERT_TRUE(apply(R"({"mqtt_prefix":"kc868/temps","mqtt_temps_enabled":true,"mqtt_temps_base":"/kc868"})", out)
                       .ok());
  TEST_ASSERT_EQUAL_STRING("/kc868", out.mqtt_prefix);
  // Saved once: the stored copy has no base, so a later load keeps the prefix the operator set after the migration.
  std::snprintf(out.mqtt_prefix, sizeof out.mqtt_prefix, "%s", "dom/nowy");
  JsonDocument stored;
  settings::to_json(out, stored.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_FALSE(stored[settings::kOldMqttTempsBaseKey].is<const char *>());
  Settings loaded = defaults();
  TEST_ASSERT_TRUE(settings::apply_stored_json(loaded, stored.as<JsonObjectConst>(), loaded).ok());
  TEST_ASSERT_EQUAL_STRING("dom/nowy", loaded.mqtt_prefix);
  TEST_ASSERT_TRUE(loaded.mqtt_temps_enabled);
}

// The four fields survive a save and a load into fresh settings; an older store without them loads the defaults.
void test_mqtt_publish_round_trip()
{
  Settings out;
  TEST_ASSERT_TRUE(apply(R"({"mqtt_mirror_outputs":true,"mqtt_mirror_inputs":true,"mqtt_temps_enabled":true,)"
                         R"("mqtt_temps_period_s":120})",
                         out)
                       .ok());
  JsonDocument stored;
  settings::to_json(out, stored.to<JsonObject>(), settings::Secrets::Include);
  const settings::Seed empty{"x", "", "", 0, "pool.ntp.org"};
  Settings loaded = settings::make_defaults(empty);
  TEST_ASSERT_TRUE(settings::apply_stored_json(loaded, stored.as<JsonObjectConst>(), loaded).ok());
  TEST_ASSERT_TRUE(loaded.mqtt_mirror_outputs);
  TEST_ASSERT_TRUE(loaded.mqtt_mirror_inputs);
  TEST_ASSERT_TRUE(loaded.mqtt_temps_enabled);
  TEST_ASSERT_EQUAL_UINT32(120, loaded.mqtt_temps_period_s);
  for (const char *key : {"mqtt_mirror_outputs", "mqtt_mirror_inputs", "mqtt_temps_enabled", "mqtt_temps_period_s"})
  {
    stored.remove(key);
  }
  Settings old = settings::make_defaults(empty);
  TEST_ASSERT_TRUE(settings::apply_stored_json(old, stored.as<JsonObjectConst>(), old).ok());
  TEST_ASSERT_FALSE(old.mqtt_mirror_outputs);
  TEST_ASSERT_EQUAL_UINT32(60, old.mqtt_temps_period_s);
}

// Unity test runner: register all test functions and run them.
// copy_network_fields: every network field (host, Wi-Fi, own and OM address, uplink, AP mode) takes the source value;
// the admin password and the NTP server stay.
void test_copy_network_fields_only_network()
{
  const Settings d = defaults();
  Settings s = defaults();
  std::snprintf(s.hostname, sizeof s.hostname, "inny");
  std::snprintf(s.wifi_ssid, sizeof s.wifi_ssid, "siec");
  std::snprintf(s.wifi_pass, sizeof s.wifi_pass, "haslo-inne");
  std::snprintf(s.ip_mode, sizeof s.ip_mode, "static");
  for (char *f : {s.ip_addr, s.ip_mask, s.ip_gw, s.ip_dns1, s.ip_dns2, s.om_ip_addr, s.om_ip_mask, s.om_ip_gw,
                  s.om_ip_dns1, s.om_ip_dns2})
  {
    std::snprintf(f, settings::kIpv4Max + 1, "10.1.2.3");
  }
  std::snprintf(s.net_uplink, sizeof s.net_uplink, "eth");
  std::snprintf(s.ap_mode, sizeof s.ap_mode, "off");
  s.admin_hash.iterations = 12345;
  std::snprintf(s.ntp_server, sizeof s.ntp_server, "ntp.zostaje");
  settings::copy_network_fields(s, d);
  TEST_ASSERT_EQUAL_STRING(d.hostname, s.hostname);
  TEST_ASSERT_EQUAL_STRING(d.wifi_ssid, s.wifi_ssid);
  TEST_ASSERT_EQUAL_STRING(d.wifi_pass, s.wifi_pass);
  TEST_ASSERT_EQUAL_STRING(d.ip_mode, s.ip_mode);
  TEST_ASSERT_EQUAL_STRING(d.ip_addr, s.ip_addr);
  TEST_ASSERT_EQUAL_STRING(d.ip_mask, s.ip_mask);
  TEST_ASSERT_EQUAL_STRING(d.ip_gw, s.ip_gw);
  TEST_ASSERT_EQUAL_STRING(d.ip_dns1, s.ip_dns1);
  TEST_ASSERT_EQUAL_STRING(d.ip_dns2, s.ip_dns2);
  TEST_ASSERT_EQUAL_STRING(d.om_ip_addr, s.om_ip_addr);
  TEST_ASSERT_EQUAL_STRING(d.om_ip_mask, s.om_ip_mask);
  TEST_ASSERT_EQUAL_STRING(d.om_ip_gw, s.om_ip_gw);
  TEST_ASSERT_EQUAL_STRING(d.om_ip_dns1, s.om_ip_dns1);
  TEST_ASSERT_EQUAL_STRING(d.om_ip_dns2, s.om_ip_dns2);
  TEST_ASSERT_EQUAL_STRING(d.net_uplink, s.net_uplink);
  TEST_ASSERT_EQUAL_STRING(d.ap_mode, s.ap_mode);
  TEST_ASSERT_EQUAL_UINT32(12345, s.admin_hash.iterations);
  TEST_ASSERT_EQUAL_STRING("ntp.zostaje", s.ntp_server);
}

// Field set of an image without the CLU emulation and MQTT (tfbus) and one with the CLU emulation only.
constexpr settings::FieldSet kNoOptional{ false, false };
constexpr settings::FieldSet kCluOnly{ true, false };

// to_json of the tfbus field set: no grenton_* and no mqtt_* key (with or without secrets), every core key; the CLU
// only set has the Grenton keys and no MQTT key; every set the same core keys.
void test_field_sets_json()
{
  JsonDocument none;
  settings::to_json<kNoOptional>(defaults(), none.to<JsonObject>(), settings::Secrets::Include);
  for (JsonPairConst kv : none.as<JsonObjectConst>())
  {
    TEST_ASSERT_TRUE_MESSAGE(std::strncmp(kv.key().c_str(), "clu_", 4) != 0, kv.key().c_str());
    TEST_ASSERT_TRUE_MESSAGE(std::strncmp(kv.key().c_str(), "mqtt_", 5) != 0, kv.key().c_str());
  }
  TEST_ASSERT_TRUE(none["hostname"].is<const char *>());
  TEST_ASSERT_TRUE(none["admin_pass"].isNull());
  JsonDocument omit;
  settings::to_json<kNoOptional>(defaults(), omit.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_TRUE(omit["clu_pass_set"].isNull());
  TEST_ASSERT_TRUE(omit["mqtt_pass_set"].isNull());
  TEST_ASSERT_TRUE(omit["admin_pass_set"].is<bool>());
  JsonDocument clu;
  settings::to_json<kCluOnly>(defaults(), clu.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_TRUE(clu["clu_sn"].is<uint32_t>());
  TEST_ASSERT_EQUAL_STRING("clu", clu["clu_identity"].as<const char *>());
  TEST_ASSERT_TRUE(clu["clu_pass_set"].is<bool>());
  TEST_ASSERT_TRUE(clu["mqtt_url"].isNull());
  JsonDocument all;
  settings::to_json(defaults(), all.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_EQUAL_size_t(omit.size() + 3 + 13, all.size());
  TEST_ASSERT_EQUAL_size_t(omit.size() + 3, clu.size());
}

// apply_json of the tfbus field set ignores the Grenton and MQTT keys (values and types) and keeps their defaults;
// the full set reads and checks them.
void test_field_sets_apply()
{
  JsonDocument doc;
  deserializeJson(doc, R"({"hostname":"tf-panel","clu_sn":5,"clu_pass":"x","mqtt_url":"bad"})");
  Settings out = defaults();
  settings::ValidationResult r = settings::apply_json<kNoOptional>(defaults(), doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL_STRING("tf-panel", out.hostname);
  TEST_ASSERT_EQUAL_UINT32(0, out.grenton_sn);
  TEST_ASSERT_EQUAL_STRING("", out.mqtt_url);
  r = settings::apply_json(defaults(), doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_FALSE(r.ok());
  r = settings::apply_web_json<kNoOptional>(defaults(), doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_TRUE(r.ok());
  r = settings::apply_stored_json<kNoOptional>(defaults(), doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_TRUE(r.ok());
  // The CLU only set reads the Grenton keys (an invalid Secret Key is refused) and still ignores MQTT.
  r = settings::apply_json<kCluOnly>(defaults(), doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_EQUAL(static_cast<int>(settings::Error::GrentonPassInvalid), static_cast<int>(r.error));
}

// validate of the tfbus field set does not look at the Grenton and MQTT fields; the full set refuses them.
void test_field_sets_validate()
{
  Settings s = defaults();
  s.mqtt_enabled = true; // without a URL: refused by the MQTT group
  s.grenton_sn = 0x80000000u;
  TEST_ASSERT_TRUE(settings::validate<kNoOptional>(s).ok());
  TEST_ASSERT_EQUAL(static_cast<int>(settings::Error::GrentonSnInvalid),
                    static_cast<int>(settings::validate<kCluOnly>(s).error));
  s.grenton_sn = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(settings::Error::MqttEnableNeedsUrl),
                    static_cast<int>(settings::validate(s).error));
}

// Field set of the gatealarm image: the CLU fields without the identity field (FieldSet::identity off).
constexpr settings::FieldSet kCluNoIdentity{ true, false, false, true, false };

// to_json without the identity field: clu_identity absent, the other CLU keys kept; exactly one key fewer than the
// CLU only set.
void test_field_set_identity_json()
{
  JsonDocument doc;
  settings::to_json<kCluNoIdentity>(defaults(), doc.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_TRUE(doc["clu_identity"].isNull());
  TEST_ASSERT_TRUE(doc["clu_sn"].is<uint32_t>());
  TEST_ASSERT_TRUE(doc["clu_pass_set"].is<bool>());
  JsonDocument clu;
  settings::to_json<kCluOnly>(defaults(), clu.to<JsonObject>(), settings::Secrets::Omit);
  JsonDocument portal_clu;
  constexpr settings::FieldSet kCluPortal{ true, false, false, true, true };
  settings::to_json<kCluPortal>(defaults(), portal_clu.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_EQUAL_size_t(portal_clu.size() - 1, doc.size());
}

// apply_json without the identity field ignores clu_identity (a valid, an invalid and a wrong-type value) and keeps
// the stored identity, while the other CLU keys are still read and checked.
void test_field_set_identity_ignored_on_input()
{
  Settings base = defaults();
  Settings out = base;
  JsonDocument doc;
  deserializeJson(doc, R"({"clu_identity":"gate-modbus","clu_sn":7})");
  TEST_ASSERT_TRUE(settings::apply_json<kCluNoIdentity>(base, doc.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_TRUE(out.grenton_identity == settings::GrentonIdentity::Clu);
  TEST_ASSERT_EQUAL_UINT32(7, out.grenton_sn);
  deserializeJson(doc, R"({"clu_identity":"x"})");
  TEST_ASSERT_TRUE(settings::apply_json<kCluNoIdentity>(base, doc.as<JsonObjectConst>(), out).ok());
  deserializeJson(doc, R"({"clu_identity":5})");
  TEST_ASSERT_TRUE(settings::apply_web_json<kCluNoIdentity>(base, doc.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_TRUE(settings::apply_stored_json<kCluNoIdentity>(base, doc.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_TRUE(out.grenton_identity == settings::GrentonIdentity::Clu);
  deserializeJson(doc, R"({"clu_pass":"x"})");
  TEST_ASSERT_EQUAL(static_cast<int>(settings::Error::GrentonPassInvalid),
                    static_cast<int>(settings::apply_json<kCluNoIdentity>(base, doc.as<JsonObjectConst>(), out).error));
}

// validate without the identity field does not look at the identity value; the CLU only set refuses an invalid one;
// the Secret Key is still checked.
void test_field_set_identity_validate()
{
  Settings s = defaults();
  s.grenton_identity = static_cast<settings::GrentonIdentity>(9);
  TEST_ASSERT_TRUE(settings::validate<kCluNoIdentity>(s).ok());
  TEST_ASSERT_EQUAL(static_cast<int>(settings::Error::GrentonIdentityInvalid),
                    static_cast<int>(settings::validate<kCluOnly>(s).error));
  s.grenton_sn = 0x80000000u;
  TEST_ASSERT_EQUAL(static_cast<int>(settings::Error::GrentonSnInvalid),
                    static_cast<int>(settings::validate<kCluNoIdentity>(s).error));
}

// Every key of the Grenton and MQTT groups with a value of the wrong type is refused with FieldTypeMismatch and its
// name (each read of the group chains), and a too long text with FieldTooLong; the core keys likewise.
void test_field_groups_type_errors()
{
  const char *const kTexts[] = { "clu_pass", "clu_identity", "mqtt_url", "mqtt_user", "mqtt_pass",
                                 "mqtt_prefix", "mqtt_client_id", "mqtt_tls_verify", "hostname", "wifi_ssid",
                                 "wifi_pass", "net_uplink", "ap_mode", "ip_mode", "ip_addr", "ip_mask", "ip_gw",
                                 "ip_dns1", "ip_dns2", "om_ip_addr", "om_ip_mask", "om_ip_gw", "om_ip_dns1",
                                 "om_ip_dns2", "ntp_server", "screen_mode", "smartpanel_skin" };
  const char *const kNumbers[] = { "clu_sn", "mqtt_keepalive_s", "mqtt_timeout_s", "mqtt_temps_period_s",
                                   "screen_off_s", "deep_sleep_s", "wake_interval_s" };
  const char *const kBools[] = { "mqtt_enabled", "mqtt_mirror_outputs", "mqtt_mirror_inputs", "mqtt_temps_enabled",
                                 "deep_sleep_auto", "ow_calibration" };
  Settings out = defaults();
  for (const char *key : kTexts)
  {
    JsonDocument doc;
    doc[key] = 7;
    const settings::ValidationResult r = settings::apply_json(defaults(), doc.as<JsonObjectConst>(), out);
    TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(settings::Error::FieldTypeMismatch), static_cast<int>(r.error), key);
    TEST_ASSERT_EQUAL_STRING(key, r.field);
  }
  for (const char *key : kNumbers)
  {
    JsonDocument doc;
    doc[key] = "x";
    const settings::ValidationResult r = settings::apply_json(defaults(), doc.as<JsonObjectConst>(), out);
    TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(settings::Error::FieldTypeMismatch), static_cast<int>(r.error), key);
  }
  for (const char *key : kBools)
  {
    JsonDocument doc;
    doc[key] = "x";
    const settings::ValidationResult r = settings::apply_json(defaults(), doc.as<JsonObjectConst>(), out);
    TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(settings::Error::FieldTypeMismatch), static_cast<int>(r.error), key);
  }
  JsonDocument doc;
  doc["mqtt_client_id"] = "abcdefghijabcdefghijabcdefghijabcdefghij";
  TEST_ASSERT_EQUAL(static_cast<int>(settings::Error::FieldTooLong),
                    static_cast<int>(settings::apply_json(defaults(), doc.as<JsonObjectConst>(), out).error));
}

// Each MQTT check refuses its field: URL, user, password, prefix, client id, keepalive, TLS check, timeout, period.
void test_mqtt_group_checks()
{
  struct Case
  {
    const char *json;
    settings::Error error;
  };
  const Case kCases[] = {
    { R"({"mqtt_url":"http://x"})", settings::Error::MqttUrlInvalid },
    { R"({"mqtt_user":"a\u0001"})", settings::Error::MqttUserInvalid },
    { R"({"mqtt_pass":"a\u0001"})", settings::Error::MqttPassInvalid },
    { R"({"mqtt_prefix":"a/+"})", settings::Error::MqttPrefixInvalid },
    { R"({"mqtt_prefix":"a\u0000b"})", settings::Error::MqttPrefixInvalid },
    { R"({"mqtt_client_id":"a b"})", settings::Error::MqttClientIdInvalid },
    { R"({"mqtt_keepalive_s":5})", settings::Error::MqttKeepaliveOutOfRange },
    { R"({"mqtt_keepalive_s":5000})", settings::Error::MqttKeepaliveOutOfRange },
    { R"({"mqtt_tls_verify":"x"})", settings::Error::MqttTlsVerifyInvalid },
    { R"({"mqtt_timeout_s":90000})", settings::Error::MqttTimeoutOutOfRange },
    { R"({"mqtt_temps_period_s":5})", settings::Error::MqttTempsPeriodOutOfRange },
    { R"({"mqtt_temps_period_s":5000})", settings::Error::MqttTempsPeriodOutOfRange },
    { R"({"clu_identity":"x"})", settings::Error::GrentonIdentityInvalid },
    { R"({"clu_identity":"abcdefghijkl"})", settings::Error::FieldTooLong },
  };
  for (const Case &c : kCases)
  {
    JsonDocument doc;
    deserializeJson(doc, c.json);
    Settings out = defaults();
    TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(c.error),
                              static_cast<int>(settings::apply_json(defaults(), doc.as<JsonObjectConst>(), out).error),
                              c.json);
  }
}

// Field set of the tfbus image: no CLU, no MQTT, the TF-Bus module group.
constexpr settings::FieldSet kTfbusFields{ false, false, true };
// Board choices of the Waveshare RS485-CAN tfbus image (TfbusSpec module_types {io_din8 false, din_mini true,
// smartpanel false}).
constexpr settings::TfbusChoices kMiniOnly{ false, true, false };

// Defaults of the tfbus image: a seed with a MAC-derived SN and the board's types.
Settings tfbus_defaults()
{
  settings::Seed seed = kSeed;
  seed.tfbus_sn = 0x2246A9C0u;
  seed.tfbus = kMiniOnly;
  return settings::make_defaults(seed);
}

// Defaults: SN from the seed, line rate 115200, type = the first offered in the order io_din8, din_mini, smartpanel.
void test_tfbus_defaults()
{
  const Settings d = tfbus_defaults();
  TEST_ASSERT_EQUAL_UINT32(0x2246A9C0u, d.tfbus_sn);
  TEST_ASSERT_EQUAL_UINT32(115200, d.tfbus_baud);
  TEST_ASSERT_EQUAL(static_cast<int>(settings::TfbusModule::DinMini), static_cast<int>(d.tfbus_module));
  TEST_ASSERT_EQUAL(static_cast<int>(settings::TfbusModule::Io8),
                    static_cast<int>(settings::first_tfbus_module({ true, true, true })));
  TEST_ASSERT_EQUAL(static_cast<int>(settings::TfbusModule::SmartPanel),
                    static_cast<int>(settings::first_tfbus_module({ false, false, true })));
  TEST_ASSERT_EQUAL(static_cast<int>(settings::TfbusModule::SmartPanel),
                    static_cast<int>(settings::first_tfbus_module({})));
  TEST_ASSERT_TRUE(settings::validate<kTfbusFields>(d).ok());
}

// tfbus_sn: 0 and 0xFFFFFFFF refused, 1 and 0xFFFFFFFE accepted.
void test_tfbus_sn_validation()
{
  Settings s = tfbus_defaults();
  for (const uint32_t bad : { 0u, 0xFFFFFFFFu })
  {
    s.tfbus_sn = bad;
    const settings::ValidationResult r = settings::validate<kTfbusFields>(s);
    TEST_ASSERT_EQUAL(static_cast<int>(Error::TfbusSnInvalid), static_cast<int>(r.error));
    TEST_ASSERT_EQUAL_STRING("tfbus_sn", r.field);
  }
  for (const uint32_t good : { 1u, 0xFFFFFFFEu })
  {
    s.tfbus_sn = good;
    TEST_ASSERT_TRUE(settings::validate<kTfbusFields>(s).ok());
  }
}

// tfbus_baud: 9600 and 250000 accepted, 9599 and 250001 refused.
void test_tfbus_baud_validation()
{
  Settings s = tfbus_defaults();
  for (const uint32_t good : { 9600u, 250000u })
  {
    s.tfbus_baud = good;
    TEST_ASSERT_TRUE(settings::validate<kTfbusFields>(s).ok());
  }
  for (const uint32_t bad : { 9599u, 250001u })
  {
    s.tfbus_baud = bad;
    const settings::ValidationResult r = settings::validate<kTfbusFields>(s);
    TEST_ASSERT_EQUAL(static_cast<int>(Error::TfbusBaudOutOfRange), static_cast<int>(r.error));
    TEST_ASSERT_EQUAL_STRING("tfbus_baud", r.field);
  }
}

// SmartPanel sensor defaults: 21.0 degC and 0 %, valid.
void test_tfbus_sensor_defaults()
{
  const Settings d = tfbus_defaults();
  TEST_ASSERT_EQUAL_INT16(210, d.tfbus_temp_c);
  TEST_ASSERT_EQUAL_UINT16(0, d.tfbus_light);
  TEST_ASSERT_TRUE(settings::validate<kTfbusFields>(d).ok());
}

// tfbus_temp_c set directly: -200 and 500 accepted, -201 and 501 refused; tfbus_light: 0 and 1000 accepted, 1001
// refused (each with its field and error).
void test_tfbus_sensor_validation()
{
  Settings s = tfbus_defaults();
  for (const int16_t good : { static_cast<int16_t>(-200), static_cast<int16_t>(500) })
  {
    s.tfbus_temp_c = good;
    TEST_ASSERT_TRUE(settings::validate<kTfbusFields>(s).ok());
  }
  for (const int16_t bad : { static_cast<int16_t>(-201), static_cast<int16_t>(501) })
  {
    s.tfbus_temp_c = bad;
    const settings::ValidationResult r = settings::validate<kTfbusFields>(s);
    TEST_ASSERT_EQUAL(static_cast<int>(Error::TfbusTempOutOfRange), static_cast<int>(r.error));
    TEST_ASSERT_EQUAL_STRING("tfbus_temp_c", r.field);
  }
  s = tfbus_defaults();
  for (const uint16_t good : { static_cast<uint16_t>(0), static_cast<uint16_t>(1000) })
  {
    s.tfbus_light = good;
    TEST_ASSERT_TRUE(settings::validate<kTfbusFields>(s).ok());
  }
  s.tfbus_light = 1001;
  const settings::ValidationResult r = settings::validate<kTfbusFields>(s);
  TEST_ASSERT_EQUAL(static_cast<int>(Error::TfbusLightOutOfRange), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("tfbus_light", r.field);
}

// apply_json of the sensor values: limits accepted and stored, one beyond each refused, a value beyond int32 and a
// text refused, a fraction refused as a type mismatch; the refused value leaves the field unchanged.
void test_tfbus_sensor_apply()
{
  const Settings base = tfbus_defaults();
  const struct
  {
    const char *json;
    Error error;
    const char *field;
  } kBad[] = { { R"({"tfbus_temp_c":-201})", Error::TfbusTempOutOfRange, "tfbus_temp_c" },
               { R"({"tfbus_temp_c":501})", Error::TfbusTempOutOfRange, "tfbus_temp_c" },
               { R"({"tfbus_temp_c":5000000000})", Error::TfbusTempOutOfRange, "tfbus_temp_c" },
               { R"({"tfbus_temp_c":"21"})", Error::FieldTypeMismatch, "tfbus_temp_c" },
               { R"({"tfbus_temp_c":21.5})", Error::FieldTypeMismatch, "tfbus_temp_c" },
               { R"({"tfbus_light":-1})", Error::TfbusLightOutOfRange, "tfbus_light" },
               { R"({"tfbus_light":1001})", Error::TfbusLightOutOfRange, "tfbus_light" },
               { R"({"tfbus_light":true})", Error::FieldTypeMismatch, "tfbus_light" },
               { R"({"tfbus_light":-5000000000})", Error::TfbusLightOutOfRange, "tfbus_light" },
               { R"({"tfbus_light":18446744073709551615})", Error::TfbusLightOutOfRange, "tfbus_light" },
               { R"({"tfbus_temp_c":21,"tfbus_light":2000})", Error::TfbusLightOutOfRange, "tfbus_light" } };
  for (const auto &c : kBad)
  {
    Settings out = base;
    JsonDocument doc;
    TEST_ASSERT_TRUE(deserializeJson(doc, c.json) == DeserializationError::Ok);
    const settings::ValidationResult r = settings::apply_json<kTfbusFields>(base, doc.as<JsonObjectConst>(), out);
    TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(c.error), static_cast<int>(r.error), c.json);
    TEST_ASSERT_EQUAL_STRING(c.field, r.field);
  }
  Settings out = base;
  JsonDocument doc;
  deserializeJson(doc, R"({"tfbus_temp_c":-200,"tfbus_light":1000})");
  TEST_ASSERT_TRUE(settings::apply_json<kTfbusFields>(base, doc.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_EQUAL_INT16(-200, out.tfbus_temp_c);
  TEST_ASSERT_EQUAL_UINT16(1000, out.tfbus_light);
  deserializeJson(doc, R"({"tfbus_temp_c":500,"tfbus_light":0})");
  TEST_ASSERT_TRUE(settings::apply_json<kTfbusFields>(base, doc.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_EQUAL_INT16(500, out.tfbus_temp_c);
  TEST_ASSERT_EQUAL_UINT16(0, out.tfbus_light);
  // Only one of the two keys: the other keeps its value.
  Settings one = base;
  deserializeJson(doc, R"({"tfbus_light":250})");
  TEST_ASSERT_TRUE(settings::apply_json<kTfbusFields>(base, doc.as<JsonObjectConst>(), one).ok());
  TEST_ASSERT_EQUAL_INT16(210, one.tfbus_temp_c);
  TEST_ASSERT_EQUAL_UINT16(250, one.tfbus_light);
  deserializeJson(doc, R"({"tfbus_temp_c":-15})");
  TEST_ASSERT_TRUE(settings::apply_json<kTfbusFields>(base, doc.as<JsonObjectConst>(), one).ok());
  TEST_ASSERT_EQUAL_INT16(-15, one.tfbus_temp_c);
  TEST_ASSERT_EQUAL_UINT16(0, one.tfbus_light);
}

// Save -> defaults -> load: the sensor values survive the stored JSON (negative temperature included).
void test_tfbus_sensor_round_trip()
{
  Settings s = tfbus_defaults();
  s.tfbus_temp_c = -55;
  s.tfbus_light = 734;
  JsonDocument doc;
  settings::to_json<kTfbusFields>(s, doc.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_EQUAL_INT32(-55, doc["tfbus_temp_c"].as<int32_t>());
  TEST_ASSERT_EQUAL_UINT32(734, doc["tfbus_light"].as<uint32_t>());
  Settings loaded = tfbus_defaults();
  TEST_ASSERT_TRUE(
      settings::apply_stored_json<kTfbusFields>(tfbus_defaults(), doc.as<JsonObjectConst>(), loaded).ok());
  TEST_ASSERT_EQUAL_INT16(-55, loaded.tfbus_temp_c);
  TEST_ASSERT_EQUAL_UINT16(734, loaded.tfbus_light);
}

// A module value outside the enum is refused by validate and written as "smartpanel" by to_json.
void test_tfbus_module_value_invalid()
{
  Settings s = tfbus_defaults();
  s.tfbus_module = static_cast<settings::TfbusModule>(7);
  const settings::ValidationResult r = settings::validate<kTfbusFields>(s);
  TEST_ASSERT_EQUAL(static_cast<int>(Error::TfbusModuleInvalid), static_cast<int>(r.error));
  JsonDocument doc;
  settings::to_json<kTfbusFields>(s, doc.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_EQUAL_STRING("smartpanel", doc["tfbus_module"].as<const char *>());
}

// validate_tfbus per offered mask: each type only where the board offers it.
void test_tfbus_offered_mask()
{
  Settings s = tfbus_defaults();
  const settings::TfbusChoices masks[] = { { true, false, false }, { false, true, false }, { false, false, true } };
  const settings::TfbusModule types[] = { settings::TfbusModule::Io8, settings::TfbusModule::DinMini,
                                          settings::TfbusModule::SmartPanel };
  for (int m = 0; m < 3; ++m)
  {
    for (int t = 0; t < 3; ++t)
    {
      s.tfbus_module = types[t];
      const settings::ValidationResult r = settings::validate_tfbus(s, masks[m]);
      if (m == t)
      {
        TEST_ASSERT_TRUE(r.ok());
      }
      else
      {
        TEST_ASSERT_EQUAL(static_cast<int>(Error::TfbusModuleUnavailable), static_cast<int>(r.error));
        TEST_ASSERT_EQUAL_STRING("tfbus_module", r.field);
      }
    }
  }
}

// JSON: the three keys with their values; the texts of every type; a round trip save -> defaults -> load.
void test_tfbus_json_round_trip()
{
  Settings s = tfbus_defaults();
  s.tfbus_sn = 0x00ABCDEFu;
  s.tfbus_baud = 57600;
  const struct
  {
    settings::TfbusModule module;
    const char *text;
  } kRows[] = { { settings::TfbusModule::SmartPanel, "smartpanel" },
                { settings::TfbusModule::Io8, "io_din8" },
                { settings::TfbusModule::DinMini, "din_mini" } };
  for (const auto &row : kRows)
  {
    s.tfbus_module = row.module;
    JsonDocument doc;
    settings::to_json<kTfbusFields>(s, doc.to<JsonObject>(), settings::Secrets::Include);
    TEST_ASSERT_EQUAL_STRING(row.text, doc["tfbus_module"].as<const char *>());
    TEST_ASSERT_EQUAL_UINT32(0x00ABCDEFu, doc["tfbus_sn"].as<uint32_t>());
    TEST_ASSERT_EQUAL_UINT32(57600, doc["tfbus_baud"].as<uint32_t>());
    Settings loaded = tfbus_defaults();
    TEST_ASSERT_TRUE(settings::apply_stored_json<kTfbusFields>(tfbus_defaults(), doc.as<JsonObjectConst>(), loaded)
                         .ok());
    TEST_ASSERT_EQUAL(static_cast<int>(row.module), static_cast<int>(loaded.tfbus_module));
    TEST_ASSERT_EQUAL_UINT32(0x00ABCDEFu, loaded.tfbus_sn);
    TEST_ASSERT_EQUAL_UINT32(57600, loaded.tfbus_baud);
  }
}

// apply_json: an unknown type text, a wrong type of value and a too long text are refused with the field name; a
// missing key keeps the value.
void test_tfbus_apply_errors()
{
  const Settings base = tfbus_defaults();
  Settings out = base;
  const struct
  {
    const char *json;
    Error error;
    const char *field;
  } kCases[] = { { R"({"tfbus_module":"io8"})", Error::TfbusModuleInvalid, "tfbus_module" },
                 { R"({"tfbus_module":3})", Error::FieldTypeMismatch, "tfbus_module" },
                 { R"({"tfbus_module":"smartpanel-x"})", Error::FieldTooLong, "tfbus_module" },
                 { R"({"tfbus_sn":"1"})", Error::FieldTypeMismatch, "tfbus_sn" },
                 { R"({"tfbus_sn":0})", Error::TfbusSnInvalid, "tfbus_sn" },
                 { R"({"tfbus_baud":-1})", Error::FieldTypeMismatch, "tfbus_baud" },
                 { R"({"tfbus_baud":300000})", Error::TfbusBaudOutOfRange, "tfbus_baud" } };
  for (const auto &c : kCases)
  {
    JsonDocument doc;
    TEST_ASSERT_TRUE(deserializeJson(doc, c.json) == DeserializationError::Ok);
    const settings::ValidationResult r = settings::apply_json<kTfbusFields>(base, doc.as<JsonObjectConst>(), out);
    TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(c.error), static_cast<int>(r.error), c.json);
    TEST_ASSERT_EQUAL_STRING(c.field, r.field);
  }
  JsonDocument doc;
  deserializeJson(doc, R"({"hostname":"tf-1"})");
  TEST_ASSERT_TRUE(settings::apply_json<kTfbusFields>(base, doc.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_EQUAL_UINT32(base.tfbus_sn, out.tfbus_sn);
  TEST_ASSERT_EQUAL(static_cast<int>(base.tfbus_module), static_cast<int>(out.tfbus_module));
}

// Without the tfbus group (full and gatealarm images): no tfbus_ key in the JSON and the keys are ignored on apply.
void test_tfbus_absent_without_group()
{
  for (int set = 0; set < 3; ++set)
  {
    JsonDocument doc;
    const Settings d = defaults();
    if (set == 0)
    {
      settings::to_json(d, doc.to<JsonObject>(), settings::Secrets::Include);
    }
    else if (set == 1)
    {
      settings::to_json<kCluOnly>(d, doc.to<JsonObject>(), settings::Secrets::Include);
    }
    else
    {
      settings::to_json<kNoOptional>(d, doc.to<JsonObject>(), settings::Secrets::Include);
    }
    for (JsonPairConst kv : doc.as<JsonObjectConst>())
    {
      TEST_ASSERT_TRUE_MESSAGE(std::strncmp(kv.key().c_str(), "tfbus_", 6) != 0, kv.key().c_str());
    }
  }
  JsonDocument in;
  deserializeJson(in, R"({"tfbus_module":"bad","tfbus_sn":0,"tfbus_baud":1})");
  Settings out = defaults();
  TEST_ASSERT_TRUE(settings::apply_json(defaults(), in.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_EQUAL_UINT32(115200, out.tfbus_baud);
  // The full defaults keep SN 0, which only the tfbus group would refuse.
  TEST_ASSERT_TRUE(settings::validate(defaults()).ok());
}

// fallback_tfbus: a type the board does not offer becomes the default; an offered one and the other fields stay.
void test_tfbus_fallback()
{
  const Settings d = tfbus_defaults();
  Settings s = d;
  s.tfbus_sn = 77;
  s.tfbus_module = settings::TfbusModule::Io8;
  TEST_ASSERT_TRUE(settings::fallback_tfbus(s, d, kMiniOnly));
  TEST_ASSERT_EQUAL(static_cast<int>(settings::TfbusModule::DinMini), static_cast<int>(s.tfbus_module));
  TEST_ASSERT_EQUAL_UINT32(77, s.tfbus_sn);
  TEST_ASSERT_FALSE(settings::fallback_tfbus(s, d, kMiniOnly));
}

// Polish texts of the four TF-Bus errors.
void test_tfbus_error_texts()
{
  TEST_ASSERT_EQUAL_STRING("moduł TF-Bus: smartpanel, io_din8 albo din_mini",
                           settings::error_message(Error::TfbusModuleInvalid));
  TEST_ASSERT_EQUAL_STRING("ten moduł TF-Bus jest niedostępny na tej płytce",
                           settings::error_message(Error::TfbusModuleUnavailable));
  TEST_ASSERT_EQUAL_STRING("numer seryjny modułu TF-Bus: 1-4294967294",
                           settings::error_message(Error::TfbusSnInvalid));
  TEST_ASSERT_EQUAL_STRING("prędkość TF-Bus: 9600-250000 bit/s",
                           settings::error_message(Error::TfbusBaudOutOfRange));
}

namespace
{
// The nine stored fields the lenient tests break, each failing its own check.
const char *const kBadKeys[9] = {"time_zone", "ntp_server", "net_uplink", "ap_mode", "screen_off_s",
                                 "deep_sleep_s", "wake_interval_s", "screen_mode", "hostname"};

// Fills `doc` with the first `n` broken stored fields plus a valid wifi_ssid "inna-siec".
void bad_record(JsonDocument &doc, int n)
{
  doc["wifi_ssid"] = "inna-siec";
  const char *bad_text = "x y";
  for (int i = 0; i < n; ++i)
  {
    const char *k = kBadKeys[i];
    if (std::strcmp(k, "time_zone") == 0)
    {
      doc[k] = 9999;
    }
    else if (std::strstr(k, "_s") != nullptr && std::strcmp(k, "ntp_server") != 0)
    {
      doc[k] = 5;
    }
    else
    {
      doc[k] = bad_text;
    }
  }
}
} // namespace

// No bad field: loads like apply_stored_json, nothing replaced.
void test_lenient_no_bad_field()
{
  JsonDocument doc;
  bad_record(doc, 0);
  Settings out{};
  settings::ReplacedFields rep;
  TEST_ASSERT_TRUE(settings::apply_stored_json_lenient(defaults(), doc.as<JsonObject>(), out, rep).ok());
  TEST_ASSERT_EQUAL_UINT8(0, rep.count);
  TEST_ASSERT_EQUAL_STRING("inna-siec", out.wifi_ssid);
}

// One bad field: it gets its default, its name is recorded, the other fields stay.
void test_lenient_one_bad_field()
{
  JsonDocument doc;
  bad_record(doc, 1);
  Settings out{};
  settings::ReplacedFields rep;
  TEST_ASSERT_TRUE(settings::apply_stored_json_lenient(defaults(), doc.as<JsonObject>(), out, rep).ok());
  TEST_ASSERT_EQUAL_UINT8(1, rep.count);
  TEST_ASSERT_EQUAL_STRING("time_zone", rep.names[0]);
  TEST_ASSERT_EQUAL(defaults().time_zone, out.time_zone);
  TEST_ASSERT_EQUAL_STRING("inna-siec", out.wifi_ssid);
}

// Eight bad fields (the limit): all replaced, the record loads.
void test_lenient_eight_bad_fields()
{
  JsonDocument doc;
  bad_record(doc, 8);
  Settings out{};
  settings::ReplacedFields rep;
  TEST_ASSERT_TRUE(settings::apply_stored_json_lenient(defaults(), doc.as<JsonObject>(), out, rep).ok());
  TEST_ASSERT_EQUAL_UINT8(settings::kStoredFieldResetMax, rep.count);
  for (int i = 0; i < 8; ++i)
  {
    bool found = false;
    for (int j = 0; j < 8; ++j)
    {
      found = found || std::strcmp(rep.names[j], kBadKeys[i]) == 0;
    }
    TEST_ASSERT_TRUE_MESSAGE(found, kBadKeys[i]);
  }
  TEST_ASSERT_EQUAL_STRING("inna-siec", out.wifi_ssid);
}

// Nine bad fields (above the limit): the error is returned, nothing reported as replaced, `out` untouched.
void test_lenient_nine_bad_fields()
{
  JsonDocument doc;
  bad_record(doc, 9);
  Settings out{};
  out.wifi_ssid[0] = 'q';
  settings::ReplacedFields rep;
  TEST_ASSERT_FALSE(settings::apply_stored_json_lenient(defaults(), doc.as<JsonObject>(), out, rep).ok());
  TEST_ASSERT_EQUAL_UINT8(0, rep.count);
  TEST_ASSERT_EQUAL_CHAR('q', out.wifi_ssid[0]);
}

// An error of a field that is not a key of the record (here an invalid base): returned as it is (unreadable).
void test_lenient_unknown_field_unreadable()
{
  Settings base = defaults();
  std::strcpy(base.hostname, "x y");
  JsonDocument doc;
  doc["wifi_ssid"] = "inna-siec";
  Settings out{};
  settings::ReplacedFields rep;
  const settings::ValidationResult r = settings::apply_stored_json_lenient(base, doc.as<JsonObject>(), out, rep);
  TEST_ASSERT_FALSE(r.ok());
  TEST_ASSERT_EQUAL_STRING("hostname", r.field);
  TEST_ASSERT_EQUAL_UINT8(0, rep.count);
}

// A stored record with an invalid Secret Key (Z-870, op. 2026-10-20): the field is listed, the key is derived in
// memory only (never generated and saved) and no automatic save may write the record; a user save may.
void test_lenient_bad_secret_key_no_save()
{
  JsonDocument doc;
  doc["wifi_ssid"] = "inna-siec";
  doc["clu_pass"] = "abc";
  Settings out{};
  settings::ReplacedFields rep;
  TEST_ASSERT_TRUE(settings::apply_stored_json_lenient(defaults(), doc.as<JsonObject>(), out, rep).ok());
  TEST_ASSERT_EQUAL_UINT8(1, rep.count);
  TEST_ASSERT_EQUAL_STRING("clu_pass", rep.names[0]);
  TEST_ASSERT_TRUE(settings::key_field_reset(rep));
  TEST_ASSERT_EQUAL_STRING("inna-siec", out.wifi_ssid);
  using settings::SecretKeyAction;
  using settings::StoredState;
  TEST_ASSERT_EQUAL(static_cast<int>(SecretKeyAction::DeriveFromMac),
                    static_cast<int>(settings::secret_key_action(StoredState::Loaded, out.grenton_pass[0] == '\0',
                                                                 settings::key_field_reset(rep))));
  TEST_ASSERT_EQUAL(static_cast<int>(SecretKeyAction::GenerateAndSave),
                    static_cast<int>(settings::secret_key_action(StoredState::Loaded, true, false)));
  TEST_ASSERT_FALSE(settings::may_save(StoredState::Loaded, settings::SaveSource::Automatic, true));
  TEST_ASSERT_TRUE(settings::may_save(StoredState::Loaded, settings::SaveSource::User, true));
  TEST_ASSERT_TRUE(settings::may_save(StoredState::Loaded, settings::SaveSource::Automatic, false));
  settings::ReplacedFields other;
  other.count = 1;
  std::strcpy(other.names[0], "time_zone");
  TEST_ASSERT_FALSE(settings::key_field_reset(other));
}

// Round trip: a record with one bad field loads, is saved and loads again into exactly the same settings.
void test_lenient_round_trip_keeps_fields()
{
  JsonDocument doc;
  bad_record(doc, 1);
  doc["screen_off_s"] = 120;
  Settings first{};
  settings::ReplacedFields rep;
  TEST_ASSERT_TRUE(settings::apply_stored_json_lenient(defaults(), doc.as<JsonObject>(), first, rep).ok());
  JsonDocument saved;
  settings::to_json(first, saved.to<JsonObject>(), settings::Secrets::Include);
  Settings second{};
  settings::ReplacedFields rep2;
  TEST_ASSERT_TRUE(settings::apply_stored_json_lenient(defaults(), saved.as<JsonObject>(), second, rep2).ok());
  TEST_ASSERT_EQUAL_UINT8(0, rep2.count);
  TEST_ASSERT_EQUAL_MEMORY(&first, &second, sizeof first);
  TEST_ASSERT_EQUAL_UINT32(120, second.screen_off_s);
}

// Runs the tests of this suite.
// validate() on a Settings value set directly (the stored and web paths cannot carry these values): a non-printable
// Wi-Fi password, a printable password of 64 non-hex characters, an NTP
// server starting with '.' or '-', an unknown uplink or AP mode, a serial above 0x7fffffff and an identity outside the
// enum each give their error and field.
void test_validate_direct_identity_fields()
{
  struct Case
  {
    void (*edit)(Settings &s);
    Error error;
    const char *field;
  };
  const Case cases[] = {
      {[](Settings &s) { std::strcpy(s.wifi_pass, "haslo\x01wifi"); }, Error::WifiPassInvalid, "wifi_pass"},
      {[](Settings &s) { std::memset(s.wifi_pass, 'z', 64); s.wifi_pass[64] = '\0'; }, Error::WifiPassInvalid,
       "wifi_pass"},
      {[](Settings &s) { std::strcpy(s.ntp_server, ".pool.ntp.org"); }, Error::NtpServerInvalid, "ntp_server"},
      {[](Settings &s) { std::strcpy(s.ntp_server, "-pool"); }, Error::NtpServerInvalid, "ntp_server"},
      {[](Settings &s) { std::strcpy(s.ntp_server, ""); }, Error::NtpServerInvalid, "ntp_server"},
      {[](Settings &s) { std::strcpy(s.net_uplink, "lte"); }, Error::NetUplinkInvalid, "net_uplink"},
      {[](Settings &s) { std::strcpy(s.ap_mode, "always"); }, Error::ApModeInvalid, "ap_mode"},
      {[](Settings &s) { s.grenton_sn = 0x80000000u; }, Error::GrentonSnInvalid, "clu_sn"},
      {[](Settings &s) { s.grenton_identity = static_cast<settings::GrentonIdentity>(7); },
       Error::GrentonIdentityInvalid, "clu_identity"},
  };
  for (const Case &c : cases)
  {
    Settings s = defaults();
    c.edit(s);
    const settings::ValidationResult r = settings::validate(s);
    assert_error(c.error, r);
    TEST_ASSERT_EQUAL_STRING(c.field, r.field);
  }
}

// validate() of the address fields set directly: in mode "static" a missing address or mask, and a bad gateway or
// second DNS; in mode "clu" an OM address without a mask and bad OM gateway, DNS 1 and DNS 2 (leading zero, which
// the gateway/DNS check refuses).  A mask with a leading zero is refused before its bits are looked at.
void test_validate_direct_address_fields()
{
  struct Case
  {
    void (*edit)(Settings &s);
    Error error;
    const char *field;
  };
  const Case cases[] = {
      {[](Settings &s) { std::strcpy(s.ip_mode, "static"); }, Error::IpAddrInvalid, "ip_addr"},
      {[](Settings &s) { std::strcpy(s.ip_mode, "static"); std::strcpy(s.ip_addr, "10.0.0.5"); }, Error::IpMaskInvalid,
       "ip_mask"},
      {[](Settings &s) {
         std::strcpy(s.ip_mode, "static");
         std::strcpy(s.ip_addr, "10.0.0.5");
         std::strcpy(s.ip_mask, "255.255.255.0");
         std::strcpy(s.ip_dns2, "10.0.0.01");
       },
       Error::IpDns2Invalid, "ip_dns2"},
      {[](Settings &s) { std::strcpy(s.om_ip_addr, "10.0.0.7"); }, Error::OmIpMaskInvalid, "om_ip_mask"},
      {[](Settings &s) { std::strcpy(s.om_ip_mask, "255.255.0255.0"); }, Error::OmIpMaskInvalid, "om_ip_mask"},
      {[](Settings &s) { std::strcpy(s.om_ip_gw, "10.0.0.01"); }, Error::OmIpGwInvalid, "om_ip_gw"},
      {[](Settings &s) { std::strcpy(s.om_ip_dns1, "010.0.0.1"); }, Error::OmIpDns1Invalid, "om_ip_dns1"},
      {[](Settings &s) { std::strcpy(s.om_ip_dns2, "10.00.0.1"); }, Error::OmIpDns2Invalid, "om_ip_dns2"},
  };
  for (const Case &c : cases)
  {
    Settings s = defaults();
    c.edit(s);
    const settings::ValidationResult r = settings::validate(s);
    assert_error(c.error, r);
    TEST_ASSERT_EQUAL_STRING(c.field, r.field);
  }
}

// validate() of the MQTT credentials set directly: a control character in the user or the password is refused.
void test_validate_direct_mqtt_credentials()
{
  Settings s = defaults();
  std::strcpy(s.mqtt_user, "user\x1f");
  settings::ValidationResult r = settings::validate(s);
  assert_error(Error::MqttUserInvalid, r);
  TEST_ASSERT_EQUAL_STRING("mqtt_user", r.field);
  s = defaults();
  std::strcpy(s.mqtt_pass, "pass\x0a");
  r = settings::validate(s);
  assert_error(Error::MqttPassInvalid, r);
  TEST_ASSERT_EQUAL_STRING("mqtt_pass", r.field);
}

// ipv4_mask_valid() with a null pointer follows allow_empty; a mask of 0.0.0.0 and a non-contiguous one are refused.
void test_ipv4_mask_null_zero_and_holes()
{
  TEST_ASSERT_TRUE(settings::ipv4_mask_valid(nullptr, true));
  TEST_ASSERT_FALSE(settings::ipv4_mask_valid(nullptr, false));
  TEST_ASSERT_FALSE(settings::ipv4_mask_valid("0.0.0.0"));
  TEST_ASSERT_FALSE(settings::ipv4_mask_valid("255.0.255.0"));
  TEST_ASSERT_TRUE(settings::ipv4_mask_valid("255.255.255.255"));
}

namespace
{

// Runs migrate_product_hostname() on `in`; `out` receives the result (unchanged "?" when not renamed).
settings::HostnameMigration migrate_host(const char *in, char (&out)[settings::kHostnameMax + 1])
{
  std::snprintf(out, sizeof(out), "?");
  return settings::migrate_product_hostname(in, out, sizeof(out));
}

} // namespace

// The product hostname migration (Z-934, op. 2026-11-06): "panel" and "panel-…" in any case become "openclu…",
// the rest of the name unchanged.
void test_migrate_product_hostname_renames()
{
  char out[settings::kHostnameMax + 1];
  TEST_ASSERT_TRUE(migrate_host("panel", out) == settings::HostnameMigration::Renamed);
  TEST_ASSERT_EQUAL_STRING("openclu", out);
  TEST_ASSERT_TRUE(migrate_host("panel-xyz", out) == settings::HostnameMigration::Renamed);
  TEST_ASSERT_EQUAL_STRING("openclu-xyz", out);
  TEST_ASSERT_TRUE(migrate_host("Panel-AbC", out) == settings::HostnameMigration::Renamed);
  TEST_ASSERT_EQUAL_STRING("openclu-AbC", out);
  TEST_ASSERT_TRUE(migrate_host("PANEL", out) == settings::HostnameMigration::Renamed);
  TEST_ASSERT_EQUAL_STRING("openclu", out);
}

// Custom, "panel"-prefixed custom, empty, null and already migrated names stay; the second boot finds nothing.
void test_migrate_product_hostname_other_names_untouched()
{
  char out[settings::kHostnameMax + 1];
  for (const char *name : {"kuchnia", "panelka", "", "openclu-1", "my-panel"})
  {
    TEST_ASSERT_TRUE(migrate_host(name, out) == settings::HostnameMigration::None);
    TEST_ASSERT_EQUAL_STRING("?", out);
  }
  TEST_ASSERT_TRUE(migrate_host(nullptr, out) == settings::HostnameMigration::None);
  TEST_ASSERT_TRUE(migrate_host("panel-1", out) == settings::HostnameMigration::Renamed);
  char again[settings::kHostnameMax + 1];
  TEST_ASSERT_TRUE(migrate_host(out, again) == settings::HostnameMigration::None);
}

// Length boundary: a result of exactly 32 characters is accepted, 33 keeps the name; an invalid result and a too
// small output buffer keep it too.
void test_migrate_product_hostname_length_limit()
{
  char out[settings::kHostnameMax + 1];
  const char *fits = "panel-123456789012345678901234"; // 30 chars -> 32
  TEST_ASSERT_TRUE(migrate_host(fits, out) == settings::HostnameMigration::Renamed);
  TEST_ASSERT_EQUAL_STRING("openclu-123456789012345678901234", out);
  const char *too_long = "panel-1234567890123456789012345"; // 31 chars -> 33
  TEST_ASSERT_TRUE(migrate_host(too_long, out) == settings::HostnameMigration::Kept);
  TEST_ASSERT_EQUAL_STRING("?", out);
  TEST_ASSERT_TRUE(migrate_host("panel-", out) == settings::HostnameMigration::Kept);
  char small[7];
  TEST_ASSERT_TRUE(settings::migrate_product_hostname("panel", small, sizeof(small)) ==
                   settings::HostnameMigration::Kept);
  TEST_ASSERT_TRUE(settings::migrate_product_hostname("panel", nullptr, 0) == settings::HostnameMigration::Kept);
}

// Load path round trip of a 0.11.x record: hostname "panel" becomes "openclu", the old name is reported, every other
// stored value (incl. a stored MQTT prefix) stays; the saved record loaded again needs no migration.
void test_migrate_stored_hostname_round_trip()
{
  JsonDocument stored;
  deserializeJson(stored, R"({"hostname":"panel","screen_off_s":300,"mqtt_prefix":"/cluBridge/panel",)"
                          R"("ip_mode":"static","ip_addr":"192.168.1.20","ip_mask":"255.255.255.0"})");
  char old_host[settings::kHostnameMax + 1] = {};
  TEST_ASSERT_TRUE(settings::migrate_stored_hostname(stored.as<JsonObject>(), old_host, sizeof(old_host)) ==
                   settings::HostnameMigration::Renamed);
  TEST_ASSERT_EQUAL_STRING("panel", old_host);
  std::string json;
  serializeJson(stored, json);
  TEST_ASSERT_EQUAL_STRING(R"({"hostname":"openclu","screen_off_s":300,"mqtt_prefix":"/cluBridge/panel",)"
                           R"("ip_mode":"static","ip_addr":"192.168.1.20","ip_mask":"255.255.255.0"})",
                           json.c_str());
  const Settings base = defaults();
  Settings loaded;
  TEST_ASSERT_TRUE(settings::apply_stored_json(base, stored.as<JsonObjectConst>(), loaded, nullptr).ok());
  TEST_ASSERT_EQUAL_STRING("openclu", loaded.hostname);
  TEST_ASSERT_EQUAL_STRING("/cluBridge/panel", loaded.mqtt_prefix);
  JsonDocument saved;
  settings::to_json(loaded, saved.to<JsonObject>(), settings::Secrets::Include);
  std::string saved_json;
  serializeJson(saved, saved_json);
  JsonDocument fresh;
  deserializeJson(fresh, saved_json);
  char again[settings::kHostnameMax + 1] = {};
  TEST_ASSERT_TRUE(settings::migrate_stored_hostname(fresh.as<JsonObject>(), again, sizeof(again)) ==
                   settings::HostnameMigration::None);
  TEST_ASSERT_EQUAL_STRING("", again);
  Settings reloaded;
  TEST_ASSERT_TRUE(settings::apply_stored_json(base, fresh.as<JsonObjectConst>(), reloaded, nullptr).ok());
  JsonDocument resaved;
  settings::to_json(reloaded, resaved.to<JsonObject>(), settings::Secrets::Include);
  std::string resaved_json;
  serializeJson(resaved, resaved_json);
  TEST_ASSERT_EQUAL_STRING(saved_json.c_str(), resaved_json.c_str());
}

// A record whose new name would be too long reports the kept name and stays unchanged; a record without a hostname
// and a null document need nothing.
void test_migrate_stored_hostname_kept_and_missing()
{
  JsonDocument stored;
  deserializeJson(stored, R"({"hostname":"Panel-1234567890123456789012345"})");
  char old_host[settings::kHostnameMax + 1] = {};
  TEST_ASSERT_TRUE(settings::migrate_stored_hostname(stored.as<JsonObject>(), old_host, sizeof(old_host)) ==
                   settings::HostnameMigration::Kept);
  TEST_ASSERT_EQUAL_STRING("Panel-1234567890123456789012345", old_host);
  TEST_ASSERT_EQUAL_STRING("Panel-1234567890123456789012345", stored["hostname"].as<const char *>());
  deserializeJson(stored, R"({"screen_off_s":300})");
  TEST_ASSERT_TRUE(settings::migrate_stored_hostname(stored.as<JsonObject>(), nullptr, 0) ==
                   settings::HostnameMigration::None);
  TEST_ASSERT_TRUE(settings::migrate_stored_hostname(JsonObject(), nullptr, 0) == settings::HostnameMigration::None);
}

// With an empty MQTT prefix the effective prefix follows the migrated hostname (Z-934).
void test_migrated_hostname_default_mqtt_prefix()
{
  char out[settings::kHostnameMax + 1];
  TEST_ASSERT_TRUE(migrate_host("panel", out) == settings::HostnameMigration::Renamed);
  char prefix[64];
  TEST_ASSERT_TRUE(mqtt_model::effective_prefix(prefix, sizeof(prefix), "", out));
  TEST_ASSERT_EQUAL_STRING("/cluBridge/openclu", prefix);
}

// The Wi-Fi setup wizard patch: network, password and the DHCP mode "clu", nothing else; the host name and the static
// address stay; an empty password stores an open network.
void test_wifi_setup_patch()
{
  settings::Settings values = defaults();
  std::strcpy(values.wifi_ssid, "Old");
  std::strcpy(values.wifi_pass, "oldpass123");
  std::strcpy(values.ip_mode, "static");
  std::strcpy(values.ip_addr, "192.0.2.10");
  std::strcpy(values.hostname, "dev1");
  JsonDocument patch;
  settings::wifi_setup_patch("Home 5", "newpass123", patch.to<JsonObject>());
  settings::Settings out;
  TEST_ASSERT_TRUE(settings::apply_json(values, patch.as<JsonObjectConst>(), out).ok());
  TEST_ASSERT_EQUAL_STRING("Home 5", out.wifi_ssid);
  TEST_ASSERT_EQUAL_STRING("newpass123", out.wifi_pass);
  TEST_ASSERT_EQUAL_STRING("clu", out.ip_mode);
  TEST_ASSERT_EQUAL_STRING("192.0.2.10", out.ip_addr);
  TEST_ASSERT_EQUAL_STRING("dev1", out.hostname);
  TEST_ASSERT_EQUAL_UINT(3, patch.as<JsonObjectConst>().size());
  JsonDocument open_net;
  settings::wifi_setup_patch("Cafe", "", open_net.to<JsonObject>());
  settings::Settings open_out;
  TEST_ASSERT_TRUE(settings::apply_json(out, open_net.as<JsonObjectConst>(), open_out).ok());
  TEST_ASSERT_EQUAL_STRING("Cafe", open_out.wifi_ssid);
  TEST_ASSERT_EQUAL_STRING("", open_out.wifi_pass);
}

// Runs every test of the suite.
// The settings NTP server limit equals the CLU NTPServer limit it copies.
void test_ntp_server_max_equals_clu_limit()
{
  TEST_ASSERT_EQUAL_UINT32(grenton::runtime::clu_object::kNtpServerMax, settings::kNtpServerMax);
}

// The highest clu_sn equals the device serial number maximum it copies.
void test_clu_sn_max_equals_device_max()
{
  TEST_ASSERT_EQUAL_UINT32(grenton::devices::kSnMax, settings::kCluSnMax);
}

// Runs every settings model test with Unity; returns the Unity failure count.
// Z-1009: the default hostname is "openclu-" + the last MAC byte in lowercase hex, a valid portal slug.
void test_default_hostname_from_mac()
{
  char name[settings::kHostnameMax + 1];
  settings::default_hostname(0x0c, name, sizeof name);
  TEST_ASSERT_EQUAL_STRING("openclu-0c", name);
  settings::default_hostname(0xAB, name, sizeof name);
  TEST_ASSERT_EQUAL_STRING("openclu-ab", name);
}

// Z-1009: the shared default "openclu" (any case) moves to the board name once; other names stay.
void test_move_default_hostname()
{
  JsonDocument doc;
  doc["hostname"] = "OpenClu";
  TEST_ASSERT_TRUE(settings::move_default_hostname(doc.as<JsonObject>(), "openclu-0c"));
  TEST_ASSERT_EQUAL_STRING("openclu-0c", doc["hostname"].as<const char *>());
  TEST_ASSERT_FALSE(settings::move_default_hostname(doc.as<JsonObject>(), "openclu-0c"));
  doc["hostname"] = "openclu-kuchnia";
  TEST_ASSERT_FALSE(settings::move_default_hostname(doc.as<JsonObject>(), "openclu-0c"));
  TEST_ASSERT_EQUAL_STRING("openclu-kuchnia", doc["hostname"].as<const char *>());
  JsonDocument empty;
  TEST_ASSERT_FALSE(settings::move_default_hostname(empty.to<JsonObject>(), "openclu-0c"));
}

// Runs every test of the settings model.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_defaults_are_valid);
  RUN_TEST(test_validate_direct_identity_fields);
  RUN_TEST(test_validate_direct_address_fields);
  RUN_TEST(test_validate_direct_mqtt_credentials);
  RUN_TEST(test_ipv4_mask_null_zero_and_holes);
  RUN_TEST(test_defaults_without_secrets_are_valid);
  RUN_TEST(test_factory_seed_has_no_network_and_no_password);
  RUN_TEST(test_hostname_rules);
  RUN_TEST(test_partial_update_changes_only_given_fields);
  RUN_TEST(test_unknown_keys_are_ignored);
  RUN_TEST(test_invalid_update_leaves_output_untouched);
  RUN_TEST(test_type_mismatch_is_reported);
  RUN_TEST(test_too_long_string_is_rejected);
  RUN_TEST(test_wifi_password_rules);
  RUN_TEST(test_password_fields_ignored_outside_stored);
  RUN_TEST(test_power_ranges);
  RUN_TEST(test_grenton_settings);
  RUN_TEST(test_grenton_pass_length_boundaries);
  RUN_TEST(test_grenton_sn_boundaries);
  RUN_TEST(test_clu_sn_answer);
  RUN_TEST(test_grenton_pass_charset);
  RUN_TEST(test_grenton_pass_generate);
  RUN_TEST(test_grenton_pass_derive);
  RUN_TEST(test_grenton_pass_derive_device_seed);
  RUN_TEST(test_secret_key_action);
  RUN_TEST(test_may_save);
  RUN_TEST(test_time_zone_and_ntp_validation);
  RUN_TEST(test_legacy_tz_is_migrated);
  RUN_TEST(test_time_zone_table);
  RUN_TEST(test_json_without_secrets_hides_passwords);
  RUN_TEST(test_json_with_secrets_carries_grenton_pass);
  RUN_TEST(test_round_trip_with_secrets);
  RUN_TEST(test_json_copies_strings_from_temporary);
  RUN_TEST(test_ip_settings);
  // Nowe testy punktu 1: tryb grenton, om_*, effective_ip
  RUN_TEST(test_ip_mode_dhcp);
  RUN_TEST(test_clear_om_address);
  RUN_TEST(test_ip_mode_static_requires_addr_and_mask);
  RUN_TEST(test_ip_mode_grenton_no_addr_is_valid);
  RUN_TEST(test_ip_mode_grenton_with_addr_valid);
  RUN_TEST(test_ip_mode_grenton_bad_mask_rejected);
  RUN_TEST(test_ip_mode_grenton_zero_addr_rejected);
  RUN_TEST(test_migration_0_1_81_static_migrates_to_grenton);
  RUN_TEST(test_migration_0_1_82_static_stays_static);
  RUN_TEST(test_migration_0_1_82_grenton_stays_grenton);
  RUN_TEST(test_partial_ip_mode_static_keeps_static_addr);
  RUN_TEST(test_partial_time_zone_keeps_static_mode);
  RUN_TEST(test_apply_web_json_ignores_om_ip_fields);
  RUN_TEST(test_apply_web_json_updates_user_fields);
  RUN_TEST(test_ui_ip_mode_choice);
  RUN_TEST(test_ipv4_valid_octet_classes);
  RUN_TEST(test_parse_ipv4_and_validators);
  RUN_TEST(test_default_ip_mode_is_grenton);
  RUN_TEST(test_effective_ip_dhcp);
  RUN_TEST(test_effective_ip_grenton_no_addr);
  RUN_TEST(test_effective_ip_grenton_with_addr);
  RUN_TEST(test_effective_ip_static);
  RUN_TEST(test_effective_ip_empty_dns2_stays_empty);
  RUN_TEST(test_screen_mode_default_is_smartpanel);
  RUN_TEST(test_smartpanel_skin_default_is_leather);
  RUN_TEST(test_screen_mode_service_is_valid);
  RUN_TEST(test_screen_mode_invalid_is_rejected);
  RUN_TEST(test_smartpanel_skin_valid_ids);
  RUN_TEST(test_smartpanel_skin_invalid_is_rejected);
  RUN_TEST(test_screen_settings_round_trip);
  RUN_TEST(test_cpu_clock_default_is_auto);
  RUN_TEST(test_default_hostname_from_mac);
  RUN_TEST(test_move_default_hostname);
  RUN_TEST(test_cpu_clock_stored_240_moves_to_auto);
  RUN_TEST(test_cpu_clock_migration_keeps_choices);
  RUN_TEST(test_cpu_clock_rev_stored_only);
  RUN_TEST(test_cpu_clock_accepts_every_value);
  RUN_TEST(test_cpu_clock_rejects_other_values);
  RUN_TEST(test_cpu_clock_too_long_or_wrong_type);
  RUN_TEST(test_cpu_clock_stored_round_trip);
  RUN_TEST(test_smartpanel_skin_ids_0_3_3);
  RUN_TEST(test_smartpanel_skin_message_lists_ids);
  RUN_TEST(test_smartpanel_skin_stored_light_wood_falls_back);
  RUN_TEST(test_smartpanel_skin_stored_valid_kept);
  RUN_TEST(test_error_message_table_covers_every_error);
  RUN_TEST(test_mqtt_defaults);
  RUN_TEST(test_mqtt_url_rules);
  RUN_TEST(test_mqtt_keepalive_range);
  RUN_TEST(test_mqtt_timeout_default_and_range);
  RUN_TEST(test_mqtt_timeout_round_trip);
  RUN_TEST(test_mqtt_publish_defaults);
  RUN_TEST(test_mqtt_temps_period_range);
  RUN_TEST(test_mqtt_prefix_rule);
  RUN_TEST(test_mqtt_temps_base_migration);
  RUN_TEST(test_mqtt_publish_round_trip);
  RUN_TEST(test_ow_calibration_field);
  RUN_TEST(test_ow_calibration_after_error);
  RUN_TEST(test_mqtt_prefix_client_id_tls_mode);
  RUN_TEST(test_mqtt_password_secret_and_round_trip);
  RUN_TEST(test_net_uplink_defaults_per_board);
  RUN_TEST(test_settings_json_same_keys_eth_and_wifi_board);
  RUN_TEST(test_fallback_net_both_fields);
  RUN_TEST(test_fallback_net_per_field);
  RUN_TEST(test_net_uplink_ap_mode_values);
  RUN_TEST(test_net_uplink_board_validation);
  RUN_TEST(test_mqtts_refused_without_tls);
  RUN_TEST(test_net_uplink_round_trip);
  RUN_TEST(test_stored_old_default_hostname_kept);
  RUN_TEST(test_rename_legacy_names_moves_values);
  RUN_TEST(test_rename_legacy_names_new_key_wins);
  RUN_TEST(test_rename_legacy_names_nothing_to_rename);
  RUN_TEST(test_rename_legacy_names_round_trip);
  RUN_TEST(test_migrate_product_hostname_renames);
  RUN_TEST(test_migrate_product_hostname_other_names_untouched);
  RUN_TEST(test_migrate_product_hostname_length_limit);
  RUN_TEST(test_migrate_stored_hostname_round_trip);
  RUN_TEST(test_migrate_stored_hostname_kept_and_missing);
  RUN_TEST(test_migrated_hostname_default_mqtt_prefix);
  RUN_TEST(test_network_change_in_grenton_mode_goes_dhcp);
  RUN_TEST(test_grenton_identity_values_and_round_trip);
  RUN_TEST(test_grenton_identity_per_feature_flag);
  RUN_TEST(test_fallback_identity_gate_without_modbus);
  RUN_TEST(test_fallback_identity_keeps_allowed_and_full_list);
  RUN_TEST(test_copy_network_fields_only_network);
  RUN_TEST(test_wifi_setup_patch);
  RUN_TEST(test_field_sets_json);
  RUN_TEST(test_field_sets_apply);
  RUN_TEST(test_field_sets_validate);
  RUN_TEST(test_field_set_identity_json);
  RUN_TEST(test_field_set_identity_ignored_on_input);
  RUN_TEST(test_field_set_identity_validate);
  RUN_TEST(test_field_groups_type_errors);
  RUN_TEST(test_mqtt_group_checks);
  RUN_TEST(test_tfbus_defaults);
  RUN_TEST(test_tfbus_sn_validation);
  RUN_TEST(test_tfbus_baud_validation);
  RUN_TEST(test_tfbus_sensor_defaults);
  RUN_TEST(test_tfbus_sensor_validation);
  RUN_TEST(test_tfbus_sensor_apply);
  RUN_TEST(test_tfbus_sensor_round_trip);
  RUN_TEST(test_tfbus_module_value_invalid);
  RUN_TEST(test_tfbus_offered_mask);
  RUN_TEST(test_tfbus_json_round_trip);
  RUN_TEST(test_tfbus_apply_errors);
  RUN_TEST(test_tfbus_absent_without_group);
  RUN_TEST(test_tfbus_fallback);
  RUN_TEST(test_tfbus_error_texts);
  RUN_TEST(test_lenient_no_bad_field);
  RUN_TEST(test_lenient_one_bad_field);
  RUN_TEST(test_lenient_eight_bad_fields);
  RUN_TEST(test_lenient_nine_bad_fields);
  RUN_TEST(test_lenient_unknown_field_unreadable);
  RUN_TEST(test_lenient_round_trip_keeps_fields);
  RUN_TEST(test_lenient_bad_secret_key_no_save);
  RUN_TEST(test_ntp_server_max_equals_clu_limit);
  RUN_TEST(test_clu_sn_max_equals_device_max);
  return UNITY_END();
}

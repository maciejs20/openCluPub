// Changed-group decision tests (lib/core/settings_model settings_diff.cpp, Z-933 K-09): equal settings raise nothing,
// every field raises its group bit, the address alone is kChangedIpOnly and together with a network field only
// kChangedNetwork, and two groups changed at once raise both bits.
// Run: bash .claude/skills/openclu-coding/test.sh test_settings_diff
#include <unity.h>

#include <cstdio>
#include <cstdint>

#include "settings_diff.h"
#include "settings_model.h"

using settings::Settings;

namespace
{

Settings s_a;
Settings s_b;

// Copies `text` into the char array `field` (bounded).
template <std::size_t N> void set(char (&field)[N], const char *text)
{
  std::snprintf(field, N, "%s", text);
}

// Asserts that changing `s_b` by `change` (from equal settings) raises exactly `bits`.
template <typename F> void expect_bits(uint32_t bits, F change)
{
  s_b = s_a;
  change(s_b);
  TEST_ASSERT_EQUAL_HEX32(bits, settings::diff(s_a, s_b));
}

} // namespace

// Starts every test from two equal default settings.
void setUp()
{
  s_a = Settings{};
  s_b = Settings{};
}

// Nothing to free.
void tearDown() {}

// Equal settings raise no bit.
void test_equal_settings_raise_nothing()
{
  TEST_ASSERT_EQUAL_HEX32(0, settings::diff(s_a, s_b));
}

// Each network field raises kChangedNetwork.
void test_network_fields()
{
  expect_bits(settings::kChangedNetwork, [](Settings &s) { set(s.hostname, "panel2"); });
  expect_bits(settings::kChangedNetwork, [](Settings &s) { set(s.wifi_ssid, "net"); });
  expect_bits(settings::kChangedNetwork, [](Settings &s) { set(s.wifi_pass, "secret1!"); });
  expect_bits(settings::kChangedNetwork, [](Settings &s) { set(s.net_uplink, "eth"); });
  expect_bits(settings::kChangedNetwork, [](Settings &s) { set(s.ap_mode, "off"); });
}

// Each own address field and each address set by Object Manager raises kChangedIpOnly.
void test_address_fields_alone_are_ip_only()
{
  expect_bits(settings::kChangedIpOnly, [](Settings &s) { set(s.ip_mode, "static"); });
  expect_bits(settings::kChangedIpOnly, [](Settings &s) { set(s.ip_addr, "192.168.1.2"); });
  expect_bits(settings::kChangedIpOnly, [](Settings &s) { set(s.ip_mask, "255.255.255.0"); });
  expect_bits(settings::kChangedIpOnly, [](Settings &s) { set(s.ip_gw, "192.168.1.1"); });
  expect_bits(settings::kChangedIpOnly, [](Settings &s) { set(s.ip_dns1, "192.168.1.1"); });
  expect_bits(settings::kChangedIpOnly, [](Settings &s) { set(s.ip_dns2, "192.168.1.1"); });
  expect_bits(settings::kChangedIpOnly, [](Settings &s) { set(s.om_ip_addr, "192.168.1.3"); });
  expect_bits(settings::kChangedIpOnly, [](Settings &s) { set(s.om_ip_mask, "255.255.0.0"); });
  expect_bits(settings::kChangedIpOnly, [](Settings &s) { set(s.om_ip_gw, "192.168.1.1"); });
  expect_bits(settings::kChangedIpOnly, [](Settings &s) { set(s.om_ip_dns1, "192.168.1.1"); });
  expect_bits(settings::kChangedIpOnly, [](Settings &s) { set(s.om_ip_dns2, "192.168.1.1"); });
}

// Network and address changed together: only kChangedNetwork (the full reconnect covers the address).
void test_network_with_address_is_network_only()
{
  expect_bits(settings::kChangedNetwork, [](Settings &s) {
    set(s.wifi_ssid, "net");
    set(s.ip_addr, "192.168.1.2");
  });
}

// Time and power fields raise their bits.
void test_time_power_fields()
{
  expect_bits(settings::kChangedTime, [](Settings &s) { s.time_zone += 1; });
  expect_bits(settings::kChangedTime, [](Settings &s) { set(s.ntp_server, "ntp.example"); });
  expect_bits(settings::kChangedPower, [](Settings &s) { s.screen_off_s += 1; });
  expect_bits(settings::kChangedPower, [](Settings &s) { s.deep_sleep_s += 1; });
  expect_bits(settings::kChangedPower, [](Settings &s) { s.deep_sleep_auto = !s.deep_sleep_auto; });
  expect_bits(settings::kChangedPower, [](Settings &s) { s.wake_interval_s += 1; });
}

// The CPU clock setting raises the power bit (applied live by the power module, 1.11.0).
void test_cpu_clock_raises_power()
{
  expect_bits(settings::kChangedPower, [](Settings &s) { set(s.cpu_clock, "240"); }); // default is "auto"
}

// Every part of the admin hash and the legacy clear password raise the auth bit (Z-915).
void test_admin_hash_raises_auth()
{
  expect_bits(settings::kChangedAuth, [](Settings &s) { s.admin_hash.iterations = 10000; });
  expect_bits(settings::kChangedAuth, [](Settings &s) { s.admin_hash.salt[15] = 1; });
  expect_bits(settings::kChangedAuth, [](Settings &s) { s.admin_hash.hash[0] = 1; });
  expect_bits(settings::kChangedAuth, [](Settings &s) { set(s.legacy_admin_pass, "stare"); });
}

// CLU, screen and 1-Wire fields raise their bits.
void test_clu_screen_onewire_fields()
{
  expect_bits(settings::kChangedGrenton, [](Settings &s) { s.grenton_sn += 1; });
  expect_bits(settings::kChangedGrenton, [](Settings &s) { set(s.grenton_pass, "key"); });
  expect_bits(settings::kChangedGrenton,
              [](Settings &s) { s.grenton_identity = settings::GrentonIdentity::GateModbus; });
  expect_bits(settings::kChangedScreen, [](Settings &s) { set(s.screen_mode, "x"); });
  expect_bits(settings::kChangedScreen, [](Settings &s) { set(s.smartpanel_skin, "x"); });
  expect_bits(settings::kChangedOneWire, [](Settings &s) { s.ow_calibration = !s.ow_calibration; });
}

// Every MQTT field, also the mirror and temperature ones, raises kChangedMqtt.
void test_mqtt_fields()
{
  expect_bits(settings::kChangedMqtt, [](Settings &s) { s.mqtt_enabled = !s.mqtt_enabled; });
  expect_bits(settings::kChangedMqtt, [](Settings &s) { set(s.mqtt_url, "mqtt://b"); });
  expect_bits(settings::kChangedMqtt, [](Settings &s) { set(s.mqtt_user, "u"); });
  expect_bits(settings::kChangedMqtt, [](Settings &s) { set(s.mqtt_pass, "p"); });
  expect_bits(settings::kChangedMqtt, [](Settings &s) { set(s.mqtt_prefix, "x"); });
  expect_bits(settings::kChangedMqtt, [](Settings &s) { set(s.mqtt_client_id, "c"); });
  expect_bits(settings::kChangedMqtt, [](Settings &s) { s.mqtt_keepalive_s += 1; });
  expect_bits(settings::kChangedMqtt, [](Settings &s) { set(s.mqtt_tls_verify, "x"); });
  expect_bits(settings::kChangedMqtt, [](Settings &s) { s.mqtt_timeout_s += 1; });
  expect_bits(settings::kChangedMqtt, [](Settings &s) { s.mqtt_mirror_outputs = !s.mqtt_mirror_outputs; });
  expect_bits(settings::kChangedMqtt, [](Settings &s) { s.mqtt_mirror_inputs = !s.mqtt_mirror_inputs; });
  expect_bits(settings::kChangedMqtt, [](Settings &s) { s.mqtt_temps_enabled = !s.mqtt_temps_enabled; });
  expect_bits(settings::kChangedMqtt, [](Settings &s) { s.mqtt_temps_period_s += 1; });
}

// TF-Bus module fields raise kChangedTfbus, the sensor values kChangedTfbusSensors.
void test_tfbus_fields()
{
  expect_bits(settings::kChangedTfbus, [](Settings &s) { s.tfbus_module = settings::TfbusModule::Io8; });
  expect_bits(settings::kChangedTfbus, [](Settings &s) { s.tfbus_sn += 1; });
  expect_bits(settings::kChangedTfbus, [](Settings &s) { s.tfbus_baud += 1; });
  expect_bits(settings::kChangedTfbusSensors, [](Settings &s) { s.tfbus_temp_c += 1; });
  expect_bits(settings::kChangedTfbusSensors, [](Settings &s) { s.tfbus_light += 1; });
}

// startupPortal fields raise kChangedPortal.
void test_portal_fields()
{
  expect_bits(settings::kChangedPortal, [](Settings &s) { s.portal_enabled = !s.portal_enabled; });
  expect_bits(settings::kChangedPortal, [](Settings &s) { set(s.portal_url, "http://p"); });
  expect_bits(settings::kChangedPortal, [](Settings &s) { set(s.portal_token, "t"); });
}

// Two groups changed in one save raise both bits.
void test_two_groups_raise_both_bits()
{
  expect_bits(settings::kChangedMqtt | settings::kChangedIpOnly, [](Settings &s) {
    set(s.mqtt_url, "mqtt://b");
    set(s.ip_addr, "192.168.1.2");
  });
}

// Runs the changed-group tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_equal_settings_raise_nothing);
  RUN_TEST(test_network_fields);
  RUN_TEST(test_address_fields_alone_are_ip_only);
  RUN_TEST(test_network_with_address_is_network_only);
  RUN_TEST(test_time_power_fields);
  RUN_TEST(test_cpu_clock_raises_power);
  RUN_TEST(test_admin_hash_raises_auth);
  RUN_TEST(test_clu_screen_onewire_fields);
  RUN_TEST(test_mqtt_fields);
  RUN_TEST(test_tfbus_fields);
  RUN_TEST(test_portal_fields);
  RUN_TEST(test_two_groups_raise_both_bits);
  return UNITY_END();
}

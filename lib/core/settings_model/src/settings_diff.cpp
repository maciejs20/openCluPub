// Changed-group decision of a settings save (settings_diff.h, Z-933 K-09; moved from src/core/config_store.cpp).
// Part of lib/core/settings_model; pure functions, any task.

#include "settings_diff.h"

#include <cstring>

namespace settings
{

namespace
{

// True when the host name, the Wi-Fi network (SSID, password), the uplink or the AP mode differ.
bool network_differs(const Settings &a, const Settings &b)
{
  return std::strcmp(a.hostname, b.hostname) != 0 || std::strcmp(a.wifi_ssid, b.wifi_ssid) != 0 ||
         std::strcmp(a.wifi_pass, b.wifi_pass) != 0 || std::strcmp(a.net_uplink, b.net_uplink) != 0 ||
         std::strcmp(a.ap_mode, b.ap_mode) != 0;
}

// True when the own address fields (ip_mode, ip_*) differ.
bool own_ip_differs(const Settings &a, const Settings &b)
{
  return std::strcmp(a.ip_mode, b.ip_mode) != 0 || std::strcmp(a.ip_addr, b.ip_addr) != 0 ||
         std::strcmp(a.ip_mask, b.ip_mask) != 0 || std::strcmp(a.ip_gw, b.ip_gw) != 0 ||
         std::strcmp(a.ip_dns1, b.ip_dns1) != 0 || std::strcmp(a.ip_dns2, b.ip_dns2) != 0;
}

// True when the address fields set by Object Manager (om_ip_*) differ.
bool om_ip_differs(const Settings &a, const Settings &b)
{
  return std::strcmp(a.om_ip_addr, b.om_ip_addr) != 0 || std::strcmp(a.om_ip_mask, b.om_ip_mask) != 0 ||
         std::strcmp(a.om_ip_gw, b.om_ip_gw) != 0 || std::strcmp(a.om_ip_dns1, b.om_ip_dns1) != 0 ||
         std::strcmp(a.om_ip_dns2, b.om_ip_dns2) != 0;
}

// True when the power timers or the CPU clock setting differ.
bool power_differs(const Settings &a, const Settings &b)
{
  return a.screen_off_s != b.screen_off_s || a.deep_sleep_s != b.deep_sleep_s ||
         a.deep_sleep_auto != b.deep_sleep_auto || a.wake_interval_s != b.wake_interval_s ||
         std::strcmp(a.cpu_clock, b.cpu_clock) != 0;
}

// kChangedRadio when the Wi-Fi roaming or the light sleep setting differs, else 0.
uint32_t radio_changes(const Settings &a, const Settings &b)
{
  return a.wifi_roaming != b.wifi_roaming || a.light_sleep != b.light_sleep ? static_cast<uint32_t>(kChangedRadio) : 0u;
}

// True when a mirror or temperature field of the MQTT group differs.
bool mqtt_publish_differs(const Settings &a, const Settings &b)
{
  return a.mqtt_mirror_outputs != b.mqtt_mirror_outputs || a.mqtt_mirror_inputs != b.mqtt_mirror_inputs ||
         a.mqtt_temps_enabled != b.mqtt_temps_enabled || a.mqtt_temps_period_s != b.mqtt_temps_period_s;
}

// True when a field of the MQTT group differs.
bool mqtt_differs(const Settings &a, const Settings &b)
{
  return a.mqtt_enabled != b.mqtt_enabled || std::strcmp(a.mqtt_url, b.mqtt_url) != 0 ||
         std::strcmp(a.mqtt_user, b.mqtt_user) != 0 || std::strcmp(a.mqtt_pass, b.mqtt_pass) != 0 ||
         std::strcmp(a.mqtt_prefix, b.mqtt_prefix) != 0 || std::strcmp(a.mqtt_client_id, b.mqtt_client_id) != 0 ||
         a.mqtt_keepalive_s != b.mqtt_keepalive_s || std::strcmp(a.mqtt_tls_verify, b.mqtt_tls_verify) != 0 ||
         a.mqtt_timeout_s != b.mqtt_timeout_s || mqtt_publish_differs(a, b);
}

// Changed bits of the TF-Bus module group (restart) and of its sensor values (live).
uint32_t tfbus_changes(const Settings &a, const Settings &b)
{
  uint32_t changed = 0;
  if (a.tfbus_module != b.tfbus_module || a.tfbus_sn != b.tfbus_sn || a.tfbus_baud != b.tfbus_baud)
  {
    changed |= kChangedTfbus;
  }
  if (a.tfbus_temp_c != b.tfbus_temp_c || a.tfbus_light != b.tfbus_light)
  {
    changed |= kChangedTfbusSensors;
  }
  return changed;
}

// Changed bit of the startupPortal fields.
uint32_t portal_changes(const Settings &a, const Settings &b)
{
  const bool differs = a.portal_enabled != b.portal_enabled || std::strcmp(a.portal_url, b.portal_url) != 0 ||
                       std::strcmp(a.portal_token, b.portal_token) != 0;
  return differs ? static_cast<uint32_t>(kChangedPortal) : 0u;
}

// Changed bit of the MQTT alarm gateway fields (gatealarm image).
uint32_t gate_alarm_changes(const Settings &a, const Settings &b)
{
  const bool differs = std::strcmp(a.gate_alarm_pub_prefix, b.gate_alarm_pub_prefix) != 0 ||
                       std::strcmp(a.gate_alarm_sub_prefix, b.gate_alarm_sub_prefix) != 0 ||
                       a.gate_alarm_arm != b.gate_alarm_arm || a.gate_alarm_disarm != b.gate_alarm_disarm ||
                       a.gate_alarm_outputs != b.gate_alarm_outputs || a.gate_alarm_scenes != b.gate_alarm_scenes ||
                       std::strcmp(a.gate_alarm_code, b.gate_alarm_code) != 0;
  return differs ? static_cast<uint32_t>(kChangedGateAlarm) : 0u;
}

// Changed bits of the groups other than network and address: time, power, auth, Grenton, screen, MQTT, 1-Wire,
// TF-Bus module, TF-Bus sensor values, startupPortal, MQTT alarm gateway.
uint32_t diff_other_groups(const Settings &a, const Settings &b)
{
  uint32_t changed = 0;
  if (a.time_zone != b.time_zone || std::strcmp(a.ntp_server, b.ntp_server) != 0)
  {
    changed |= kChangedTime;
  }
  if (power_differs(a, b))
  {
    changed |= kChangedPower;
  }
  // The admin hash, and the legacy clear password a migration clears (both decide admin_password_set, Z-915).
  if (a.admin_hash.iterations != b.admin_hash.iterations || a.admin_hash.salt != b.admin_hash.salt ||
      a.admin_hash.hash != b.admin_hash.hash || std::strcmp(a.legacy_admin_pass, b.legacy_admin_pass) != 0)
  {
    changed |= kChangedAuth;
  }
  if (a.grenton_sn != b.grenton_sn ||
      std::strcmp(a.grenton_pass, b.grenton_pass) != 0 ||
      a.grenton_identity != b.grenton_identity)
  {
    changed |= kChangedGrenton;
  }
  if (std::strcmp(a.screen_mode, b.screen_mode) != 0 || std::strcmp(a.smartpanel_skin, b.smartpanel_skin) != 0)
  {
    changed |= kChangedScreen;
  }
  if (mqtt_differs(a, b))
  {
    changed |= kChangedMqtt;
  }
  if (a.ow_calibration != b.ow_calibration)
  {
    changed |= kChangedOneWire;
  }
  return changed | tfbus_changes(a, b) | portal_changes(a, b) | gate_alarm_changes(a, b) | radio_changes(a, b);
}

} // namespace

// Returns a bitmask of Changed bits for every settings group where a and b differ (settings_diff.h).
uint32_t diff(const Settings &a, const Settings &b)
{
  uint32_t changed = diff_other_groups(a, b);
  const bool network_changed = network_differs(a, b);
  // A change of ip_mode, ip_* or om_* is kChangedIpOnly (unless the network changed as well).
  const bool ip_changed = own_ip_differs(a, b) || om_ip_differs(a, b);
  if (network_changed)
  {
    changed |= kChangedNetwork;
  }
  // Network and address changed: kChangedNetwork (full reconnect); the address alone: kChangedIpOnly.
  if (ip_changed && !network_changed)
  {
    changed |= kChangedIpOnly;
  }
  return changed;
}

} // namespace settings

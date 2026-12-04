#pragma once

// Changed-group decision of a settings save (Z-933, K-09): which listener groups a change from one Settings to
// another raises (full network reconnect or address only, restart groups, live groups).  Part of
// lib/core/settings_model; the bits are the argument of config_store listeners (src/core/config_store.h re-exports
// them).  Pure functions: any task.

#include <cstdint>

#include "settings_model.h"

namespace settings
{

// Changed-group bits (argument to config_store listeners).
enum Changed : uint32_t
{
  kChangedNetwork = 1u << 0, // hostname, Wi-Fi SSID/password, net_uplink, ap_mode (those two restart openClu)
  kChangedIpOnly = 1u << 1,  // ip_mode, ip_*, om_ip_* only (no network field changed with them)
  kChangedTime = 1u << 2,    // time_zone, ntp_server
  kChangedPower = 1u << 3,   // screen_off_s, deep_sleep_s, deep_sleep_auto, wake_interval_s, cpu_clock
  kChangedAuth = 1u << 4,    // admin_hash, legacy_admin_pass
  kChangedGrenton = 1u << 5, // grenton_sn, grenton_pass, grenton_identity (restarts openClu)
  kChangedScreen = 1u << 6,  // screen_mode, smartpanel_skin
  kChangedMqtt = 1u << 7,    // mqtt_* (broker of the MQTT plugin, "no data" time of its inputs)
  kChangedOneWire = 1u << 8, // ow_calibration (per-sensor correction of the 1-Wire thermometers)
  kChangedTfbus = 1u << 9,   // tfbus_module, tfbus_sn, tfbus_baud (restarts openClu: taken at start)
  kChangedTfbusSensors = 1u << 10, // tfbus_temp_c, tfbus_light (applied live by the tfbus task, no restart)
  kChangedPortal = 1u << 11, // portal_enabled, portal_url, portal_token (startupPortal registration, net task, live)
  kChangedGateAlarm = 1u << 12, // gate_alarm_* (MQTT alarm gateway of the gatealarm image, cluio task, live)
  kChangedRadio = 1u << 13,  // wifi_roaming, light_sleep (applied live by the app loop, Z-1023, Z-1018)
};

// Returns the Changed bits of every group where `a` and `b` differ; 0 when they are equal.  A change of the address
// fields alone is kChangedIpOnly; together with a network field only kChangedNetwork (full reconnect).
uint32_t diff(const Settings &a, const Settings &b);

} // namespace settings

#pragma once

// JSON keys of the settings record (lib/core/settings_model): one constant per key that the library uses in more
// than one place (reader, writer, error field, migration), so the stored file, GET /api/config and the error
// `field` of a refusal cannot drift apart.  A key used in one place only stays a literal at that place.
//
// Constants only: usable from any task.

namespace settings
{

inline constexpr char kAdminHashKey[] = "admin_hash";
inline constexpr char kAdminPassKey[] = "admin_pass";
inline constexpr char kApModeKey[] = "ap_mode";
inline constexpr char kCluIdentityKey[] = "clu_identity";
inline constexpr char kCluPassKey[] = "clu_pass";
inline constexpr char kCluSnKey[] = "clu_sn";
inline constexpr char kCpuClockKey[] = "cpu_clock";
// Stored only (NVS, backup), never in the API: revision of the cpu_clock default (Z-1012).
inline constexpr char kCpuClockRevKey[] = "cpu_clock_rev";
inline constexpr char kDeepSleepAutoKey[] = "deep_sleep_auto";
inline constexpr char kDeepSleepSKey[] = "deep_sleep_s";
inline constexpr char kGateAlarmArmKey[] = "gate_alarm_arm";
inline constexpr char kGateAlarmCodeKey[] = "gate_alarm_code";
inline constexpr char kGateAlarmDisarmKey[] = "gate_alarm_disarm";
inline constexpr char kGateAlarmOutputsKey[] = "gate_alarm_outputs";
inline constexpr char kGateAlarmPubPrefixKey[] = "gate_alarm_pub_prefix";
inline constexpr char kGateAlarmScenesKey[] = "gate_alarm_scenes";
inline constexpr char kGateAlarmSubPrefixKey[] = "gate_alarm_sub_prefix";
inline constexpr char kHashKey[] = "hash";
inline constexpr char kHostnameKey[] = "hostname";
inline constexpr char kIpAddrKey[] = "ip_addr";
inline constexpr char kIpDns1Key[] = "ip_dns1";
inline constexpr char kIpDns2Key[] = "ip_dns2";
inline constexpr char kIpGwKey[] = "ip_gw";
inline constexpr char kIpMaskKey[] = "ip_mask";
inline constexpr char kIpModeKey[] = "ip_mode";
inline constexpr char kIterationsKey[] = "iterations";
inline constexpr char kLightSleepKey[] = "light_sleep";
inline constexpr char kMqttClientIdKey[] = "mqtt_client_id";
inline constexpr char kMqttEnabledKey[] = "mqtt_enabled";
inline constexpr char kMqttKeepaliveSKey[] = "mqtt_keepalive_s";
inline constexpr char kMqttMirrorInputsKey[] = "mqtt_mirror_inputs";
inline constexpr char kMqttMirrorOutputsKey[] = "mqtt_mirror_outputs";
inline constexpr char kMqttPassKey[] = "mqtt_pass";
inline constexpr char kMqttPrefixKey[] = "mqtt_prefix";
inline constexpr char kMqttTempsEnabledKey[] = "mqtt_temps_enabled";
inline constexpr char kMqttTempsPeriodSKey[] = "mqtt_temps_period_s";
inline constexpr char kMqttTimeoutSKey[] = "mqtt_timeout_s";
inline constexpr char kMqttTlsVerifyKey[] = "mqtt_tls_verify";
inline constexpr char kMqttUrlKey[] = "mqtt_url";
inline constexpr char kMqttUserKey[] = "mqtt_user";
inline constexpr char kNetUplinkKey[] = "net_uplink";
inline constexpr char kNtpServerKey[] = "ntp_server";
inline constexpr char kOmIpAddrKey[] = "om_ip_addr";
inline constexpr char kOmIpDns1Key[] = "om_ip_dns1";
inline constexpr char kOmIpDns2Key[] = "om_ip_dns2";
inline constexpr char kOmIpGwKey[] = "om_ip_gw";
inline constexpr char kOmIpMaskKey[] = "om_ip_mask";
inline constexpr char kOwCalibrationKey[] = "ow_calibration";
inline constexpr char kPortalEnabledKey[] = "portal_enabled";
inline constexpr char kPortalTokenKey[] = "portal_token";
inline constexpr char kPortalUrlKey[] = "portal_url";
inline constexpr char kSaltKey[] = "salt";
inline constexpr char kScreenModeKey[] = "screen_mode";
inline constexpr char kScreenOffSKey[] = "screen_off_s";
inline constexpr char kSmartpanelSkinKey[] = "smartpanel_skin";
inline constexpr char kTfbusBaudKey[] = "tfbus_baud";
inline constexpr char kTfbusLightKey[] = "tfbus_light";
inline constexpr char kTfbusModuleKey[] = "tfbus_module";
inline constexpr char kTfbusSnKey[] = "tfbus_sn";
inline constexpr char kTfbusTempCKey[] = "tfbus_temp_c";
inline constexpr char kTimeZoneKey[] = "time_zone";
inline constexpr char kWifiRoamingKey[] = "wifi_roaming";
inline constexpr char kWakeIntervalSKey[] = "wake_interval_s";
inline constexpr char kWifiPassKey[] = "wifi_pass";
inline constexpr char kWifiSsidKey[] = "wifi_ssid";

} // namespace settings

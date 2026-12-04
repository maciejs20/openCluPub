#pragma once

// openClu's settings model: default values, validation, JSON serialisation.
//
// Pure logic (ArduinoJson, no Arduino/ESP-IDF) – tested on PC
// (test/native/core/test_settings). NVS storage and multi-task access: src/core/config_store.cpp.
//
// JSON format (snake_case keys) is simultaneously the NVS storage format,
// the web API (/api/config) and the backup format:
//  - unknown keys are ignored, missing ones stay unchanged
//    (partial update, forward and backward compatibility),
//  - secrets (passwords) exported only on request (NVS write); in the API
//    instead a flag "<field>_set" is returned.

#include <ArduinoJson.h>

#include "mqtt_text.h"
#include "portal_reg.h"
#include "time_zones.h"
#include "web_session.h"

#include <cstddef>
#include <cstdint>

namespace settings
{

// Address mode in which the Object Manager sets the address (DHCP until it does, D-06); the other mode is "static".
// Named "clu" since 0.10.0 (op. 2026-11-05: the trademark word leaves the image); the older name is renamed by
// rename_legacy_names().
inline constexpr char kIpModeClu[] = "clu";

constexpr uint16_t kSchemaVersion = 1;

constexpr size_t kHostnameMax = 32;
// An 802.11 SSID holds at most 32 bytes; cfg::kApSsidMax of the setup network repeats it (static_assert in
// src/app/app.cpp).
constexpr size_t kSsidMax = 32;
constexpr size_t kWifiPassMax = 64;
// Buffer of the clear admin password stored by firmware up to 0.10.x (legacy_admin_pass): 64 characters, the longest
// it accepted (Z-873), so every stored one loads for the migration to a hash (Z-915).
constexpr size_t kAdminPassMax = 64;
// NTP server: the CLU NTPServer buffer is 100 bytes (5.15.24 N:111648, feature 22, D-23).  Source of the value:
// grenton::runtime::clu_object::kNtpServerMax (clu_status.h); kept here so the settings model needs no CLU
// library, and the settings test test_ntp_server_max_equals_clu_limit keeps both equal.
constexpr size_t kNtpServerMax = 99;
constexpr size_t kIpModeMax = 7;      // 7 chars: "static" and "clu" fit, and the 7-char mode of firmware up to 0.9.x
constexpr size_t kIpv4Max = 15;
// screen_mode: "smartpanel" | "service"; "smartpanel" is the longest (10 chars)
constexpr size_t kScreenModeMax = 10;
// Revision of the cpu_clock default: 1 = 2.0.0, "240" of earlier firmware moved to "auto" once (Z-1012).
inline constexpr uint8_t kCpuClockRev = 1;
// cpu_clock: "80" | "160" | "240" | "auto" ("auto", 4 chars); default "auto" since 2.0.0 (Z-1012); a board without
// automatic clock lowering (Seed::cpu_auto false, Z-1014) offers no "auto" and defaults to "240"
constexpr size_t kCpuClockMax = 4;
// net_uplink: "auto" | "eth" | "wifi" (4 chars); ap_mode: "fallback" | "service" | "off" ("fallback", 8 chars)
constexpr size_t kNetUplinkMax = 4;
constexpr size_t kApModeMax = 8;
// smartpanel_skin: longest id is "light-wood" (10 chars) – removed in 0.3.3, but a stored value must still be read
// whole so apply_stored_json() can replace it by the default (longest current id: "dark-wood", 9 chars)
constexpr size_t kSmartpanelSkinMax = 10;

// MQTT broker (docs/clu-plugins.md 12.2): field lengths and the keepalive range.
constexpr size_t kMqttUrlMax = 96;       // "mqtts://" + host (63) + ":" + port (5) fits
constexpr size_t kMqttUserMax = 48;
constexpr size_t kMqttPassMax = 64;
constexpr size_t kMqttPrefixMax = 64;
constexpr size_t kMqttClientIdMax = 32;
constexpr size_t kMqttTlsVerifyMax = 6;  // "bundle" is the longest value
constexpr uint32_t kMqttKeepaliveMinS = 10;
constexpr uint32_t kMqttKeepaliveMaxS = 3600;
constexpr uint32_t kMqttKeepaliveDefaultS = 60;
// "No data" time of every MQTT input channel (D-41, operator decision 2026-10-13): default 240 s (the
// sensor timeout of 0.1.257), 0 = never, at most one day.
constexpr uint32_t kMqttTimeoutDefaultS = 240;
constexpr uint32_t kMqttTimeoutMaxS = 86400;
// kc868-compatible temperatures (operator 2026-10-14): the period of the rounds, 10-3600 s, default 60 s (kc868-v3
// OW_MQTT_PUBLISH_MS).  Their topic is under the one prefix since 0.5.8 (operator 2026-10-19).
constexpr uint32_t kMqttTempsPeriodMinS = 10;
constexpr uint32_t kMqttTempsPeriodMaxS = 3600;
constexpr uint32_t kMqttTempsPeriodDefaultS = 60;

// MQTT alarm gateway of the gatealarm image (docs/gate-alarm/alarm.md 7.2): the hub prefixes use the rule of
// mqtt_prefix (at most 64 characters); the local command code is 1-5 digits like the Satel code range 0-99999
// [SO:UserPassword/2]; kGateAlarmCodeRemove in a patch removes a stored code (an empty value keeps it).
constexpr size_t kGateAlarmPrefixMax = 64;
constexpr size_t kGateAlarmCodeMax = 5;
inline constexpr char kGateAlarmCodeRemove[] = "-";

// Granice czasów zasilania (sekundy).
constexpr uint32_t kScreenOffMinS = 10;
constexpr uint32_t kScreenOffMaxS = 24u * 3600u;
constexpr uint32_t kScreenOffDefaultS = 60;
constexpr uint32_t kDeepSleepMinS = 30;
constexpr uint32_t kDeepSleepMaxS = 7u * 24u * 3600u;
constexpr uint32_t kWakeIntervalMinS = 60;
constexpr uint32_t kWakeIntervalMaxS = 7u * 24u * 3600u;

// clu_identity: "clu" (CLU_ZWAVE_2 with TF-Bus modules, default) | "gate-modbus" (CLU_GATE_MODBUS, D-01 note,
// operator M-A 2026-10-14); "gate-modbus" is the longest (11 chars).
constexpr size_t kGrentonIdentityMax = 11;
// Highest CLU serial number (clu_sn, 0 = derived from the MAC): the device fact grenton::devices::kSnMax
// (lib/modules/grenton_devices), kept here so the settings model needs no device library; the settings test
// test_clu_sn_max_equals_device_max keeps both equal.
constexpr uint32_t kCluSnMax = 0x7fffffffu;
inline constexpr char kIdentityClu[] = "clu";
inline constexpr char kIdentityGateModbus[] = "gate-modbus";
// Identity name of the gatealarm image (/api/status grenton.identity); never a value of clu_identity, which that image
// does not have (FieldSet::identity off).
inline constexpr char kIdentityGateAlarm[] = "gate-alarm";

// Object Manager identity of openClu (grenton_identity).
enum class GrentonIdentity : uint8_t
{
  Clu,
  GateModbus,
};

// TF-Bus module the tfbus image imitates (tfbus_module, docs/tfbus-spec.md §5.5); JSON texts kTfbusModule*.
enum class TfbusModule : uint8_t
{
  SmartPanel,  // SMART_PANEL_FM_4
  Io8,         // IO_MODULE_DIN_8
  DinMini,     // DIGITAL_INPUT_MINI_FM
};
inline constexpr char kTfbusModuleSmartPanel[] = "smartpanel";
inline constexpr char kTfbusModuleIo8[] = "io_din8";
inline constexpr char kTfbusModuleDinMini[] = "din_mini";
// "smartpanel" is the longest value (10 chars).
constexpr size_t kTfbusModuleMax = 10;
// TF-Bus line rate (deviation A-121, operator 2026-10-23): default 115200 (capture, spec L3), 9600-250000.
constexpr uint32_t kTfbusBaudDefault = 115200;
constexpr uint32_t kTfbusBaudMin = 9600;
constexpr uint32_t kTfbusBaudMax = 250000;
// SmartPanel sensor values of the tfbus image (A-116, docs/tfbus-spec.md §5.5): the operator values that play the
// module's temperature and light sensors.  Temperature in 0.1 degC, default 21.0 degC, -20.0...50.0 degC; light in
// 0.1 % (the module reports 0-1000), default 0.
constexpr int16_t kTfbusTempDefault = 210;
constexpr int16_t kTfbusTempMin = -200;
constexpr int16_t kTfbusTempMax = 500;
constexpr uint16_t kTfbusLightDefault = 0;
constexpr uint16_t kTfbusLightMax = 1000;
// tfbus_sn values a module never has (spec §5.5).
constexpr uint32_t kTfbusSnNone = 0;
constexpr uint32_t kTfbusSnBroadcast = 0xFFFFFFFFu;

// The module types a board offers (board TfbusSpec::module_types, passed in by config_store, G5).
struct TfbusChoices
{
  bool io_din8 = false;
  bool din_mini = false;
  bool smartpanel = false;
};

// The first type the board offers, in the TfbusSpec order io_din8, din_mini, smartpanel; SmartPanel when it offers
// none (a board without the tfbus feature, whose image has no tfbus fields).
TfbusModule first_tfbus_module(const TfbusChoices &choices);

struct Settings
{
  uint16_t schema = kSchemaVersion;

  // sieć
  char hostname[kHostnameMax + 1] = {};
  char wifi_ssid[kSsidMax + 1] = {};
  char wifi_pass[kWifiPassMax + 1] = {};
  // ip_mode: "clu" | "static" ("dhcp" removed in 0.3.24: read as "clu" without an OM address)
  // "clu": DHCP until the OM sets an address (req_set_clu_ip); the address is kept in om_ip_*
  // Default "clu": without an OM address it works as DHCP (D-06)
  char ip_mode[kIpModeMax + 1] = "clu";
  // Adres stały wpisany przez operatora w WWW (tryb "static")
  char ip_addr[kIpv4Max + 1] = {};
  char ip_mask[kIpv4Max + 1] = {};
  char ip_gw[kIpv4Max + 1] = {};
  char ip_dns1[kIpv4Max + 1] = {};
  char ip_dns2[kIpv4Max + 1] = {};
  // Adres nadany przez Object Manager (tryb "clu"). Pola osobne od ip_*,
  // żeby przełączenie trybu w WWW nie kasowało adresu z OM.
  char om_ip_addr[kIpv4Max + 1] = {};
  char om_ip_mask[kIpv4Max + 1] = {};
  char om_ip_gw[kIpv4Max + 1] = {};
  char om_ip_dns1[kIpv4Max + 1] = {};
  char om_ip_dns2[kIpv4Max + 1] = {};

  // Network uplink (group Network, net_uplink.h): "auto" (Ethernet when its PHY links within 5 s at boot, else
  // Wi-Fi), "eth" or "wifi"; default "eth" on a board with Ethernet, "wifi" otherwise (make_defaults()).
  char net_uplink[kNetUplinkMax + 1] = "wifi";
  // Access point: "fallback" (after 5 min without the uplink), "service" (Ethernet boards: service mode at boot with
  // factory settings and no Ethernet address) or "off"; default "service" on a board with Ethernet, else "fallback".
  char ap_mode[kApModeMax + 1] = "fallback";

  // Web access (Z-915): the PBKDF2 hash of the admin password (0 iterations = none set), stored as "admin_hash"; the
  // clear password of firmware up to 0.10.x loads only from the stored record into legacy_admin_pass (stored
  // "admin_pass"); while no hash is set it is written back unchanged with every save of the record (never in the
  // backup), and it is cleared once migrated to a hash (web::migrate_admin_password, start order).
  web_session::StoredHash admin_hash{};
  char legacy_admin_pass[kAdminPassMax + 1] = {};

  // czas
  // indeks w time_zones (cecha CLU 23 TimeZone); reguła POSIX: time_zones::rule()
  uint32_t time_zone = time_zones::kDefault;
  char ntp_server[kNtpServerMax + 1] = {};

  // zasilanie (sekundy; 0 = funkcja wyłączona)
  uint32_t screen_off_s = kScreenOffDefaultS;
  uint32_t deep_sleep_s = 0;
  bool deep_sleep_auto = false;
  uint32_t wake_interval_s = 0; // budzenie z głębokiego snu timerem
  // CPU clock while the screen is on (1.11.0, op. 2026-11-15): "80", "160", "240" or "auto" (ESP-IDF dynamic
  // frequency scaling 80-240 MHz).  Default "auto" since 2.0.0 (Z-1012, op. 2026-12-02).  Applied live by the power
  // module (change group kChangedPower); the mapping to a clock mode is lib/power/power_policy.
  char cpu_clock[kCpuClockMax + 1] = "auto";
  // Revision of the cpu_clock default the stored record has seen (Z-1012): 0 = before 2.0.0, kCpuClockRev = done.
  // Stored only (NVS, backup; Secrets::Include), never in the API; migrate_cpu_clock() moves 0 to kCpuClockRev.
  uint8_t cpu_clock_rev = kCpuClockRev;
  // Wi-Fi station roaming between access points of one network, with 802.11r fast transition where the network
  // offers it (2.0.0, Z-1023, op. 2026-12-04): default off.  Group FieldSet::wifi_roaming (boards with Wi-Fi), change
  // group kChangedRadio, applied live by net::set_roaming() and net::set_fast_transition() (platform contract 17).
  bool wifi_roaming = false;
  // Automatic light sleep while idle (2.0.0, Z-1018, op. 2026-12-04): default off.  Group FieldSet::light_sleep
  // (boards with Wi-Fi and without Ethernet), change group kChangedRadio, applied live by cpu_clock::set_light_sleep()
  // (platform contract 14).
  bool light_sleep = false;

  // Grenton (docs/grenton.md 5.3): the integration is always on, like a real CLU.  sn 0 = derived from the MAC when
  // the grenton task starts.  An empty grenton_pass is replaced by a generated Secret Key at start (config_store).
  // Identity in Object Manager; JSON text kIdentityClu / kIdentityGateModbus.  A change restarts openClu.  One byte
  // in the padding before grenton_sn (the Settings copy lives on task stacks).
  GrentonIdentity grenton_identity = GrentonIdentity::Clu;
  uint32_t grenton_sn = 0;
  char grenton_pass[8 + 1] = {};

  // Display mode for panels with a screen.
  // "smartpanel": SmartPanel UI driven by the CLU (default).
  // "service": firmware service screen; ignored on images without a display.
  char screen_mode[kScreenModeMax + 1] = "smartpanel";

  // SmartPanel skin id (see lib/smartpanel/smartpanel_skins/): one of "black", "carbon", "concrete",
  // "dark-wood", "leather", "titanium", "white".  Default "leather".  Ignored when
  // screen_mode is not "smartpanel" or when no display is present.
  char smartpanel_skin[kSmartpanelSkinMax + 1] = "leather";

  // startupPortal self-registration (group kChangedPortal, lib/net/net_portal_reg; every board, rule
  // "startup-portal.md" ESP32 devices): on by default; registry URL "http://host[:port]" (no path, default port 8098),
  // empty = discovery at the MQTT broker host; optional Bearer token (secret: the API shows only portal_token_set,
  // an empty value in a patch keeps it, portal_reg::kTokenRemove "-" removes it).
  bool portal_enabled = true;
  char portal_url[portal_reg::kUrlMax + 1] = {};
  char portal_token[portal_reg::kTokenMax + 1] = {};

  // MQTT broker of the MQTT plugin (group "MQTT", docs/clu-plugins.md 12.2).  The channels are in
  // /plugins/mqtt.json, not here.
  bool mqtt_enabled = false;
  // "mqtt://host:port" or "mqtts://host:port"; empty only while disabled.
  char mqtt_url[kMqttUrlMax + 1] = {};
  // User name; empty = connect without user and password.
  char mqtt_user[kMqttUserMax + 1] = {};
  // Secret: the API shows only mqtt_pass_set; an empty value in a patch keeps the stored one.
  char mqtt_pass[kMqttPassMax + 1] = {};
  // The one topic prefix of the channels, the mirror, the temperatures and the status (operator 2026-10-19); empty =
  // "/cluBridge/<hostname>".  A leading '/' is allowed, a trailing one is collapsed (mqtt_text prefix_valid).
  char mqtt_prefix[kMqttPrefixMax + 1] = {};
  // Client id; empty = the host name.
  char mqtt_client_id[kMqttClientIdMax + 1] = {};
  uint32_t mqtt_keepalive_s = kMqttKeepaliveDefaultS;
  // "No data" time of every MQTT input channel: no valid message for longer = "no data", and a bound
  // 1-Wire sensor is lost (D-41).  0 = never.
  uint32_t mqtt_timeout_s = kMqttTimeoutDefaultS;
  // Server certificate check of "mqtts://": "bundle" (ESP-IDF certificate bundle), "ca" (own CA
  // uploaded in the web page) or "none" (not verified; a warning on the dashboard).
  char mqtt_tls_verify[kMqttTlsVerifyMax + 1] = "bundle";
  // "Lustro wyjść" / "Lustro wejść" (docs/clu-plugins.md 12.7): DOUT and AnalogOUT on <prefix>/out/<port>, DIN,
  // AnalogIN and the supply voltage on <prefix>/in/<port>, without retain.
  bool mqtt_mirror_outputs = false;
  bool mqtt_mirror_inputs = false;
  // "Lustro temperatur": 1-Wire temperatures in the kc868-v3 format <prefix>/temp/<rom> {"temp":21.7}, retained,
  // every mqtt_temps_period_s.  The base topic of 0.2.52-0.5.4 (mqtt_temps_base) is gone: a stored one is merged
  // into mqtt_prefix once (apply_json, apply_stored_json).
  bool mqtt_temps_enabled = false;
  uint32_t mqtt_temps_period_s = kMqttTempsPeriodDefaultS;
  // Per-sensor correction of the 1-Wire thermometers (operator 2026-10-19, docs/odstepstwa.md): the coefficients of
  // /plugins/onewire-cal.json are applied while on.  The same key on every board; the page shows it only on a board
  // with the onewire feature.
  bool ow_calibration = false;

  // MQTT alarm gateway (group FieldSet::gate_alarm, only in the gatealarm image, docs/gate-alarm/alarm.md 7.2,
  // kChangedGateAlarm, applied live): the hub publish prefix <P> and subscribe prefix <S> (empty = not configured),
  // the command switches (all off by default), scenes as outputs, and the local code (secret: the API shows only
  // gate_alarm_code_set, an empty value in a patch keeps it, kGateAlarmCodeRemove removes it).
  char gate_alarm_pub_prefix[kGateAlarmPrefixMax + 1] = {};
  char gate_alarm_sub_prefix[kGateAlarmPrefixMax + 1] = {};
  bool gate_alarm_arm = false;
  bool gate_alarm_disarm = false;
  bool gate_alarm_outputs = false;
  bool gate_alarm_scenes = false;
  char gate_alarm_code[kGateAlarmCodeMax + 1] = {};

  // TF-Bus module of the tfbus image (group FieldSet::tfbus, docs/tfbus-spec.md §5.5): the imitated type, its serial
  // number and the line rate.  All three are taken at start: a change restarts openClu.  The type defaults to the
  // first one the board offers and the serial number to the low 32 bits of the station MAC (make_defaults() with
  // Seed); openClu cannot know the serial numbers of the real modules on a bus, so the operator checks the SN the
  // dashboard shows against them.
  TfbusModule tfbus_module = TfbusModule::SmartPanel;
  uint32_t tfbus_sn = kTfbusSnNone;
  uint32_t tfbus_baud = kTfbusBaudDefault;
  // SmartPanel sensor values (same group, every tfbus image, G6): applied live, no restart (kChangedTfbusSensors).
  int16_t tfbus_temp_c = kTfbusTempDefault;
  uint16_t tfbus_light = kTfbusLightDefault;
};

// Start values of the text fields that depend on the build and the board.
struct Seed
{
  const char *hostname;
  const char *wifi_ssid;
  const char *wifi_pass;
  uint32_t time_zone;
  const char *ntp_server;
  bool eth_board = false; // the board has Ethernet: net_uplink "eth" and ap_mode "service" by default
  uint32_t tfbus_sn = kTfbusSnNone; // tfbus_sn default: low 32 bits of the station MAC (config_store)
  TfbusChoices tfbus{};             // module types of the board: tfbus_module default
  bool cpu_auto = true; // the board lowers the CPU clock in "auto" (Z-1014): else cpu_clock "240" by default
};

// Factory settings: the compile-time defaults plus the seed values.
Settings make_defaults(const Seed &seed);

// The factory seed of every image (Z-931, op. 2026-11-02: no operator data compiled in): hostname, time zone and NTP
// server as given, Wi-Fi name and Wi-Fi password always empty and no admin password, so a new or reset panel starts in
// the setup state.  The caller adds the board values (eth_board, tfbus_sn, tfbus).  Pure; any thread.
Seed factory_seed(const char *hostname, uint32_t time_zone, const char *ntp_server);

enum class Error : uint8_t
{
  None = 0,
  HostnameInvalid,
  SsidTooLong,
  WifiPassInvalid,
  AdminHashInvalid, // a stored or restored admin_hash that is not {iterations >= 10000, 32 hex salt, 64 hex hash}
  TimeZoneInvalid,
  NtpServerInvalid,
  ScreenOffOutOfRange,
  DeepSleepOutOfRange,
  WakeIntervalOutOfRange,
  GrentonPassInvalid,
  GrentonSnInvalid,
  ScreenModeInvalid,
  SmartpanelSkinInvalid,
  IpModeInvalid,
  IpAddrInvalid,
  IpMaskInvalid,
  IpGwInvalid,
  IpDns1Invalid,
  IpDns2Invalid,
  OmIpAddrInvalid,
  OmIpMaskInvalid,
  OmIpGwInvalid,
  OmIpDns1Invalid,
  OmIpDns2Invalid,
  FieldTypeMismatch,
  FieldTooLong,
  MqttUrlInvalid,
  MqttEnableNeedsUrl,
  MqttUserInvalid,
  MqttPassInvalid,
  MqttPrefixInvalid,
  MqttClientIdInvalid,
  MqttKeepaliveOutOfRange,
  MqttTlsVerifyInvalid,
  MqttTimeoutOutOfRange,
  NetUplinkInvalid,
  ApModeInvalid,
  NetUnavailable,
  MqttTlsUnavailable,
  MqttTempsPeriodOutOfRange,
  GrentonIdentityInvalid,
  GrentonIdentityUnavailable,
  TfbusModuleInvalid,
  TfbusModuleUnavailable,
  TfbusSnInvalid,
  TfbusBaudOutOfRange,
  TfbusTempOutOfRange,
  TfbusLightOutOfRange,
  PortalUrlInvalid,
  PortalTokenInvalid,
  CpuClockInvalid,
  CpuClockUnavailable,
  GateAlarmPrefixInvalid,
  GateAlarmPrefixOverlap,
  GateAlarmCodeInvalid,
  OutOfMemory, // last value (the message table test walks up to it)
};

enum class Ipv4Check : uint8_t
{
  Basic,      // podstawowa walidacja (tylko format)
  StrictAddr, // adres IP: brak zer wiodących, nie 0.0.0.0, nie 255.255.255.255
  StrictMask, // maska: ciągła, niezerowa, brak zer wiodących
  StrictGwDns // brama/DNS: brak zer wiodących
};

const char *error_message(Error e);

struct ReplacedFields;
// True when `rep` lists the Secret Key field "clu_pass" (Z-870): the start then derives it in memory only.
bool key_field_reset(const ReplacedFields &rep);


struct ValidationResult
{
  Error error = Error::None;
  const char *field = nullptr; // nazwa pola JSON
  bool ok() const { return error == Error::None; }
};

// Most stored fields apply_stored_json_lenient() replaces by their default (Z-870): more bad fields mean a record of
// another firmware (e.g. a downgrade), which stays unreadable as a whole.
constexpr uint8_t kStoredFieldResetMax = 8;
// Room for one field name with the NUL (longest settings key is below 32 characters).
constexpr uint8_t kFieldNameCap = 32;

// Names of the stored fields replaced by their default (apply_stored_json_lenient), in the order found.  The
// Secret Key (grenton_pass) is the only field the start derives or regenerates: key_field_reset() tells it.
struct ReplacedFields
{
  uint8_t count = 0;
  char names[kStoredFieldResetMax][kFieldNameCap] = {};
};

// Network choices of the board (from its spec, passed in by config_store): which uplinks and AP modes it offers.
// `auto` needs both Ethernet and Wi-Fi.  `mqtt_tls`: the board can run an "mqtts://" broker connection.
struct NetChoices
{
  bool eth = false;
  bool wifi = true;
  bool ap_fallback = true;
  bool ap_service = false;
  bool ap_off = true;
  bool mqtt_tls = true;
};

// Checks net_uplink and ap_mode against the board's choices: NetUnavailable with the field; an "mqtts://" mqtt_url
// on a board without TLS: MqttTlsUnavailable; or none (the value texts are checked by validate()).
ValidationResult validate_net(const Settings &s, const NetChoices &choices);

// Checks clu_identity against the board: "gate-modbus" needs the board feature modbus (`modbus`);
// GrentonIdentityUnavailable with the field, or none (the value text is checked by validate()).
ValidationResult validate_identity(const Settings &s, bool modbus);

// Checks tfbus_module against the module types the board offers: TfbusModuleUnavailable with the field, or none (the
// value text is checked by validate()).
ValidationResult validate_tfbus(const Settings &s, const TfbusChoices &choices);

// Stored settings of a board that does not offer their tfbus_module (settings of another board): the type takes its
// value from `defaults`; every other field of `s` stays.  Returns true when it was replaced.
bool fallback_tfbus(Settings &s, const Settings &defaults, const TfbusChoices &choices);

// A "gate-modbus" identity on a build without Modbus (`modbus` false) becomes "clu" and "clu_identity" is added to
// `rep` while it has room; returns true when it changed `s`.  Called by config_store at load (op. 2026-11-27, Z-991).
bool fallback_identity(Settings &s, bool modbus, ReplacedFields &rep);

// True when `s` selects the CLU_GATE_MODBUS identity.
bool identity_is_gate(const Settings &s);

// Bits of fallback_net(): which stored field was replaced by the board default.
constexpr uint8_t kNetFallbackUplink = 1u << 0;
constexpr uint8_t kNetFallbackAp = 1u << 1;

// Stored settings on a board that does not offer their net_uplink or ap_mode (e.g. settings of a Wi-Fi board on an
// Ethernet board: "wifi" / "fallback"): each refused field alone takes its value from
// `defaults`; every other field of `s` stays.  Returns the kNetFallback* bits of the replaced fields (0: none).
uint8_t fallback_net(Settings &s, const Settings &defaults, const NetChoices &choices);

// Copies the network fields of `src` over `dst`: hostname, Wi-Fi SSID and password, ip_mode, ip_*, the Object
// Manager address om_ip_*, net_uplink and ap_mode.  Every other field of `dst` stays.  Used for the factory access
// point of the crash-loop escalation (stored network settings ignored).
void copy_network_fields(Settings &dst, const Settings &src);

// The settings change of the Wi-Fi setup wizard (espPlatform 0.31.0, contract section 26) as an apply_json patch in
// `patch`: `ssid` and `pass` as the station network (an empty `pass` = an open network) and ip_mode "clu", openClu's
// DHCP mode (DHCP until the Object Manager sets an address, D-06; openClu has no "dhcp" mode).  Every other field
// stays.
void wifi_setup_patch(const char *ssid, const char *pass, JsonObject patch);

// Nazwa hosta wg RFC 1123 (litery, cyfry, '-', bez '-' na brzegach).
bool hostname_valid(const char *name);

// Characters of a generated Secret Key: uppercase hex 0-9 A-F (Z-1003, op. 2026-12-02), easy to type into Object
// Manager; a subset of the printable ASCII 0x21-0x7E the CLU accepts (F-06, D-12), so no deviation.  A stored key
// keeps its characters (OM pairing); only a newly generated or derived key uses this set.
inline constexpr char kGrentonPassChars[] = "0123456789ABCDEF";
// Random source for make_grenton_pass(): the hardware RNG on the board, a stub in tests.
using RandomWord = uint32_t (*)();
// Fills `out` with a new 8-character Secret Key from kGrentonPassChars, taking bytes of `random` without modulo
// bias.  Returns false (out = "") when the source gives no usable byte within a bounded number of words.
bool make_grenton_pass(RandomWord random, char (&out)[8 + 1]);
// Deterministic Secret Key from `seed` (MAC and factory constants) and the random per-device `device_seed` (so the
// key cannot be computed from public data): the same inputs always give the same 8 characters of kGrentonPassChars.
// Used while the stored settings are unreadable, so the key stays the same across restarts without overwriting them.
// Returns false (out = "") for an empty seed or an empty device seed.
bool derive_grenton_pass(const uint8_t *seed, size_t len, const uint8_t *device_seed, size_t device_len,
                         char (&out)[8 + 1]);

// Adds the CLU serial number fields of GET /api/config to `out` (op. 2026-11-26): `clu_sn_auto` (stored 0 = derived),
// `clu_sn_mac` (the number derived from the MAC, always) and, while the stored value is 0, `clu_sn` set to that number
// so the page can show it.  `stored` is the settings value, `mac_sn` the derived number.  Pure; any task.
void add_clu_sn_answer(JsonObject out, uint32_t stored, uint32_t mac_sn);

// Result of reading the stored settings at start.
enum class StoredState : uint8_t
{
  Loaded,     // read and valid
  Missing,    // no stored record (first start, settings erase)
  Unreadable, // a record exists but is corrupt or not valid for this firmware (e.g. after a downgrade)
  Skipped,    // not read (crash escalation)
};
// What to do about the Secret Key at start.
enum class SecretKeyAction : uint8_t
{
  None,            // the key is there, or the stored settings were not read
  GenerateAndSave, // random key from the hardware RNG, saved
  DeriveFromMac,   // derived key in memory only: the unreadable record is never overwritten
};
// Picks the Secret Key action from the stored settings state and whether the current key is empty.  `key_reset`: the
// stored key failed validation and fell back to its default (apply_stored_json_lenient, Z-870): like an unreadable
// record the key is derived in memory only, never generated and saved (op. 2026-10-20: updates keep user data).
SecretKeyAction secret_key_action(StoredState state, bool pass_empty, bool key_reset = false);

// Who asks for a settings save.
enum class SaveSource : uint8_t
{
  User,      // web form, on-board screen, port 24 shell, settings reset
  Automatic, // Lua script / OM protocol (e.g. OnInit time settings, set_clu_ip)
};
// True when a change may be written to NVS: always over a loaded or missing record; over an unreadable or skipped
// record only on a user save (an automatic change then stays in RAM, the stored record is kept).
// `fields_reset`: stored fields fell back to their default at start (Z-870): then only a user save writes, so the
// record stays as it is in NVS until the user saves.
bool may_save(StoredState state, SaveSource source, bool fields_reset = false);

// Parsowanie i walidacja adresów IPv4
bool parse_ipv4(const char *s, uint32_t &out);
bool ipv4_valid(const char *s, Ipv4Check check = Ipv4Check::Basic, bool allow_empty = false);
bool ipv4_mask_valid(const char *s, bool allow_empty = false);

enum class Secrets : uint8_t
{
  Omit,    // API: zamiast haseł flagi "<pole>_set"
  Include, // zapis w NVS / kopia zapasowa
};

// Decision on the address-mode choice of the service screen (0 = CLU, 1 = Static).
struct IpModeDecision
{
  bool allowed = true;
  const char *mode = kIpModeClu;
  bool clear_om = false; // true: the OM address fields are cleared too
  const char *error_msg_pl = nullptr;
};

// Clears the OM address fields (om_ip_*) of `s`; mode "clu" then takes DHCP.  True when any field was set.
// Used on a project loss (operator 2026-10-16).
bool clear_om_address(Settings &s);

// Turns the removed mode "dhcp" (or an empty one) into "clu" with the OM address cleared.  True when changed.
bool migrate_dhcp_mode(Settings &s);

// One-time move of the cpu_clock default (Z-1012, op. 2026-12-02): a record from before 2.0.0 (cpu_clock_rev 0)
// with "240", the former default, gets "auto"; any other value stays.  Sets cpu_clock_rev to kCpuClockRev, so a later
// "240" chosen by the operator stays.  True when the revision was raised.  Pure; any task.
bool migrate_cpu_clock(Settings &s);

// The cpu_clock value a loaded record runs with (Z-1012, Z-1014): `stored` with revision `rev` on a board that does
// (`cpu_auto`) or does not lower the CPU clock in "auto".  A record before kCpuClockRev with "240" gets "auto" where
// the board lowers; "auto" on a board that does not lower gets "240" whatever the revision; any other value stays
// (validation refuses a bad text).  Returns `stored` or a string literal.  Pure; any thread.
const char *cpu_clock_at_load(const char *stored, uint8_t rev, bool cpu_auto);

// Checks cpu_clock against the board (Z-1014): "auto" on a board that does not lower the CPU clock (`cpu_auto`
// false) gives CpuClockUnavailable with the field, otherwise none (the value text is checked by validate()).
ValidationResult validate_cpu_clock(const Settings &s, bool cpu_auto);

// Stored settings on a board that does not lower the CPU clock (`cpu_auto` false): a stored "auto" becomes "240"
// (cpu_clock_at_load() after migrate_cpu_clock()).  Returns true when it changed `s`.  Called by config_store at load.
bool fallback_cpu_clock(Settings &s, bool cpu_auto);

// Renames in `doc` the settings names of firmware up to 0.9.x (0.10.0, op. 2026-11-05: the trademark word leaves the
// image): the keys of the serial number, Secret Key and OM identity get their "clu_" names (a new key already present
// wins, the old one is removed either way) and the old address mode value becomes kIpModeClu.  Applied to the stored
// record at start (config_store saves the result at once) and to a posted body (backup restore of an older file).
// Returns true when anything was renamed.  Pure; any task.
bool rename_legacy_names(JsonObject doc);

// Result of the product hostname migration (Z-934).
enum class HostnameMigration : uint8_t
{
  None,    // nothing to migrate (custom, empty or already "openclu" name)
  Renamed, // the name was renamed
  Kept,    // the name has the old product form, but the new one would be too long or invalid: name kept
};

// Product hostname migration of the openClu rename (Z-934, op. 2026-11-06, D3 B): a name equal to "panel" or
// starting with "panel-" (both compared case-insensitively) becomes "openclu" + the rest of `in` unchanged
// ("Panel-AbC" -> "openclu-AbC"); a name merely starting with "panel" (e.g. "panelka") is a custom name.  Writes the
// new name into `out` (capacity `cap`) only on Renamed.  Kept when the result is longer than kHostnameMax, does not
// fit `cap` or fails hostname_valid().  Pure; any task.
HostnameMigration migrate_product_hostname(const char *in, char *out, size_t cap);

// Applies migrate_product_hostname() to the "hostname" string of the stored record `doc` (Z-934): on Renamed the key
// holds the new name and `old_out` (capacity `old_cap`, may be null) the previous one; on Kept `old_out` holds the
// kept name.  Only the hostname changes.  Applied to the stored record at start (config_store saves it at once), not
// to a posted body.  Pure; any task.
HostnameMigration migrate_stored_hostname(JsonObject doc, char *old_out, size_t old_cap);

// Default hostname of a board (Z-1009, op. 2026-12-02): "openclu-" + the last MAC byte in lowercase hex
// ("openclu-0c"), so every instance has its own name on the network and in the startupPortal registration (a slug
// of lowercase letters, digits and '-').  Writes into `out` (capacity `cap`).  Pure; any task.
void default_hostname(uint8_t mac_last, char *out, size_t cap);

// Default hostname of this board: default_hostname(mac_last) when the MAC was read (`mac_read`), else the plain
// shared default "openclu", so a MAC read error never fixes a wrong name for good (the next start with a readable MAC
// moves it through move_default_hostname()).  Writes into `out` (capacity `cap`).  Pure; any task.
void board_hostname(bool mac_read, uint8_t mac_last, char *out, size_t cap);

// Moves the former shared default hostname "openclu" (case-insensitive) of the stored record `doc` to `new_name`
// once (Z-1009, op. 2026-12-02); any other name stays, and a `new_name` equal to "openclu" (MAC not read) moves
// nothing.  Applied after migrate_stored_hostname(), so a former "panel"
// ends here too.  Returns true when the name was moved.  Pure; any task.
bool move_default_hostname(JsonObject doc, const char *new_name);

// Key of the temperature base topic of 0.2.52-0.5.4, still read from stored settings and backups for the migration.
inline constexpr char kOldMqttTempsBaseKey[] = "mqtt_temps_base";

// One prefix since 0.5.8 (operator 2026-10-19): when `in` (stored settings, a backup or a patch) carries the old
// temperature base topic and the temperatures are on in `s` (the fields of `in` already applied), that base becomes
// `s.mqtt_prefix` (one trailing '/' collapsed) – it is the topic tree the temperature readers already follow;
// otherwise `s.mqtt_prefix` stays.  A base that is not a valid prefix ("/", "a//b", a wildcard, over 64 characters)
// leaves the prefix too.  The settings keep no record of which field was typed last, so this is the rule.
// Returns true when the prefix changed.
bool migrate_temps_base(JsonObjectConst in, Settings &s);

IpModeDecision evaluate_ip_mode_choice(uint32_t selected_index, const Settings &s);

// Adres efektywny wyliczony z ustawień (bez sprzętu – testowalny).
// Wynik: DHCP = wszystkie pola puste. Statyczny = wypełnione przynajmniej ip/mask.
struct EffectiveIp
{
  bool dhcp = true;
  char addr[kIpv4Max + 1] = {};
  char mask[kIpv4Max + 1] = {};
  char gw[kIpv4Max + 1] = {};
  char dns1[kIpv4Max + 1] = {};
  char dns2[kIpv4Max + 1] = {};
};

EffectiveIp effective_ip(const Settings &s);

// --- Optional field groups (G6 refined, operator 2026-10-23: settings and JSON identical on every board where the
// feature exists) ---
//
// A field group exists in an image only with its board feature: the Grenton fields (grenton_sn, grenton_pass,
// grenton_identity) with the CLU emulation (grenton_identity not in the gatealarm image), the MQTT fields (mqtt_*)
// with the MQTT plugin.  The build passes the set it has as a compile-time FieldSet (src: cfg::kSettingsFields from
// board::kFeatures), so lib/ never sees the board, and the entry points below are templates on it: a group off in the
// set is never read, checked or written, and its code (settings_clu.cpp, settings_mqtt.cpp, mqtt_text) is not linked.
// The fields stay in Settings (the NVS record keeps its layout); an absent group keeps its defaults and its keys are
// left out of the JSON.

// Which optional field groups the image has.  The TF-Bus module fields exist only in the tfbus image
// (board::kFeatures.tfbus_slave), so they are off unless named.
struct FieldSet
{
  bool clu = true;
  bool mqtt = true;
  bool tfbus = false;
  // startupPortal registration fields (portal_*): only in a build with the compile-time switch
  // PLATFORM_STARTUP_PORTAL (src: net::kStartupPortal, platform contract section 21, Z-932).
  bool portal = true;
  // The Object Manager identity field (clu_identity), its own group inside the CLU fields (counts only with `clu`):
  // off in the gatealarm image, whose identity is fixed (docs/gate-alarm/alarm.md 7.2 G6).
  bool identity = true;
  // The MQTT channel fields (mqtt_timeout_s, mirrors, temperatures), their own group inside the MQTT fields (counts
  // only with `mqtt`): off in the gatealarm image, which has no module channels (docs/gate-alarm/alarm.md 6.4).
  bool mqtt_channels = true;
  // The MQTT alarm gateway fields (gate_alarm_*): only in the gatealarm image (docs/gate-alarm/alarm.md 7.2).
  bool gate_alarm = false;
  // The Wi-Fi roaming field (wifi_roaming): only on boards with Wi-Fi (board::kFeatures.wifi; Z-1023).
  bool wifi_roaming = true;
  // The light sleep field (light_sleep): only on boards with Wi-Fi and without Ethernet, whose MAC keeps the chip
  // awake (board::kFeatures.wifi && !board::kFeatures.ethernet; platform contract 14, Z-1018).
  bool light_sleep = true;
};

// The groups of the full CLU image (the tests and a build with every CLU feature): CLU, MQTT and portal, no TF-Bus
// module.
inline constexpr FieldSet kAllFields{};

// Hooks of one optional field group: JSON read, check, JSON output and an optional migration of old keys.
struct GroupOps
{
  ValidationResult (*read)(JsonObjectConst in, Settings &s);
  ValidationResult (*validate)(const Settings &s);
  void (*to_json)(const Settings &s, JsonObject out, Secrets secrets);
  void (*migrate)(JsonObjectConst in, Settings &s);
};

// The hooks of the CLU group (settings_clu.cpp; clu_group() with the identity field, clu_base_group() without it), the
// MQTT group (settings_mqtt.cpp) and the TF-Bus module group (settings_tfbus.cpp).
const GroupOps &clu_group();
const GroupOps &clu_base_group();
const GroupOps &mqtt_group();
const GroupOps &tfbus_group();
// The hooks of the MQTT channel group (settings_mqtt.cpp, with the migration of the old temperature base topic) and
// of the MQTT alarm gateway group (settings_gate_alarm.cpp; no migration).
const GroupOps &mqtt_channels_group();
const GroupOps &gate_alarm_group();
// The hooks of the startupPortal group (settings_portal.cpp; no migration).
const GroupOps &portal_group();
// The hooks of the Wi-Fi roaming group and of the light sleep group (settings_radio.cpp; no migration).
const GroupOps &wifi_roaming_group();
const GroupOps &light_sleep_group();

// The groups of one image, in output and check order.
struct Groups
{
  const GroupOps *ops[7] = {};
  uint8_t count = 0;
  // The portal group, kept apart so its keys keep their place in the JSON (before the secrets); null = absent.
  const GroupOps *portal = nullptr;
};

// Validates the Grenton Secret Key: empty (replaced by a generated key at start) or exactly 8 printable ASCII chars.
bool grenton_pass_ok(const char *text);

namespace detail
{

// The groups of field set `F`; only the hooks of its groups are referenced (linked).
template <FieldSet F> Groups groups_of()
{
  Groups g;
  if constexpr (F.clu && F.identity)
  {
    g.ops[g.count++] = &clu_group();
  }
  else if constexpr (F.clu)
  {
    g.ops[g.count++] = &clu_base_group();
  }
  if constexpr (F.mqtt)
  {
    g.ops[g.count++] = &mqtt_group();
  }
  if constexpr (F.mqtt && F.mqtt_channels)
  {
    g.ops[g.count++] = &mqtt_channels_group();
  }
  if constexpr (F.tfbus)
  {
    g.ops[g.count++] = &tfbus_group();
  }
  if constexpr (F.gate_alarm)
  {
    g.ops[g.count++] = &gate_alarm_group();
  }
  if constexpr (F.wifi_roaming)
  {
    g.ops[g.count++] = &wifi_roaming_group();
  }
  if constexpr (F.light_sleep)
  {
    g.ops[g.count++] = &light_sleep_group();
  }
  if constexpr (F.portal)
  {
    g.portal = &portal_group();
  }
  return g;
}

// The implementations of the templates below with the groups of the image.
ValidationResult validate(const Settings &s, const Groups &groups);
void to_json(const Settings &s, JsonObject out, Secrets secrets, const Groups &groups);
ValidationResult apply_json(const Settings &base, JsonObjectConst in, Settings &out, const Groups &groups);
ValidationResult apply_stored_json(const Settings &base, JsonObjectConst in, Settings &out, const Groups &groups,
                                   bool *skin_replaced);
ValidationResult apply_web_json(const Settings &base, JsonObjectConst in, Settings &out, const Groups &groups);
ValidationResult apply_stored_json_lenient(const Settings &base, JsonObject doc, Settings &out,
                                           ReplacedFields &replaced, const Groups &groups, bool *skin_replaced);

} // namespace detail

// Validates every field of the groups of `F`; returns the first error with its field name, or {None, nullptr}.
template <FieldSet F = kAllFields> ValidationResult validate(const Settings &s)
{
  return detail::validate(s, detail::groups_of<F>());
}

// Serialises `s` (the fields of the groups of `F`) to JSON in `out`; texts are copied, so `s` may be temporary (e.g.
// config_store::get()).  Passwords become "_set" flags with Secrets::Omit.
template <FieldSet F = kAllFields> void to_json(const Settings &s, JsonObject out, Secrets secrets)
{
  detail::to_json(s, out, secrets, detail::groups_of<F>());
}

// Applies the fields of `in` (of the groups of `F`) on a copy of `base` and validates the result; on an error `out`
// stays untouched and the result names the field.  The admin password fields ("admin_hash", "admin_pass") are read
// only from the stored record (apply_stored_json); a change goes through settings_admin.h (Z-915).  A missing
// `time_zone` with an old text `tz` (NVS and copies before 0.1.78): an exactly matching rule gives its index, any
// other the default zone.  For partial changes (screen, Object Manager), which carry no "om_ip_addr" key, so the
// 0.1.81 layout is not migrated (it would turn every "static" mode into "clu").  Keys of a group the image does not
// have are ignored.
template <FieldSet F = kAllFields> ValidationResult apply_json(const Settings &base, JsonObjectConst in, Settings &out)
{
  return detail::apply_json(base, in, out, detail::groups_of<F>());
}

// Like apply_json(), for the full record read from NVS: also migrates the 0.1.81 layout (no "om_ip_addr" key, mode
// "static" with ip_addr set: mode "clu" with the address moved to om_*) and a stored smartpanel_skin that is no
// longer a skin (e.g. "light-wood", removed in 0.3.3: the default skin instead of a failed load); `skin_replaced`
// (optional) tells whether that happened, so the caller logs it once.
template <FieldSet F = kAllFields>
ValidationResult apply_stored_json(const Settings &base, JsonObjectConst in, Settings &out,
                                   bool *skin_replaced = nullptr)
{
  return detail::apply_stored_json(base, in, out, detail::groups_of<F>(), skin_replaced);
}

// Like apply_stored_json() with a per-field fallback (Z-870, op. 2026-10-28): a validation error whose field is a key
// of `doc` removes that key (the default of `base` applies), records its name in `replaced` and retries, at most
// kStoredFieldResetMax times; more bad fields (another firmware's record, e.g. after a downgrade) or an error of a
// field not in `doc` return the error (the caller treats the record as unreadable).  `doc` is the caller's copy of
// the stored JSON; the stored record itself is not rewritten here.
template <FieldSet F = kAllFields>
ValidationResult apply_stored_json_lenient(const Settings &base, JsonObject doc, Settings &out,
                                           ReplacedFields &replaced, bool *skin_replaced = nullptr)
{
  return detail::apply_stored_json_lenient(base, doc, out, replaced, detail::groups_of<F>(), skin_replaced);
}

template <FieldSet F = kAllFields>
// Like apply_json() without the om_ip_* keys (POST /api/config from the web page: the Object Manager address is read
// only there).
ValidationResult apply_web_json(const Settings &base, JsonObjectConst in, Settings &out)
{
  return detail::apply_web_json(base, in, out, detail::groups_of<F>());
}

} // namespace settings

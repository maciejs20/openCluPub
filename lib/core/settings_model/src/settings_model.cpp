// openClu's settings model: validation, JSON serialisation and partial update logic.
//
// See settings_model.h for the field descriptions and allowed values.
// All functions are pure (no hardware, OS or network calls).

#include "settings_model.h"
#include "settings_keys.h"
#include "settings_internal.h"
#include "settings_admin.h"
#include "net_uplink.h"
#include "smartpanel_skins.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

namespace settings
{

using detail::copy_str;
using detail::in_string_table;
using detail::printable_ascii;
using detail::read_bool;
using detail::read_str;
using detail::read_u32;

namespace
{



// Valid screen_mode values (must stay in sync with screen_mode field comment in settings_model.h).
static const char *const kScreenModes[] = { "smartpanel", "service", nullptr };
// Valid cpu_clock values (must stay in sync with the cpu_clock field comment in settings_model.h).
static const char *const kCpuClocks[] = { "80", "160", "240", "auto", nullptr };


// Returns true when every character of `s` is a hexadecimal digit (0-9, a-f, A-F).
bool is_hex(const char *s)
{
  for (; *s != '\0'; ++s)
  {
    if (!std::isxdigit(static_cast<unsigned char>(*s)))
    {
      return false;
    }
  }
  return true;
}

// WPA2-PSK password: 8–63 printable ASCII characters, 64 hex digits, or empty (open network).
bool wifi_pass_valid(const char *p)
{
  const size_t n = std::strlen(p);
  if (n == 0)
  {
    return true;
  }
  if (!printable_ascii(p))
  {
    return false;
  }
  if (n >= 8 && n <= 63)
  {
    return true;
  }
  return n == 64 && is_hex(p);
}

// NTP server: hostname or IPv4 address; must not start with '.' or '-'.
bool ntp_server_valid(const char *s)
{
  if (s[0] == '\0' || s[0] == '.' || s[0] == '-')
  {
    return false;
  }
  for (const char *p = s; *p != '\0'; ++p)
  {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (!(std::isalnum(c) || c == '.' || c == '-'))
    {
      return false;
    }
  }
  return true;
}

} // namespace

// Parses a dotted IPv4 string into a 32-bit big-endian integer.
// Returns false (and leaves `out` unchanged) when the string is invalid.
bool parse_ipv4(const char *s, uint32_t &out)
{
  if (!ipv4_valid(s, Ipv4Check::Basic, false))
  {
    return false;
  }
  uint32_t addr = 0;
  uint32_t octet = 0;
  for (const char *p = s; *p != '\0'; ++p)
  {
    if (*p == '.')
    {
      addr = (addr << 8) | octet;
      octet = 0;
    }
    else
    {
      octet = octet * 10 + static_cast<uint32_t>(*p - '0');
    }
  }
  addr = (addr << 8) | octet;
  out = addr;
  return true;
}

namespace
{

// Reads one octet at p (digits up to '.' or end) and advances p past the digits.
// False on an empty octet, a non-digit character, a value above 255 or, unless `check` is Basic,
// a leading zero in a multi-digit octet (e.g. "01").
bool ipv4_octet_valid(const char *&p, Ipv4Check check)
{
  const char *const begin = p;
  int val = 0;
  while (std::isdigit(static_cast<unsigned char>(*p)))
  {
    val = val * 10 + (*p - '0');
    if (val > 255)
    {
      return false;
    }
    ++p;
  }
  const long digit_count = p - begin;
  if (digit_count == 0 || (*p != '.' && *p != '\0'))
  {
    return false;
  }
  return !(begin[0] == '0' && digit_count > 1 && check != Ipv4Check::Basic);
}

} // namespace

// Returns true when `s` is a valid IPv4 address according to `check`.
// allow_empty: empty string is also accepted (optional field).
bool ipv4_valid(const char *s, Ipv4Check check, bool allow_empty)
{
  if (s == nullptr || s[0] == '\0')
  {
    return allow_empty;
  }
  // Exactly four octets: the first three end with '.', the last one with the end of the string.
  const char *p = s;
  for (int i = 0; i < 4; ++i)
  {
    if (!ipv4_octet_valid(p, check))
    {
      return false;
    }
    if (*p != (i < 3 ? '.' : '\0'))
    {
      return false;
    }
    if (i < 3)
    {
      ++p;
    }
  }

  // StrictAddr additionally rejects 0.0.0.0 and 255.255.255.255.
  if (check == Ipv4Check::StrictAddr)
  {
    uint32_t addr = 0;
    if (!parse_ipv4(s, addr))
    {
      return false;
    }
    if (addr == 0 || addr == 0xffffffffu)
    {
      return false;
    }
  }

  return true;
}

// Returns true when `s` is a valid contiguous IPv4 subnet mask (non-zero, contiguous ones).
// allow_empty: an empty string is also accepted.
bool ipv4_mask_valid(const char *s, bool allow_empty)
{
  if (s == nullptr || s[0] == '\0')
  {
    return allow_empty;
  }
  if (!ipv4_valid(s, Ipv4Check::StrictMask, false))
  {
    return false;
  }
  uint32_t mask = 0;
  if (!parse_ipv4(s, mask))
  {
    return false;
  }
  if (mask == 0)
  {
    return false;
  }
  const uint32_t inv = ~mask;
  return (inv & (inv + 1)) == 0;
}

namespace
{

// Returns true when v == 0 or lo <= v <= hi (zero disables the feature).
bool in_range_or_zero(uint32_t v, uint32_t lo, uint32_t hi)
{
  return v == 0 || (v >= lo && v <= hi);
}

// --- odczyt pól z JSON z kontrolą typu i długości ---


// Zakres sprawdza validate(), żeby błąd wskazał pole jak przy innych liczbach.
ValidationResult read_time_zone(JsonObjectConst in, uint32_t &dst)
{
  if (!in[kTimeZoneKey].isNull())
  {
    return read_u32(in, kTimeZoneKey, dst);
  }
  JsonVariantConst legacy = in["tz"];
  if (legacy.is<const char *>())
  {
    dst = time_zones::from_rule(legacy.as<const char *>());
  }
  return {};
}

} // namespace

// The TfbusSpec order: io_din8, din_mini, smartpanel.
TfbusModule first_tfbus_module(const TfbusChoices &choices)
{
  if (choices.io_din8)
  {
    return TfbusModule::Io8;
  }
  if (choices.din_mini)
  {
    return TfbusModule::DinMini;
  }
  return TfbusModule::SmartPanel;
}

// Factory seed with empty Wi-Fi settings; a seed holds no admin password (declaration comment in the header).
Seed factory_seed(const char *hostname, uint32_t time_zone, const char *ntp_server)
{
  return Seed{hostname, "", "", time_zone, ntp_server};
}

// Returns a Settings struct initialised to compile-time defaults plus seed values.
Settings make_defaults(const Seed &seed)
{
  Settings s;
  copy_str(s.hostname, seed.hostname);
  copy_str(s.wifi_ssid, seed.wifi_ssid);
  copy_str(s.wifi_pass, seed.wifi_pass);
  s.time_zone = seed.time_zone;
  copy_str(s.ntp_server, seed.ntp_server);
  copy_str(s.net_uplink, seed.eth_board ? "eth" : "wifi");
  copy_str(s.ap_mode, seed.eth_board ? "service" : "fallback");
  s.tfbus_sn = seed.tfbus_sn;
  s.tfbus_module = first_tfbus_module(seed.tfbus);
  copy_str(s.cpu_clock, seed.cpu_auto ? "auto" : "240");
  return s;
}

namespace
{

// Message of one validation error (Polish: shown on the web page).
struct ErrorText
{
  Error error;
  const char *text;
};

// Messages of every Error value; error_message() looks the value up (Z-113: a table instead of a switch).
constexpr ErrorText kErrorTexts[] = {
    {Error::None, "ok"},
    {Error::HostnameInvalid, "nazwa hosta: 1-32 znaki, litery/cyfry/'-', bez '-' na brzegach"},
    {Error::SsidTooLong, "SSID: maksymalnie 32 znaki"},
    {Error::WifiPassInvalid, "hasło Wi-Fi: puste (sieć otwarta), 8-63 znaki ASCII albo 64 znaki hex"},
    {Error::AdminHashInvalid, "hasło administratora: nieprawidłowy zapis skrótu hasła"},
    {Error::TimeZoneInvalid, "strefa czasowa: numer z listy 0-27"},
    {Error::NtpServerInvalid, "serwer NTP: nazwa hosta lub adres IPv4"},
    {Error::ScreenOffOutOfRange, "wygaszanie ekranu: 0 (wyłączone) albo 10 s - 24 h"},
    {Error::DeepSleepOutOfRange, "głęboki sen: 0 (wyłączony) albo 30 s - 7 dni"},
    {Error::WakeIntervalOutOfRange, "budzenie timerem: 0 (wyłączone) albo 60 s - 7 dni"},
    {Error::GrentonPassInvalid, "Secret Key: puste albo dokładnie 8 znaków drukowalnych ASCII"},
    {Error::GrentonSnInvalid, "numer seryjny CLU: 0 (z MAC) albo 1-2147483647"},
    {Error::ScreenModeInvalid, "tryb ekranu: smartpanel lub service"},
    {Error::SmartpanelSkinInvalid,
     "wygląd SmartPanel: leather, dark-wood, carbon, concrete, titanium, black lub white"},
    {Error::IpModeInvalid, "tryb IP: clu lub static"},
    {Error::OmIpAddrInvalid, "adres IP z OM: poprawny adres IPv4 lub puste"},
    {Error::OmIpMaskInvalid, "maska podsieci z OM: ciągła maska IPv4 (np. 255.255.255.0)"},
    {Error::OmIpGwInvalid, "brama z OM: poprawny adres IPv4 lub puste"},
    {Error::OmIpDns1Invalid, "serwer DNS 1 z OM: poprawny adres IPv4 lub puste"},
    {Error::OmIpDns2Invalid, "serwer DNS 2 z OM: poprawny adres IPv4 lub puste"},
    {Error::IpAddrInvalid, "adres IP: poprawny adres IPv4"},
    {Error::IpMaskInvalid, "maska podsieci: ciągła maska IPv4 (np. 255.255.255.0)"},
    {Error::IpGwInvalid, "brama domyślna: poprawny adres IPv4 lub puste"},
    {Error::IpDns1Invalid, "serwer DNS 1: poprawny adres IPv4 lub puste"},
    {Error::IpDns2Invalid, "serwer DNS 2: poprawny adres IPv4 lub puste"},
    {Error::FieldTypeMismatch, "nieprawidłowy typ wartości"},
    {Error::FieldTooLong, "wartość za długa"},
    {Error::MqttUrlInvalid, "adres brokera MQTT: mqtt://host:port albo mqtts://host:port"},
    {Error::MqttEnableNeedsUrl, "włączenie MQTT wymaga adresu brokera"},
    {Error::MqttUserInvalid, "użytkownik MQTT: znaki drukowalne ASCII"},
    {Error::MqttPassInvalid, "hasło MQTT: znaki drukowalne ASCII"},
    {Error::MqttPrefixInvalid,
     "prefiks tematów MQTT: znaki ASCII bez spacji, '+', '#' i pustych poziomów ('//'), nie sam '/'"},
    {Error::MqttClientIdInvalid, "identyfikator klienta MQTT: litery, cyfry, '-', '_' (do 32 znaków)"},
    {Error::MqttKeepaliveOutOfRange, "keepalive MQTT: 10-3600 s"},
    {Error::MqttTlsVerifyInvalid, "sprawdzanie certyfikatu MQTT: bundle, ca albo none"},
    {Error::MqttTimeoutOutOfRange, "czas braku danych MQTT: 0-86400 s"},
    {Error::NetUplinkInvalid, "łącze sieciowe: auto, eth lub wifi"},
    {Error::ApModeInvalid, "punkt dostępowy: fallback, service lub off"},
    {Error::NetUnavailable, "niedostępne na tej płytce"},
    {Error::MqttTlsUnavailable, "TLS niedostępny na tej płytce"},
    {Error::MqttTempsPeriodOutOfRange, "co ile temperatury MQTT: 10-3600 s"},
    {Error::GrentonIdentityInvalid, "tożsamość w Object Managerze: clu albo gate-modbus"},
    {Error::GrentonIdentityUnavailable, "bramka Modbus niedostępna na tej płytce"},
    {Error::OutOfMemory, "brak pamięci"},
    {Error::TfbusModuleInvalid, "moduł TF-Bus: smartpanel, io_din8 albo din_mini"},
    {Error::TfbusModuleUnavailable, "ten moduł TF-Bus jest niedostępny na tej płytce"},
    {Error::TfbusSnInvalid, "numer seryjny modułu TF-Bus: 1-4294967294"},
    {Error::TfbusBaudOutOfRange, "prędkość TF-Bus: 9600-250000 bit/s"},
    {Error::TfbusTempOutOfRange, "temperatura SmartPanelu: -200..500 (0,1 °C)"},
    {Error::TfbusLightOutOfRange, "jasność SmartPanelu: 0..1000 (0,1 %)"},
    {Error::PortalUrlInvalid, "adres portalu: http://host[:port] bez ścieżki albo puste (wyszukiwanie)"},
    {Error::PortalTokenInvalid, "token portalu: do 64 znaków ASCII bez spacji"},
    {Error::CpuClockInvalid, "taktowanie procesora: 80, 160, 240 albo auto"},
    {Error::CpuClockUnavailable, "taktowanie auto niedostępne na tej płytce: 80, 160 albo 240"},
    {Error::GateAlarmPrefixInvalid,
     "prefiks bramki alarmowej: do 64 znaków ASCII bez spacji, '+', '#' i pustych poziomów, albo puste"},
    {Error::GateAlarmPrefixOverlap,
     "prefiksy bramki alarmowej i prefiks MQTT nie mogą się pokrywać (żaden nie może zaczynać drugiego)"},
    {Error::GateAlarmCodeInvalid, "kod bramki alarmowej: 1-5 cyfr"},
};

} // namespace

// Returns a Polish human-readable message for validation error `e`; "?" for a value without a message.
const char *error_message(Error e)
{
  for (const ErrorText &row : kErrorTexts)
  {
    if (row.error == e)
    {
      return row.text;
    }
  }
  return "?";
}

// Returns true when `name` is a valid RFC-1123 hostname (1–32 chars, letters/digits/'-',
// not starting or ending with '-').
bool hostname_valid(const char *name)
{
  const size_t n = std::strlen(name);
  if (n == 0 || n > kHostnameMax || name[0] == '-' || name[n - 1] == '-')
  {
    return false;
  }
  for (size_t i = 0; i < n; ++i)
  {
    const unsigned char c = static_cast<unsigned char>(name[i]);
    if (!(std::isalnum(c) || c == '-'))
    {
      return false;
    }
  }
  return true;
}


namespace
{

// Host name, Wi-Fi and time settings: the first error with its field, or none.
ValidationResult validate_identity(const Settings &s)
{
  if (!hostname_valid(s.hostname))
  {
    return {Error::HostnameInvalid, kHostnameKey};
  }
  if (std::strlen(s.wifi_ssid) > kSsidMax)
  {
    return {Error::SsidTooLong, kWifiSsidKey};
  }
  if (!wifi_pass_valid(s.wifi_pass))
  {
    return {Error::WifiPassInvalid, kWifiPassKey};
  }
  if (!time_zones::valid(s.time_zone))
  {
    return {Error::TimeZoneInvalid, kTimeZoneKey};
  }
  if (!ntp_server_valid(s.ntp_server))
  {
    return {Error::NtpServerInvalid, kNtpServerKey};
  }
  net_uplink::Uplink uplink = net_uplink::Uplink::Wifi;
  if (!net_uplink::parse_uplink(s.net_uplink, uplink))
  {
    return {Error::NetUplinkInvalid, kNetUplinkKey};
  }
  net_uplink::ApMode ap = net_uplink::ApMode::Fallback;
  if (!net_uplink::parse_ap_mode(s.ap_mode, ap))
  {
    return {Error::ApModeInvalid, kApModeKey};
  }
  return {};
}

// True when `skin` is the id of a SmartPanel skin of smartpanel_skins.
bool skin_known(const char *skin)
{
  for (int i = 0; i < smartpanel_skins::kSkinCount; ++i)
  {
    if (std::strcmp(skin, smartpanel_skins::kSkins[i].id) == 0)
    {
      return true;
    }
  }
  return false;
}

// Power timers and the screen: the first error with its field, or none.
ValidationResult validate_power_screen(const Settings &s)
{
  if (!in_range_or_zero(s.screen_off_s, kScreenOffMinS, kScreenOffMaxS))
  {
    return {Error::ScreenOffOutOfRange, kScreenOffSKey};
  }
  if (!in_range_or_zero(s.deep_sleep_s, kDeepSleepMinS, kDeepSleepMaxS))
  {
    return {Error::DeepSleepOutOfRange, kDeepSleepSKey};
  }
  if (!in_range_or_zero(s.wake_interval_s, kWakeIntervalMinS, kWakeIntervalMaxS))
  {
    return {Error::WakeIntervalOutOfRange, kWakeIntervalSKey};
  }
  if (!in_string_table(s.cpu_clock, kCpuClocks))
  {
    return {Error::CpuClockInvalid, kCpuClockKey};
  }
  if (!in_string_table(s.screen_mode, kScreenModes))
  {
    return {Error::ScreenModeInvalid, kScreenModeKey};
  }
  if (!skin_known(s.smartpanel_skin))
  {
    return {Error::SmartpanelSkinInvalid, kSmartpanelSkinKey};
  }
  return {};
}

// Address mode and the fields of mode "static" (address and mask required there, gateway and DNS
// optional): the first error with its field, or none.
ValidationResult validate_ip(const Settings &s)
{
  const bool is_static = std::strcmp(s.ip_mode, "static") == 0;
  const bool is_grenton = std::strcmp(s.ip_mode, kIpModeClu) == 0;
  if (!is_static && !is_grenton)
  {
    return {Error::IpModeInvalid, kIpModeKey};
  }
  // Walidacja pól trybu "static": adres i maska wymagane
  const bool static_empty = !is_static;
  if (!ipv4_valid(s.ip_addr, Ipv4Check::StrictAddr, static_empty))
  {
    return {Error::IpAddrInvalid, kIpAddrKey};
  }
  if (!ipv4_mask_valid(s.ip_mask, static_empty))
  {
    return {Error::IpMaskInvalid, kIpMaskKey};
  }
  if (!ipv4_valid(s.ip_gw, Ipv4Check::StrictGwDns, true))
  {
    return {Error::IpGwInvalid, kIpGwKey};
  }
  if (!ipv4_valid(s.ip_dns1, Ipv4Check::StrictGwDns, true))
  {
    return {Error::IpDns1Invalid, kIpDns1Key};
  }
  if (!ipv4_valid(s.ip_dns2, Ipv4Check::StrictGwDns, true))
  {
    return {Error::IpDns2Invalid, kIpDns2Key};
  }
  return {};
}

// Fields om_* of mode "clu" (empty allowed, a filled one must be valid, an address needs a mask):
// the first error with its field, or none.
ValidationResult validate_om_ip(const Settings &s)
{
  const bool om_has_addr = s.om_ip_addr[0] != '\0';
  const bool om_has_mask = s.om_ip_mask[0] != '\0';
  // Gdy om_ip_addr wypełniony: musi spełniać StrictAddr; 0.0.0.0 niedozwolone
  if (!ipv4_valid(s.om_ip_addr, Ipv4Check::StrictAddr, /*allow_empty=*/true))
  {
    return {Error::OmIpAddrInvalid, kOmIpAddrKey};
  }
  // Gdy om_ip_addr podany, maska też musi być podana i poprawna
  if (om_has_addr && !om_has_mask)
  {
    return {Error::OmIpMaskInvalid, kOmIpMaskKey};
  }
  if (!ipv4_mask_valid(s.om_ip_mask, /*allow_empty=*/true))
  {
    return {Error::OmIpMaskInvalid, kOmIpMaskKey};
  }
  if (!ipv4_valid(s.om_ip_gw, Ipv4Check::StrictGwDns, true))
  {
    return {Error::OmIpGwInvalid, kOmIpGwKey};
  }
  if (!ipv4_valid(s.om_ip_dns1, Ipv4Check::StrictGwDns, true))
  {
    return {Error::OmIpDns1Invalid, kOmIpDns1Key};
  }
  if (!ipv4_valid(s.om_ip_dns2, Ipv4Check::StrictGwDns, true))
  {
    return {Error::OmIpDns2Invalid, kOmIpDns2Key};
  }
  return {};
}

} // namespace

// Validates the core fields of `s` in the order of the groups above, then the optional groups of `groups`; returns
// the first error found with its field name, or {None, nullptr} when all fields are valid.
ValidationResult detail::validate(const Settings &s, const Groups &groups)
{
  ValidationResult r = validate_identity(s);
  if (r.ok())
  {
    r = validate_power_screen(s);
  }
  if (r.ok())
  {
    r = validate_ip(s);
  }
  if (r.ok())
  {
    r = validate_om_ip(s);
  }
  if (r.ok() && groups.portal != nullptr)
  {
    r = groups.portal->validate(s);
  }
  for (uint8_t i = 0; r.ok() && i < groups.count; ++i)
  {
    r = groups.ops[i]->validate(s);
  }
  return r;
}

namespace
{

// net_uplink against the board's choices: `auto` needs both links.
ValidationResult validate_uplink_choice(net_uplink::Uplink uplink, const NetChoices &choices)
{
  const bool wifi_needed = uplink == net_uplink::Uplink::Wifi || uplink == net_uplink::Uplink::Auto;
  const bool eth_needed = uplink == net_uplink::Uplink::Eth || uplink == net_uplink::Uplink::Auto;
  if (wifi_needed && !choices.wifi)
  {
    return {Error::NetUnavailable, kNetUplinkKey};
  }
  if (eth_needed && !choices.eth)
  {
    return {Error::NetUnavailable, kNetUplinkKey};
  }
  return {};
}

// True when the board offers AP mode `ap`.
bool ap_mode_offered(net_uplink::ApMode ap, const NetChoices &choices)
{
  switch (ap)
  {
  case net_uplink::ApMode::Fallback: return choices.ap_fallback;
  case net_uplink::ApMode::Service: return choices.ap_service;
  case net_uplink::ApMode::Off: return choices.ap_off;
  }
  return false;
}

} // namespace

// Checks net_uplink and ap_mode against the board's choices; a text that is no value is left to validate().
ValidationResult validate_net(const Settings &s, const NetChoices &choices)
{
  net_uplink::Uplink uplink = net_uplink::Uplink::Wifi;
  if (net_uplink::parse_uplink(s.net_uplink, uplink))
  {
    const ValidationResult r = validate_uplink_choice(uplink, choices);
    if (!r.ok())
    {
      return r;
    }
  }
  net_uplink::ApMode ap = net_uplink::ApMode::Fallback;
  if (net_uplink::parse_ap_mode(s.ap_mode, ap) && !ap_mode_offered(ap, choices))
  {
    return {Error::NetUnavailable, kApModeKey};
  }
  // The scheme alone decides: the URL format itself is checked by validate().
  if (!choices.mqtt_tls && std::strncmp(s.mqtt_url, "mqtts://", 8) == 0)
  {
    return {Error::MqttTlsUnavailable, kMqttUrlKey};
  }
  return {};
}

// Replaces a refused net_uplink and a refused ap_mode separately by the defaults.
uint8_t fallback_net(Settings &s, const Settings &defaults, const NetChoices &choices)
{
  uint8_t replaced = 0;
  net_uplink::Uplink uplink = net_uplink::Uplink::Wifi;
  if (net_uplink::parse_uplink(s.net_uplink, uplink) && !validate_uplink_choice(uplink, choices).ok())
  {
    std::memcpy(s.net_uplink, defaults.net_uplink, sizeof s.net_uplink);
    replaced |= kNetFallbackUplink;
  }
  net_uplink::ApMode ap = net_uplink::ApMode::Fallback;
  if (net_uplink::parse_ap_mode(s.ap_mode, ap) && !ap_mode_offered(ap, choices))
  {
    std::memcpy(s.ap_mode, defaults.ap_mode, sizeof s.ap_mode);
    replaced |= kNetFallbackAp;
  }
  return replaced;
}

// See settings_model.h.
void wifi_setup_patch(const char *ssid, const char *pass, JsonObject patch)
{
  patch[kWifiSsidKey] = ssid;
  patch[kWifiPassKey] = pass;
  patch[kIpModeKey] = "clu";
}

// Copies every network field (header list) of `src` into `dst`.
void copy_network_fields(Settings &dst, const Settings &src)
{
  std::memcpy(dst.hostname, src.hostname, sizeof dst.hostname);
  std::memcpy(dst.wifi_ssid, src.wifi_ssid, sizeof dst.wifi_ssid);
  std::memcpy(dst.wifi_pass, src.wifi_pass, sizeof dst.wifi_pass);
  std::memcpy(dst.ip_mode, src.ip_mode, sizeof dst.ip_mode);
  std::memcpy(dst.ip_addr, src.ip_addr, sizeof dst.ip_addr);
  std::memcpy(dst.ip_mask, src.ip_mask, sizeof dst.ip_mask);
  std::memcpy(dst.ip_gw, src.ip_gw, sizeof dst.ip_gw);
  std::memcpy(dst.ip_dns1, src.ip_dns1, sizeof dst.ip_dns1);
  std::memcpy(dst.ip_dns2, src.ip_dns2, sizeof dst.ip_dns2);
  std::memcpy(dst.om_ip_addr, src.om_ip_addr, sizeof dst.om_ip_addr);
  std::memcpy(dst.om_ip_mask, src.om_ip_mask, sizeof dst.om_ip_mask);
  std::memcpy(dst.om_ip_gw, src.om_ip_gw, sizeof dst.om_ip_gw);
  std::memcpy(dst.om_ip_dns1, src.om_ip_dns1, sizeof dst.om_ip_dns1);
  std::memcpy(dst.om_ip_dns2, src.om_ip_dns2, sizeof dst.om_ip_dns2);
  std::memcpy(dst.net_uplink, src.net_uplink, sizeof dst.net_uplink);
  std::memcpy(dst.ap_mode, src.ap_mode, sizeof dst.ap_mode);
}

// Secret Key action at start: a readable or missing record with an empty key gets a saved random key; an unreadable
// record gets a derived key in memory; a present key or skipped settings need nothing.
SecretKeyAction secret_key_action(StoredState state, bool pass_empty, bool key_reset)
{
  if (!pass_empty || state == StoredState::Skipped)
  {
    return SecretKeyAction::None;
  }
  return state == StoredState::Unreadable || key_reset ? SecretKeyAction::DeriveFromMac
                                                       : SecretKeyAction::GenerateAndSave;
}

// Looks for "clu_pass" among the replaced names.
bool key_field_reset(const ReplacedFields &rep)
{
  for (uint8_t i = 0; i < rep.count && i < kStoredFieldResetMax; ++i)
  {
    if (std::strcmp(rep.names[i], kCluPassKey) == 0)
    {
      return true;
    }
  }
  return false;
}

// A loaded or missing record may always be replaced; an unreadable or skipped one, or one with fields reset at start,
// only by a user's own save.
bool may_save(StoredState state, SaveSource source, bool fields_reset)
{
  if (fields_reset && source != SaveSource::User)
  {
    return false;
  }
  if (state == StoredState::Loaded || state == StoredState::Missing)
  {
    return true;
  }
  return source == SaveSource::User;
}

// Serialises the core fields of `s` and the optional groups of `groups` to JSON in `out`; passwords replaced by
// "_set" flags when secrets == Omit.
void detail::to_json(const Settings &s, JsonObject out, Secrets secrets, const Groups &groups)
{
  out["schema"] = s.schema;
  out[kHostnameKey] = static_cast<const char *>(s.hostname);
  out[kWifiSsidKey] = static_cast<const char *>(s.wifi_ssid);
  out[kNetUplinkKey] = static_cast<const char *>(s.net_uplink);
  out[kApModeKey] = static_cast<const char *>(s.ap_mode);
  out[kIpModeKey] = static_cast<const char *>(s.ip_mode);
  out[kIpAddrKey] = static_cast<const char *>(s.ip_addr);
  out[kIpMaskKey] = static_cast<const char *>(s.ip_mask);
  out[kIpGwKey] = static_cast<const char *>(s.ip_gw);
  out[kIpDns1Key] = static_cast<const char *>(s.ip_dns1);
  out[kIpDns2Key] = static_cast<const char *>(s.ip_dns2);
  out[kOmIpAddrKey] = static_cast<const char *>(s.om_ip_addr);
  out[kOmIpMaskKey] = static_cast<const char *>(s.om_ip_mask);
  out[kOmIpGwKey] = static_cast<const char *>(s.om_ip_gw);
  out[kOmIpDns1Key] = static_cast<const char *>(s.om_ip_dns1);
  out[kOmIpDns2Key] = static_cast<const char *>(s.om_ip_dns2);
  out[kTimeZoneKey] = s.time_zone;
  out[kNtpServerKey] = static_cast<const char *>(s.ntp_server);
  out[kScreenOffSKey] = s.screen_off_s;
  out[kDeepSleepSKey] = s.deep_sleep_s;
  out[kDeepSleepAutoKey] = s.deep_sleep_auto;
  out[kWakeIntervalSKey] = s.wake_interval_s;
  out[kCpuClockKey] = static_cast<const char *>(s.cpu_clock);
  out[kScreenModeKey] = static_cast<const char *>(s.screen_mode);
  out[kSmartpanelSkinKey] = static_cast<const char *>(s.smartpanel_skin);
  out[kOwCalibrationKey] = s.ow_calibration;
  if (groups.portal != nullptr)
  {
    groups.portal->to_json(s, out, secrets);
  }
  if (secrets == Secrets::Include)
  {
    out[kCpuClockRevKey] = s.cpu_clock_rev;
    out[kWifiPassKey] = static_cast<const char *>(s.wifi_pass);
    // The hash when one is set (Z-915).  While the migration of a 0.10.x clear password is not done yet (no hash),
    // the clear password is written back unchanged as "admin_pass", so a save after a failed migration never loses
    // it; the backup removes it again (api_config.cpp).  Once a hash is set the legacy field is dropped.
    if (s.admin_hash.iterations != 0)
    {
      admin_hash_to_json(s.admin_hash, out[kAdminHashKey].to<JsonObject>());
    }
    else if (s.legacy_admin_pass[0] != '\0')
    {
      out[kAdminPassKey] = static_cast<const char *>(s.legacy_admin_pass);
    }
  }
  else
  {
    out["wifi_pass_set"] = s.wifi_pass[0] != '\0';
    out["admin_pass_set"] = admin_password_set(s);
  }
  for (uint8_t i = 0; i < groups.count; ++i)
  {
    groups.ops[i]->to_json(s, out, secrets);
  }
}

namespace
{

enum class OmFields : uint8_t
{
  Read, // zapis z NVS i zmiany z firmware (Object Manager nadaje adres)
  Skip, // formularz WWW: adres z Object Managera jest tylko do odczytu
};

// Reads the host name, Wi-Fi and own address fields; the first error, or none.
ValidationResult read_network_fields(JsonObjectConst in, Settings &s)
{
  ValidationResult r;
  if (!(r = read_str(in, kHostnameKey, s.hostname)).ok() || !(r = read_str(in, kWifiSsidKey, s.wifi_ssid)).ok() ||
      !(r = read_str(in, kWifiPassKey, s.wifi_pass)).ok() ||
      !(r = read_str(in, kNetUplinkKey, s.net_uplink)).ok() || !(r = read_str(in, kApModeKey, s.ap_mode)).ok() ||
      !(r = read_str(in, kIpModeKey, s.ip_mode)).ok() ||
      !(r = read_str(in, kIpAddrKey, s.ip_addr)).ok() ||
      !(r = read_str(in, kIpMaskKey, s.ip_mask)).ok() ||
      !(r = read_str(in, kIpGwKey, s.ip_gw)).ok() ||
      !(r = read_str(in, kIpDns1Key, s.ip_dns1)).ok() ||
      !(r = read_str(in, kIpDns2Key, s.ip_dns2)).ok())
  {
    return r;
  }
  return {};
}

// Reads the address fields set by Object Manager (om_ip_*); the first error, or none.
ValidationResult read_om_fields(JsonObjectConst in, Settings &s)
{
  ValidationResult r;
  if (!(r = read_str(in, kOmIpAddrKey, s.om_ip_addr)).ok() ||
      !(r = read_str(in, kOmIpMaskKey, s.om_ip_mask)).ok() ||
      !(r = read_str(in, kOmIpGwKey, s.om_ip_gw)).ok() ||
      !(r = read_str(in, kOmIpDns1Key, s.om_ip_dns1)).ok() ||
      !(r = read_str(in, kOmIpDns2Key, s.om_ip_dns2)).ok())
  {
    return r;
  }
  return {};
}

// Reads the time, power and screen fields; the first error, or none.
ValidationResult read_other_fields(JsonObjectConst in, Settings &s)
{
  ValidationResult r;
  if (!(r = read_time_zone(in, s.time_zone)).ok() || !(r = read_str(in, kNtpServerKey, s.ntp_server)).ok() ||
      !(r = read_u32(in, kScreenOffSKey, s.screen_off_s)).ok() ||
      !(r = read_u32(in, kDeepSleepSKey, s.deep_sleep_s)).ok() ||
      !(r = read_bool(in, kDeepSleepAutoKey, s.deep_sleep_auto)).ok() ||
      !(r = read_u32(in, kWakeIntervalSKey, s.wake_interval_s)).ok() ||
      !(r = read_str(in, kCpuClockKey, s.cpu_clock)).ok())
  {
    return r;
  }
  if (!(r = read_str(in, kScreenModeKey, s.screen_mode)).ok() ||
      !(r = read_str(in, kSmartpanelSkinKey, s.smartpanel_skin)).ok())
  {
    return r;
  }
  return {};
}

// Reads the core fields and those of the optional groups of `groups` from `in` into `s`; om_ip_* skipped when
// om == Skip.
// A single list for both apply_json() and apply_web_json() prevents silent mismatches.
// Fields are applied in declaration order (same error-reporting order as validate()).
ValidationResult read_fields(JsonObjectConst in, Settings &s, OmFields om, const Groups &groups)
{
  ValidationResult r = read_network_fields(in, s);
  if (r.ok() && om == OmFields::Read)
  {
    r = read_om_fields(in, s);
  }
  if (r.ok())
  {
    r = read_other_fields(in, s);
  }
  if (r.ok())
  {
    r = read_bool(in, kOwCalibrationKey, s.ow_calibration);
  }
  if (r.ok() && groups.portal != nullptr)
  {
    r = groups.portal->read(in, s);
  }
  for (uint8_t i = 0; r.ok() && i < groups.count; ++i)
  {
    r = groups.ops[i]->read(in, s);
  }
  return r;
}

// Migrates settings from v0.1.81 (no om_ip_* keys): when ip_mode is "static" and ip_addr
// is set but om_ip_addr is absent, copies ip_* to om_* and switches mode to "clu".
// Only apply_stored_json() calls this (partial patches and web form do not need it).
void migrate_0_1_81(JsonObjectConst in, Settings &s)
{
  if (!in[kOmIpAddrKey].isNull() || std::strcmp(s.ip_mode, "static") != 0 || s.ip_addr[0] == '\0' ||
      s.om_ip_addr[0] != '\0')
  {
    return;
  }
  copy_str(s.om_ip_addr, s.ip_addr);
  copy_str(s.om_ip_mask, s.ip_mask);
  copy_str(s.om_ip_gw, s.ip_gw);
  copy_str(s.om_ip_dns1, s.ip_dns1);
  copy_str(s.om_ip_dns2, s.ip_dns2);
  s.ip_addr[0] = '\0';
  s.ip_mask[0] = '\0';
  s.ip_gw[0] = '\0';
  s.ip_dns1[0] = '\0';
  s.ip_dns2[0] = '\0';
  copy_str(s.ip_mode, kIpModeClu);
}

enum class Source : uint8_t
{
  Patch,
  Web,
  Stored,
};

// Stored settings only: a smartpanel_skin that is not a skin any more (a removed one, e.g. "light-wood" of
// firmware before 0.3.3) becomes the default skin, so the rest of the stored settings is kept.
// Returns true when the skin was replaced.
bool fallback_stored_skin(Settings &s)
{
  if (skin_known(s.smartpanel_skin))
  {
    return false;
  }
  copy_str(s.smartpanel_skin, smartpanel_skins::kSkins[smartpanel_skins::kDefaultSkinIndex].id);
  return true;
}

// A change of the Wi-Fi network clears the address the Object Manager gave (om_* fields): it belongs to the old
// network, so mode „clu” takes DHCP until OM sets an address again (operator 2026-10-16).  Not for stored
// settings (they were saved consistent).  Returns true when an address was cleared.
bool clear_om_after_network_change(Settings &s, const Settings &base)
{
  if (std::strcmp(s.wifi_ssid, base.wifi_ssid) == 0)
  {
    return false;
  }
  return clear_om_address(s);
}

// Stored record only (Z-915): the admin hash ("admin_hash", malformed = AdminHashInvalid, so the lenient read
// replaces it like any bad field) and the clear password of firmware up to 0.10.x ("admin_pass") into
// legacy_admin_pass.  The first error, or none.
ValidationResult read_stored_admin(JsonObjectConst in, Settings &s)
{
  JsonVariantConst hash = in[kAdminHashKey];
  if (!hash.isNull() && !admin_hash_from_json(hash, s.admin_hash))
  {
    return {Error::AdminHashInvalid, kAdminHashKey};
  }
  return read_str(in, kAdminPassKey, s.legacy_admin_pass);
}

// Applies JSON patch `in` on a copy of `base`, optionally migrates legacy formats (stored settings: the 0.1.81
// address layout and a removed skin, reported in `skin_replaced` when not null), validates the result and writes
// it to `out` on success.
// The working copy lives on the heap, not on the stack: a Settings is about 1 KB and the stack frame of
// apply_json() went over the 1024 B frame limit on the KC868-A8 build (0.3.22).  `out` may be `base`.
ValidationResult apply_from(const Settings &base, JsonObjectConst in, Settings &out, Source src, const Groups &groups,
                            bool *skin_replaced = nullptr)
{
  const std::unique_ptr<Settings> work(new (std::nothrow) Settings(base));
  if (!work)
  {
    return {Error::OutOfMemory, nullptr};
  }
  Settings &s = *work;
  ValidationResult r = read_fields(in, s, src == Source::Web ? OmFields::Skip : OmFields::Read, groups);
  if (r.ok() && src == Source::Stored)
  {
    r = read_stored_admin(in, s);
    // A record without the revision is from before 2.0.0 (Z-1012); migrate_cpu_clock() below moves it.
    s.cpu_clock_rev = in[kCpuClockRevKey] | static_cast<uint8_t>(0);
  }
  if (!r.ok())
  {
    return r;
  }
  // The removed mode "dhcp" (stored before 0.3.24 or posted) becomes „clu” without an OM address.
  migrate_dhcp_mode(s);
  // The cpu_clock default moved to "auto" in 2.0.0: a stored "240" of earlier firmware follows once (Z-1012).
  migrate_cpu_clock(s);
  // The migrations of the optional groups (MQTT: the temperature base topic of 0.2.52-0.5.4, stored, in a backup or
  // posted by an old page, joins the one prefix).
  for (uint8_t i = 0; i < groups.count; ++i)
  {
    if (groups.ops[i]->migrate != nullptr)
    {
      groups.ops[i]->migrate(in, s);
    }
  }
  if (src != Source::Stored)
  {
    clear_om_after_network_change(s, base);
  }
  if (src == Source::Stored)
  {
    migrate_0_1_81(in, s);
    const bool replaced = fallback_stored_skin(s);
    if (skin_replaced != nullptr)
    {
      *skin_replaced = replaced;
    }
  }
  s.schema = kSchemaVersion;
  r = detail::validate(s, groups);
  if (r.ok())
  {
    out = s;
  }
  return r;
}

} // namespace

// Partial update from any source (firmware, API, backup restore) with the optional groups of `groups`.
ValidationResult detail::apply_json(const Settings &base, JsonObjectConst in, Settings &out, const Groups &groups)
{
  return apply_from(base, in, out, Source::Patch, groups);
}

// Like apply_json but also handles the 0.1.81 "static"→"clu" migration and a removed skin (default skin
// instead, `skin_replaced` set when not null) for NVS reads.
ValidationResult detail::apply_stored_json(const Settings &base, JsonObjectConst in, Settings &out,
                                           const Groups &groups, bool *skin_replaced)
{
  return apply_from(base, in, out, Source::Stored, groups, skin_replaced);
}

// Stored read with the per-field fallback: removes each failing key of `doc` and retries, at most
// kStoredFieldResetMax keys; the field name is copied before its key is removed (it may point into `doc`).
ValidationResult detail::apply_stored_json_lenient(const Settings &base, JsonObject doc, Settings &out,
                                                   ReplacedFields &replaced, const Groups &groups, bool *skin_replaced)
{
  replaced = ReplacedFields{};
  while (true)
  {
    const ValidationResult r = apply_from(base, doc, out, Source::Stored, groups, skin_replaced);
    if (r.ok() || r.field == nullptr || doc[r.field].isNull() ||
        replaced.count >= kStoredFieldResetMax)
    {
      if (!r.ok())
      {
        replaced = ReplacedFields{};
      }
      return r;
    }
    char *name = replaced.names[replaced.count++];
    std::snprintf(name, kFieldNameCap, "%s", r.field);
    doc.remove(name);
  }
}

// Like apply_json but ignores om_ip_* (read-only fields not editable through the web form).
ValidationResult detail::apply_web_json(const Settings &base, JsonObjectConst in, Settings &out, const Groups &groups)
{
  return apply_from(base, in, out, Source::Web, groups);
}

// Clears the address the Object Manager gave (om_* fields); mode „clu” then takes DHCP.  Returns true when any
// field was set.
bool clear_om_address(Settings &s)
{
  const bool had = s.om_ip_addr[0] != '\0' || s.om_ip_mask[0] != '\0' || s.om_ip_gw[0] != '\0' ||
                   s.om_ip_dns1[0] != '\0' || s.om_ip_dns2[0] != '\0';
  s.om_ip_addr[0] = '\0';
  s.om_ip_mask[0] = '\0';
  s.om_ip_gw[0] = '\0';
  s.om_ip_dns1[0] = '\0';
  s.om_ip_dns2[0] = '\0';
  return had;
}

// One-time move of the cpu_clock default (contract in settings_model.h).
bool migrate_cpu_clock(Settings &s)
{
  if (s.cpu_clock_rev >= kCpuClockRev)
  {
    return false;
  }
  // The board is not known here: "auto" as on a lowering board; fallback_cpu_clock() then applies the board.
  const char *v = cpu_clock_at_load(s.cpu_clock, s.cpu_clock_rev, true);
  if (v != s.cpu_clock)
  {
    copy_str(s.cpu_clock, v);
  }
  s.cpu_clock_rev = kCpuClockRev;
  return true;
}

// The cpu_clock value of a loaded record (contract in settings_model.h).
const char *cpu_clock_at_load(const char *stored, uint8_t rev, bool cpu_auto)
{
  const bool old_default = rev < kCpuClockRev && std::strcmp(stored, "240") == 0;
  if (old_default)
  {
    return cpu_auto ? "auto" : "240";
  }
  if (!cpu_auto && std::strcmp(stored, "auto") == 0)
  {
    return "240";
  }
  return stored;
}

// cpu_clock against the board's clock lowering (contract in settings_model.h).
ValidationResult validate_cpu_clock(const Settings &s, bool cpu_auto)
{
  if (!cpu_auto && std::strcmp(s.cpu_clock, "auto") == 0)
  {
    return {Error::CpuClockUnavailable, kCpuClockKey};
  }
  return {};
}

// A stored "auto" on a board that does not lower the CPU clock (contract in settings_model.h).
bool fallback_cpu_clock(Settings &s, bool cpu_auto)
{
  const char *v = cpu_clock_at_load(s.cpu_clock, kCpuClockRev, cpu_auto);
  if (v == s.cpu_clock)
  {
    return false;
  }
  copy_str(s.cpu_clock, v);
  return true;
}

// The mode "dhcp" (removed in 0.3.24, operator 2026-10-16) or an empty mode becomes „clu” with the OM address
// cleared, which works as DHCP.  Returns true when the mode was changed.
bool migrate_dhcp_mode(Settings &s)
{
  if (std::strcmp(s.ip_mode, "dhcp") != 0 && s.ip_mode[0] != '\0')
  {
    return false;
  }
  copy_str(s.ip_mode, kIpModeClu);
  clear_om_address(s);
  return true;
}

// Evaluates an IP-mode selection from the service-screen dropdown (0 = Grenton, 1 = Static).  Returns whether the
// selection is allowed, which ip_mode string it maps to and whether the OM address is cleared (choosing „Grenton”
// drops a stale OM address, so openClu takes DHCP – the rescue path).
IpModeDecision evaluate_ip_mode_choice(uint32_t selected_index, const Settings &s)
{
  IpModeDecision d;
  switch (selected_index)
  {
  case 0:
    d.allowed = true;
    d.mode = kIpModeClu;
    d.clear_om = true;
    return d;
  case 1:
    d.mode = "static";
    if (s.ip_addr[0] == '\0')
    {
      d.allowed = false;
      d.error_msg_pl = "Brak zapisanego adresu sta\xc5\x82ych ustawie\xc5\x84. Wpisz adres na stronie WWW openClu.";
      return d;
    }
    d.allowed = true;
    return d;
  default:
    d.allowed = false;
    d.error_msg_pl = "Nieprawid\xc5\x82owy wybrany tryb";
    return d;
  }
}

// Computes the active IP configuration from `s` without touching hardware.
// Returns dhcp=true when no static address is configured in the current mode.
EffectiveIp effective_ip(const Settings &s)
{
  EffectiveIp result;
  const bool is_static = std::strcmp(s.ip_mode, "static") == 0;
  const bool is_grenton = std::strcmp(s.ip_mode, kIpModeClu) == 0;

  if (is_static && s.ip_addr[0] != '\0')
  {
    result.dhcp = false;
    copy_str(result.addr, s.ip_addr);
    copy_str(result.mask, s.ip_mask);
    copy_str(result.gw, s.ip_gw);
    copy_str(result.dns1, s.ip_dns1);
    // Pusty DNS2: zostaje puste, nie "0.0.0.0"
    if (s.ip_dns2[0] != '\0' && std::strcmp(s.ip_dns2, "0.0.0.0") != 0)
    {
      copy_str(result.dns2, s.ip_dns2);
    }
    return result;
  }

  if (is_grenton && s.om_ip_addr[0] != '\0')
  {
    result.dhcp = false;
    copy_str(result.addr, s.om_ip_addr);
    copy_str(result.mask, s.om_ip_mask);
    copy_str(result.gw, s.om_ip_gw);
    copy_str(result.dns1, s.om_ip_dns1);
    if (s.om_ip_dns2[0] != '\0' && std::strcmp(s.om_ip_dns2, "0.0.0.0") != 0)
    {
      copy_str(result.dns2, s.om_ip_dns2);
    }
    return result;
  }

  // DHCP: mode "clu" without an OM address
  return result;
}

} // namespace settings

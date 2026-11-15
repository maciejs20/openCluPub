#pragma once

// Product part of the Wi-Fi code of the net module (Z-927): which secret protects the configuration AP (none: the AP is
// always open, op. 2026-11-02), whether the panel is set up (the AP stays on until then), the Wi-Fi mode left when
// neither the station nor the AP runs, and the fixed startupPortal name the discovery asks first and the
// startupPortal tile description.  Inline data, no code
// of its own.  Another product supplies this header under
// the same name.
//
// Threads: net task only.

#include <WiFi.h>

#include <cstddef>

#include "settings_admin.h"
#include "settings_model.h"

namespace net
{

// Mode set when Wi-Fi is not in use (end of the station driver, AP stop without a started station).  openClu: off.
inline constexpr wifi_mode_t kWifiModeUnused = WIFI_OFF;

// Bytes of the AP secret that decide whether it changed (with the end mark, see ap_secret()): the empty text only.
inline constexpr std::size_t kApSecretBytes = 1;

// Text the AP passphrase is made from.  openClu: always empty, so the configuration AP is open (op. 2026-11-02); it
// stays on only until the panel is set up (admin_set()).
inline const char *ap_secret(const settings::Settings &)
{
  return "";
}

// Whether the admin password is set: a hash, or a clear password of firmware up to 0.10.x waiting for its migration
// (settings::admin_password_set, Z-915).  False keeps the configuration AP on (net_uplink::Input::admin_set,
// op. 2026-11-02).
inline bool admin_set(const settings::Settings &s)
{
  return settings::admin_password_set(s);
}

// espPlatform hook (contract section 7.1): the discovery name, read by the net task at every discovery round.  The
// openClu compiles no host name of any network into the image (Z-931, op. 2026-11-02): it returns "", so the portal
// is found by mDNS or by the portal URL setting.  Returns a static string.
inline const char *portal_discovery_host(const settings::Settings &)
{
  return "";
}

// espPlatform hook (contract section 7.2): the description field of the startupPortal registration body.  User text
// (Polish); no quote, backslash or control characters, the body is built without escaping.  Returns a static string.
inline const char *portal_description()
{
  return "openClu – sterownik ESP32";
}

} // namespace net

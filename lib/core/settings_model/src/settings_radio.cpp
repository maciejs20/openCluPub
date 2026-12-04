// Radio fields of the settings model: wifi_roaming (Wi-Fi roaming with 802.11r, Z-1023) and light_sleep (automatic
// light sleep, Z-1018), each its own optional field group (wifi_roaming_group(), light_sleep_group()): linked only
// where the build passes FieldSet::wifi_roaming / FieldSet::light_sleep (G6).  JSON read and output; both are plain
// booleans, so the check accepts every value.
//
// Pure functions: any task.

#include "settings_internal.h"

#include "settings_keys.h"

namespace settings
{

using detail::read_bool;

namespace
{

// Reads wifi_roaming; FieldTypeMismatch for a non-boolean, absent: unchanged.
ValidationResult read_roaming(JsonObjectConst in, Settings &s)
{
  return read_bool(in, kWifiRoamingKey, s.wifi_roaming);
}

// Reads light_sleep; FieldTypeMismatch for a non-boolean, absent: unchanged.
ValidationResult read_light_sleep(JsonObjectConst in, Settings &s)
{
  return read_bool(in, kLightSleepKey, s.light_sleep);
}

// A boolean field has no value to refuse: always no error.
ValidationResult validate_bool(const Settings &)
{
  return {};
}

// Writes wifi_roaming (no secret, same for both Secrets modes).
void roaming_to_json(const Settings &s, JsonObject out, Secrets)
{
  out[kWifiRoamingKey] = s.wifi_roaming;
}

// Writes light_sleep (no secret, same for both Secrets modes).
void light_sleep_to_json(const Settings &s, JsonObject out, Secrets)
{
  out[kLightSleepKey] = s.light_sleep;
}

} // namespace

// The Wi-Fi roaming group: read and output; no migration of old keys.
const GroupOps &wifi_roaming_group()
{
  static constexpr GroupOps kOps{ read_roaming, validate_bool, roaming_to_json, nullptr };
  return kOps;
}

// The light sleep group: read and output; no migration of old keys.
const GroupOps &light_sleep_group()
{
  static constexpr GroupOps kOps{ read_light_sleep, validate_bool, light_sleep_to_json, nullptr };
  return kOps;
}

} // namespace settings

// Settings field groups of the MQTT plugin: the broker group (settings_model.h FieldSet::mqtt: broker, credentials,
// topic prefix, client id, TLS check, keepalive) and the channel group (FieldSet::mqtt_channels: the "no data" time,
// mirror and temperature publishing, with the migration of the old temperature base topic; absent in the gatealarm
// image) – their JSON reads, checks and output, and the topic prefix reader the alarm gateway group shares
// (detail::read_topic_prefix).  Linked only where a build passes FieldSet::mqtt (mqtt_group(),
// mqtt_channels_group()) or calls migrate_temps_base(); mqtt_text (mqtt_model::) is used here and in
// settings_gate_alarm.cpp.
//
// Only pure functions: call from any task.

#include "settings_internal.h"
#include "settings_model.h"
#include "settings_keys.h"
#include "mqtt_text.h"
#include "net_text.h"

#include <cstring>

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

// Valid mqtt_tls_verify values (settings_model.h).
static const char *const kMqttTlsModes[] = { "bundle", "ca", "none", nullptr };

// Channel group: the "no data" time 0-86400 s and the temperature period 10-3600 s (the switches need no check).
ValidationResult validate_mqtt_channels(const Settings &s)
{
  if (s.mqtt_timeout_s > kMqttTimeoutMaxS)
  {
    return {Error::MqttTimeoutOutOfRange, kMqttTimeoutSKey};
  }
  if (s.mqtt_temps_period_s < kMqttTempsPeriodMinS || s.mqtt_temps_period_s > kMqttTempsPeriodMaxS)
  {
    return {Error::MqttTempsPeriodOutOfRange, kMqttTempsPeriodSKey};
  }
  return {};
}

// MQTT broker fields: the first error with its field, or none.  The URL may be empty only while
// MQTT is disabled.
ValidationResult validate_mqtt(const Settings &s)
{
  net_broker::BrokerUrl url;
  if (s.mqtt_url[0] != '\0' && !net_broker::parse_broker_url(s.mqtt_url, url))
  {
    return {Error::MqttUrlInvalid, kMqttUrlKey};
  }
  if (s.mqtt_enabled && s.mqtt_url[0] == '\0')
  {
    return {Error::MqttEnableNeedsUrl, kMqttEnabledKey};
  }
  if (!printable_ascii(s.mqtt_user))
  {
    return {Error::MqttUserInvalid, kMqttUserKey};
  }
  if (!printable_ascii(s.mqtt_pass))
  {
    return {Error::MqttPassInvalid, kMqttPassKey};
  }
  if (s.mqtt_prefix[0] != '\0' && !mqtt_model::prefix_valid(s.mqtt_prefix, kMqttPrefixMax))
  {
    return {Error::MqttPrefixInvalid, kMqttPrefixKey};
  }
  if (!mqtt_model::client_id_valid(s.mqtt_client_id, kMqttClientIdMax))
  {
    return {Error::MqttClientIdInvalid, kMqttClientIdKey};
  }
  if (s.mqtt_keepalive_s < kMqttKeepaliveMinS || s.mqtt_keepalive_s > kMqttKeepaliveMaxS)
  {
    return {Error::MqttKeepaliveOutOfRange, kMqttKeepaliveSKey};
  }
  if (!in_string_table(s.mqtt_tls_verify, kMqttTlsModes))
  {
    return {Error::MqttTlsVerifyInvalid, kMqttTlsVerifyKey};
  }
  return {};
}

// Reads the topic prefix of `key` (mqtt_prefix) into the 64-character field `dst`.
ValidationResult read_prefix(JsonObjectConst in, char (&dst)[kMqttPrefixMax + 1])
{
  return detail::read_topic_prefix(in, kMqttPrefixKey, dst, Error::MqttPrefixInvalid);
}

// Reads the MQTT broker fields; the first error, or none.  An empty password keeps the stored one (the
// web form does not know it).
ValidationResult read_mqtt_fields(JsonObjectConst in, Settings &s)
{
  ValidationResult r;
  if (!(r = read_bool(in, kMqttEnabledKey, s.mqtt_enabled)).ok() || !(r = read_str(in, kMqttUrlKey, s.mqtt_url)).ok() ||
      !(r = read_str(in, kMqttUserKey, s.mqtt_user)).ok() ||
      !(r = read_str(in, kMqttPassKey, s.mqtt_pass, /*empty_means_unchanged=*/true)).ok() ||
      !(r = read_prefix(in, s.mqtt_prefix)).ok() || !(r = read_str(in, kMqttClientIdKey, s.mqtt_client_id)).ok() ||
      !(r = read_u32(in, kMqttKeepaliveSKey, s.mqtt_keepalive_s)).ok() ||
      !(r = read_str(in, kMqttTlsVerifyKey, s.mqtt_tls_verify)).ok())
  {
    return r;
  }
  return {};
}

// Reads the MQTT channel fields; the first error, or none.
ValidationResult read_mqtt_channel_fields(JsonObjectConst in, Settings &s)
{
  ValidationResult r;
  if (!(r = read_u32(in, kMqttTimeoutSKey, s.mqtt_timeout_s)).ok() ||
      !(r = read_bool(in, kMqttMirrorOutputsKey, s.mqtt_mirror_outputs)).ok() ||
      !(r = read_bool(in, kMqttMirrorInputsKey, s.mqtt_mirror_inputs)).ok() ||
      !(r = read_bool(in, kMqttTempsEnabledKey, s.mqtt_temps_enabled)).ok() ||
      !(r = read_u32(in, kMqttTempsPeriodSKey, s.mqtt_temps_period_s)).ok())
  {
    return r;
  }
  return {};
}

// Writes the MQTT fields; the password only with Secrets::Include (else its "_set" flag).
void mqtt_to_json(const Settings &s, JsonObject out, Secrets secrets)
{
  out[kMqttEnabledKey] = s.mqtt_enabled;
  out[kMqttUrlKey] = static_cast<const char *>(s.mqtt_url);
  out[kMqttUserKey] = static_cast<const char *>(s.mqtt_user);
  out[kMqttPrefixKey] = static_cast<const char *>(s.mqtt_prefix);
  out[kMqttClientIdKey] = static_cast<const char *>(s.mqtt_client_id);
  out[kMqttKeepaliveSKey] = s.mqtt_keepalive_s;
  out[kMqttTlsVerifyKey] = static_cast<const char *>(s.mqtt_tls_verify);
  if (secrets == Secrets::Include)
  {
    out[kMqttPassKey] = static_cast<const char *>(s.mqtt_pass);
  }
  else
  {
    out["mqtt_pass_set"] = s.mqtt_pass[0] != '\0';
  }
}

// Writes the MQTT channel fields (no secrets in this group).
void mqtt_channels_to_json(const Settings &s, JsonObject out, Secrets)
{
  out[kMqttTimeoutSKey] = s.mqtt_timeout_s;
  out[kMqttMirrorOutputsKey] = s.mqtt_mirror_outputs;
  out[kMqttMirrorInputsKey] = s.mqtt_mirror_inputs;
  out[kMqttTempsEnabledKey] = s.mqtt_temps_enabled;
  out[kMqttTempsPeriodSKey] = s.mqtt_temps_period_s;
}

// The migration hook of the MQTT channel group: the old temperature base topic joins the prefix (migrate_temps_base()).
void mqtt_migrate(JsonObjectConst in, Settings &s)
{
  migrate_temps_base(in, s);
}

} // namespace

// A text with a NUL inside ("a\u0000+") is refused instead of being cut at the NUL, one trailing '/' is collapsed
// ("/kc868/" -> "/kc868"); the group's check judges the rest.
ValidationResult detail::read_topic_prefix(JsonObjectConst in, const char *key, char (&dst)[kMqttPrefixMax + 1],
                                           Error invalid)
{
  JsonVariantConst v = in[key];
  if (v.is<JsonString>() && v.as<JsonString>().size() != std::strlen(v.as<const char *>()))
  {
    return {invalid, key};
  }
  // One byte more than the field, so "<64 characters>/" still fits before the '/' is collapsed.
  char text[kMqttPrefixMax + 2] = {};
  copy_str(text, dst);
  const ValidationResult r = read_str(in, key, text);
  if (!r.ok())
  {
    return r;
  }
  mqtt_model::prefix_normalize(text);
  if (std::strlen(text) > kMqttPrefixMax)
  {
    return {Error::FieldTooLong, key};
  }
  copy_str(dst, text);
  return {};
}

// Old base, temperatures on, valid as a prefix after the trailing '/' is collapsed, different from the prefix.
bool migrate_temps_base(JsonObjectConst in, Settings &s)
{
  JsonVariantConst v = in[kOldMqttTempsBaseKey];
  if (!s.mqtt_temps_enabled || !v.is<const char *>())
  {
    return false;
  }
  const char *base = v.as<const char *>();
  char prefix[kMqttPrefixMax + 2] = {};
  if (std::strlen(base) >= sizeof prefix || v.as<JsonString>().size() != std::strlen(base))
  {
    return false;
  }
  copy_str(prefix, base);
  mqtt_model::prefix_normalize(prefix);
  if (!mqtt_model::prefix_valid(prefix, kMqttPrefixMax) || std::strcmp(prefix, s.mqtt_prefix) == 0)
  {
    return false;
  }
  copy_str(s.mqtt_prefix, prefix);
  return true;
}

// The hooks of the MQTT broker field group (no migration: the old base topic belongs to the channel group).
const GroupOps &mqtt_group()
{
  static constexpr GroupOps kOps{ read_mqtt_fields, validate_mqtt, mqtt_to_json, nullptr };
  return kOps;
}

// The hooks of the MQTT channel field group.
const GroupOps &mqtt_channels_group()
{
  static constexpr GroupOps kOps{ read_mqtt_channel_fields, validate_mqtt_channels, mqtt_channels_to_json,
                                  mqtt_migrate };
  return kOps;
}

} // namespace settings

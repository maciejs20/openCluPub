// Settings field group of the MQTT plugin (settings_model.h FieldSet::mqtt): broker, credentials, topic prefix,
// client id, TLS check, timeouts, mirror and temperature publishing – their JSON reads, checks, output and the
// migration of the old temperature base topic.  Linked only where a build passes FieldSet::mqtt (mqtt_group()) or calls
// migrate_temps_base(); mqtt_text (mqtt_model::) is used only here.
//
// Only pure functions: call from any task.

#include "settings_internal.h"
#include "settings_model.h"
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

// Mirror and temperature fields of the MQTT group: the period 10-3600 s (the switches need no check).
ValidationResult validate_mqtt_publish(const Settings &s)
{
  if (s.mqtt_temps_period_s < kMqttTempsPeriodMinS || s.mqtt_temps_period_s > kMqttTempsPeriodMaxS)
  {
    return {Error::MqttTempsPeriodOutOfRange, "mqtt_temps_period_s"};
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
    return {Error::MqttUrlInvalid, "mqtt_url"};
  }
  if (s.mqtt_enabled && s.mqtt_url[0] == '\0')
  {
    return {Error::MqttEnableNeedsUrl, "mqtt_enabled"};
  }
  if (!printable_ascii(s.mqtt_user))
  {
    return {Error::MqttUserInvalid, "mqtt_user"};
  }
  if (!printable_ascii(s.mqtt_pass))
  {
    return {Error::MqttPassInvalid, "mqtt_pass"};
  }
  if (s.mqtt_prefix[0] != '\0' && !mqtt_model::prefix_valid(s.mqtt_prefix, kMqttPrefixMax))
  {
    return {Error::MqttPrefixInvalid, "mqtt_prefix"};
  }
  if (!mqtt_model::client_id_valid(s.mqtt_client_id, kMqttClientIdMax))
  {
    return {Error::MqttClientIdInvalid, "mqtt_client_id"};
  }
  if (s.mqtt_keepalive_s < kMqttKeepaliveMinS || s.mqtt_keepalive_s > kMqttKeepaliveMaxS)
  {
    return {Error::MqttKeepaliveOutOfRange, "mqtt_keepalive_s"};
  }
  if (!in_string_table(s.mqtt_tls_verify, kMqttTlsModes))
  {
    return {Error::MqttTlsVerifyInvalid, "mqtt_tls_verify"};
  }
  if (s.mqtt_timeout_s > kMqttTimeoutMaxS)
  {
    return {Error::MqttTimeoutOutOfRange, "mqtt_timeout_s"};
  }
  return validate_mqtt_publish(s);
}

// Reads the topic prefix: a text with a NUL inside ("a\u0000+") is refused instead of being cut at the NUL, one
// trailing '/' is collapsed ("/kc868/" -> "/kc868"); validate_mqtt() judges the rest.
ValidationResult read_prefix(JsonObjectConst in, char (&dst)[kMqttPrefixMax + 1])
{
  JsonVariantConst v = in["mqtt_prefix"];
  if (v.is<JsonString>() && v.as<JsonString>().size() != std::strlen(v.as<const char *>()))
  {
    return {Error::MqttPrefixInvalid, "mqtt_prefix"};
  }
  // One byte more than the field, so "<64 characters>/" still fits before the '/' is collapsed.
  char text[kMqttPrefixMax + 2] = {};
  copy_str(text, dst);
  const ValidationResult r = read_str(in, "mqtt_prefix", text);
  if (!r.ok())
  {
    return r;
  }
  mqtt_model::prefix_normalize(text);
  if (std::strlen(text) > kMqttPrefixMax)
  {
    return {Error::FieldTooLong, "mqtt_prefix"};
  }
  copy_str(dst, text);
  return {};
}

// Reads the MQTT broker fields; the first error, or none.  An empty password keeps the stored one (the
// web form does not know it).
ValidationResult read_mqtt_fields(JsonObjectConst in, Settings &s)
{
  ValidationResult r;
  if (!(r = read_bool(in, "mqtt_enabled", s.mqtt_enabled)).ok() || !(r = read_str(in, "mqtt_url", s.mqtt_url)).ok() ||
      !(r = read_str(in, "mqtt_user", s.mqtt_user)).ok() ||
      !(r = read_str(in, "mqtt_pass", s.mqtt_pass, /*empty_means_unchanged=*/true)).ok() ||
      !(r = read_prefix(in, s.mqtt_prefix)).ok() || !(r = read_str(in, "mqtt_client_id", s.mqtt_client_id)).ok() ||
      !(r = read_u32(in, "mqtt_keepalive_s", s.mqtt_keepalive_s)).ok() ||
      !(r = read_str(in, "mqtt_tls_verify", s.mqtt_tls_verify)).ok() ||
      !(r = read_u32(in, "mqtt_timeout_s", s.mqtt_timeout_s)).ok())
  {
    return r;
  }
  if (!(r = read_bool(in, "mqtt_mirror_outputs", s.mqtt_mirror_outputs)).ok() ||
      !(r = read_bool(in, "mqtt_mirror_inputs", s.mqtt_mirror_inputs)).ok() ||
      !(r = read_bool(in, "mqtt_temps_enabled", s.mqtt_temps_enabled)).ok() ||
      !(r = read_u32(in, "mqtt_temps_period_s", s.mqtt_temps_period_s)).ok())
  {
    return r;
  }
  return {};
}

// Writes the MQTT fields; the password only with Secrets::Include (else its "_set" flag).
void mqtt_to_json(const Settings &s, JsonObject out, Secrets secrets)
{
  out["mqtt_enabled"] = s.mqtt_enabled;
  out["mqtt_url"] = static_cast<const char *>(s.mqtt_url);
  out["mqtt_user"] = static_cast<const char *>(s.mqtt_user);
  out["mqtt_prefix"] = static_cast<const char *>(s.mqtt_prefix);
  out["mqtt_client_id"] = static_cast<const char *>(s.mqtt_client_id);
  out["mqtt_keepalive_s"] = s.mqtt_keepalive_s;
  out["mqtt_tls_verify"] = static_cast<const char *>(s.mqtt_tls_verify);
  out["mqtt_timeout_s"] = s.mqtt_timeout_s;
  out["mqtt_mirror_outputs"] = s.mqtt_mirror_outputs;
  out["mqtt_mirror_inputs"] = s.mqtt_mirror_inputs;
  out["mqtt_temps_enabled"] = s.mqtt_temps_enabled;
  out["mqtt_temps_period_s"] = s.mqtt_temps_period_s;
  if (secrets == Secrets::Include)
  {
    out["mqtt_pass"] = static_cast<const char *>(s.mqtt_pass);
  }
  else
  {
    out["mqtt_pass_set"] = s.mqtt_pass[0] != '\0';
  }
}

// The migration hook of the MQTT group: the old temperature base topic joins the prefix (migrate_temps_base()).
void mqtt_migrate(JsonObjectConst in, Settings &s)
{
  migrate_temps_base(in, s);
}

} // namespace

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

// The hooks of the MQTT field group.
const GroupOps &mqtt_group()
{
  static constexpr GroupOps kOps{ read_mqtt_fields, validate_mqtt, mqtt_to_json, mqtt_migrate };
  return kOps;
}

} // namespace settings

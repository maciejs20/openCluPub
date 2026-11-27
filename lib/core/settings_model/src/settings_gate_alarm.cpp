// Settings field group of the MQTT alarm gateway (settings_model.h FieldSet::gate_alarm, docs/gate-alarm/alarm.md
// 7.2): the hub prefixes <P> and <S>, the command switches, scenes as outputs and the local code – JSON read, check
// (prefix rule of mqtt_prefix plus the overlap rule of 6.4) and output.  Linked only where a build passes
// FieldSet::gate_alarm (the gatealarm image, G6).
//
// Only pure functions: call from any task.

#include "settings_internal.h"
#include "settings_model.h"
#include "settings_keys.h"
#include "mqtt_text.h"

#include <cstring>

namespace settings
{

using detail::read_bool;
using detail::read_str;
using detail::read_topic_prefix;

namespace
{

// The gateway prefixes share the reader of mqtt_prefix (its 64-character field).
static_assert(kGateAlarmPrefixMax == kMqttPrefixMax, "gateway prefixes use the mqtt_prefix reader");

// True when `code` is empty (not set) or 1..kGateAlarmCodeMax decimal digits.
bool code_valid(const char *code)
{
  const std::size_t n = std::strlen(code);
  if (n > kGateAlarmCodeMax)
  {
    return false;
  }
  for (std::size_t i = 0; i < n; ++i)
  {
    if (code[i] < '0' || code[i] > '9')
    {
      return false;
    }
  }
  return true;
}

// Reads the gateway fields; an empty gate_alarm_code keeps the stored one, kGateAlarmCodeRemove removes it.  The code
// is read through a buffer one byte longer than the field, so "123456" is refused by the check, not cut.
ValidationResult read_gate_alarm(JsonObjectConst in, Settings &s)
{
  ValidationResult r;
  if (!(r = read_topic_prefix(in, kGateAlarmPubPrefixKey, s.gate_alarm_pub_prefix,
                              Error::GateAlarmPrefixInvalid)).ok() ||
      !(r = read_topic_prefix(in, kGateAlarmSubPrefixKey, s.gate_alarm_sub_prefix,
                              Error::GateAlarmPrefixInvalid)).ok() ||
      !(r = read_bool(in, kGateAlarmArmKey, s.gate_alarm_arm)).ok() ||
      !(r = read_bool(in, kGateAlarmDisarmKey, s.gate_alarm_disarm)).ok() ||
      !(r = read_bool(in, kGateAlarmOutputsKey, s.gate_alarm_outputs)).ok() ||
      !(r = read_bool(in, kGateAlarmScenesKey, s.gate_alarm_scenes)).ok())
  {
    return r;
  }
  char code[kGateAlarmCodeMax + 2] = {};
  detail::copy_str(code, s.gate_alarm_code);
  if (!(r = read_str(in, kGateAlarmCodeKey, code, /*empty_means_unchanged=*/true)).ok())
  {
    return r.error == Error::FieldTooLong ? ValidationResult{Error::GateAlarmCodeInvalid, kGateAlarmCodeKey} : r;
  }
  if (std::strcmp(code, kGateAlarmCodeRemove) == 0)
  {
    code[0] = '\0';
  }
  if (!code_valid(code))
  {
    return {Error::GateAlarmCodeInvalid, kGateAlarmCodeKey};
  }
  detail::copy_str(s.gate_alarm_code, code);
  return {};
}

// Prefixes: empty (not configured) or valid by the mqtt_prefix rule; none of <P>, <S> and the effective mqtt_prefix
// (empty = "/cluBridge/<hostname>") is a topic-level prefix of another (6.4); the code: empty or 1-5 digits.
ValidationResult validate_gate_alarm(const Settings &s)
{
  if (s.gate_alarm_pub_prefix[0] != '\0' && !mqtt_model::prefix_valid(s.gate_alarm_pub_prefix, kGateAlarmPrefixMax))
  {
    return {Error::GateAlarmPrefixInvalid, kGateAlarmPubPrefixKey};
  }
  if (s.gate_alarm_sub_prefix[0] != '\0' && !mqtt_model::prefix_valid(s.gate_alarm_sub_prefix, kGateAlarmPrefixMax))
  {
    return {Error::GateAlarmPrefixInvalid, kGateAlarmSubPrefixKey};
  }
  char own[kMqttPrefixMax + 1] = {};
  if (!mqtt_model::effective_prefix(own, sizeof own, s.mqtt_prefix, s.hostname))
  {
    own[0] = '\0';
  }
  if (mqtt_model::prefixes_overlap(s.gate_alarm_pub_prefix, own))
  {
    return {Error::GateAlarmPrefixOverlap, kGateAlarmPubPrefixKey};
  }
  if (mqtt_model::prefixes_overlap(s.gate_alarm_sub_prefix, own) ||
      mqtt_model::prefixes_overlap(s.gate_alarm_pub_prefix, s.gate_alarm_sub_prefix))
  {
    return {Error::GateAlarmPrefixOverlap, kGateAlarmSubPrefixKey};
  }
  if (!code_valid(s.gate_alarm_code))
  {
    return {Error::GateAlarmCodeInvalid, kGateAlarmCodeKey};
  }
  return {};
}

// Writes the gateway fields; the code itself only for NVS and the backup (Secrets::Include), else its "_set" flag.
void gate_alarm_to_json(const Settings &s, JsonObject out, Secrets secrets)
{
  out[kGateAlarmPubPrefixKey] = static_cast<const char *>(s.gate_alarm_pub_prefix);
  out[kGateAlarmSubPrefixKey] = static_cast<const char *>(s.gate_alarm_sub_prefix);
  out[kGateAlarmArmKey] = s.gate_alarm_arm;
  out[kGateAlarmDisarmKey] = s.gate_alarm_disarm;
  out[kGateAlarmOutputsKey] = s.gate_alarm_outputs;
  out[kGateAlarmScenesKey] = s.gate_alarm_scenes;
  if (secrets == Secrets::Include)
  {
    out[kGateAlarmCodeKey] = static_cast<const char *>(s.gate_alarm_code);
  }
  else
  {
    out["gate_alarm_code_set"] = s.gate_alarm_code[0] != '\0';
  }
}

} // namespace

// The gateway group: read, check and output; no migration of old keys.
const GroupOps &gate_alarm_group()
{
  static constexpr GroupOps kOps{ read_gate_alarm, validate_gate_alarm, gate_alarm_to_json, nullptr };
  return kOps;
}

} // namespace settings

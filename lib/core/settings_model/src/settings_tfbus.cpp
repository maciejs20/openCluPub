// Settings field group of the TF-Bus module (settings_model.h FieldSet::tfbus, docs/tfbus-spec.md §5.5): the
// imitated module type, its serial number, the line rate and the SmartPanel sensor values – their JSON reads, checks
// and output and the board check of the type (the default type is in settings_model.cpp: make_defaults() needs it
// in every image).  Built in every image; linked only where a build passes FieldSet::tfbus (tfbus_group()) or calls
// a function of this file.
//
// Only pure functions: call from any task.

#include "settings_internal.h"
#include "settings_model.h"
#include "settings_keys.h"

#include <cstring>

namespace settings
{

using detail::read_str;
using detail::read_u32;

namespace
{

// One module type with its JSON text.
struct ModuleName
{
  TfbusModule module;
  const char *text;
};

// Every module type and its text.
constexpr ModuleName kModuleNames[] = {
    {TfbusModule::SmartPanel, kTfbusModuleSmartPanel},
    {TfbusModule::Io8, kTfbusModuleIo8},
    {TfbusModule::DinMini, kTfbusModuleDinMini},
};

// The JSON text of a module type; nullptr for a value outside the enum.
const char *module_text(TfbusModule module)
{
  for (const ModuleName &row : kModuleNames)
  {
    if (row.module == module)
    {
      return row.text;
    }
  }
  return nullptr;
}

// tfbus_module from its text; FieldTypeMismatch / FieldTooLong like read_str, any other text TfbusModuleInvalid.  A
// missing key leaves `dst` unchanged.
ValidationResult read_module(JsonObjectConst in, TfbusModule &dst)
{
  if (in[kTfbusModuleKey].isNull())
  {
    return {};
  }
  char text[kTfbusModuleMax + 1] = {};
  const ValidationResult r = read_str(in, kTfbusModuleKey, text);
  if (!r.ok())
  {
    return r;
  }
  for (const ModuleName &row : kModuleNames)
  {
    if (std::strcmp(text, row.text) == 0)
    {
      dst = row.module;
      return {};
    }
  }
  return {Error::TfbusModuleInvalid, kTfbusModuleKey};
}

// A whole number field `key` within [min, max] into `dst`: FieldTypeMismatch when not an integer, `range` when
// outside (also beyond the int32 range); absent: unchanged (`present` false).
ValidationResult read_ranged(JsonObjectConst in, const char *key, int32_t min, int32_t max, Error range, int32_t &dst,
                             bool &present) noexcept
{
  JsonVariantConst v = in[key];
  present = false;
  if (v.isNull())
  {
    return {};
  }
  if (!v.is<int32_t>())
  {
    return v.is<long long>() || v.is<unsigned long long>() ? ValidationResult{range, key}
                                                           : ValidationResult{Error::FieldTypeMismatch, key};
  }
  const int32_t n = v.as<int32_t>();
  if (n < min || n > max)
  {
    return {range, key};
  }
  dst = n;
  present = true;
  return {};
}

// tfbus_temp_c and tfbus_light (range checked while read: the fields are narrower than the JSON number).
ValidationResult read_sensors(JsonObjectConst in, Settings &s) noexcept
{
  int32_t v = 0;
  bool present = false;
  ValidationResult r = read_ranged(in, kTfbusTempCKey, kTfbusTempMin, kTfbusTempMax, Error::TfbusTempOutOfRange, v,
                                   present);
  if (!r.ok())
  {
    return r;
  }
  if (present)
  {
    s.tfbus_temp_c = static_cast<int16_t>(v);
  }
  r = read_ranged(in, kTfbusLightKey, 0, kTfbusLightMax, Error::TfbusLightOutOfRange, v, present);
  if (r.ok() && present)
  {
    s.tfbus_light = static_cast<uint16_t>(v);
  }
  return r;
}

// Reads the module type, serial number, line rate and the sensor values; the first error, or none.
ValidationResult read_tfbus(JsonObjectConst in, Settings &s)
{
  ValidationResult r;
  if (!(r = read_module(in, s.tfbus_module)).ok() || !(r = read_u32(in, kTfbusSnKey, s.tfbus_sn)).ok() ||
      !(r = read_u32(in, kTfbusBaudKey, s.tfbus_baud)).ok())
  {
    return r;
  }
  return read_sensors(in, s);
}

// The module type value, the serial number (not 0, not 0xFFFFFFFF), the line rate range and the sensor value
// ranges; the first error.
ValidationResult validate_tfbus_fields(const Settings &s)
{
  if (module_text(s.tfbus_module) == nullptr)
  {
    return {Error::TfbusModuleInvalid, kTfbusModuleKey};
  }
  if (s.tfbus_sn == kTfbusSnNone || s.tfbus_sn == kTfbusSnBroadcast)
  {
    return {Error::TfbusSnInvalid, kTfbusSnKey};
  }
  if (s.tfbus_baud < kTfbusBaudMin || s.tfbus_baud > kTfbusBaudMax)
  {
    return {Error::TfbusBaudOutOfRange, kTfbusBaudKey};
  }
  if (s.tfbus_temp_c < kTfbusTempMin || s.tfbus_temp_c > kTfbusTempMax)
  {
    return {Error::TfbusTempOutOfRange, kTfbusTempCKey};
  }
  if (s.tfbus_light > kTfbusLightMax)
  {
    return {Error::TfbusLightOutOfRange, kTfbusLightKey};
  }
  return {};
}

// Writes the five fields (no secrets in this group).
void tfbus_to_json(const Settings &s, JsonObject out, Secrets)
{
  const char *text = module_text(s.tfbus_module);
  out[kTfbusModuleKey] = text != nullptr ? text : kTfbusModuleSmartPanel;
  out[kTfbusSnKey] = s.tfbus_sn;
  out[kTfbusBaudKey] = s.tfbus_baud;
  out[kTfbusTempCKey] = s.tfbus_temp_c;
  out[kTfbusLightKey] = s.tfbus_light;
}

} // namespace

// The module type must be one the board offers.
ValidationResult validate_tfbus(const Settings &s, const TfbusChoices &choices)
{
  const bool offered = (s.tfbus_module == TfbusModule::SmartPanel && choices.smartpanel) ||
                       (s.tfbus_module == TfbusModule::Io8 && choices.io_din8) ||
                       (s.tfbus_module == TfbusModule::DinMini && choices.din_mini);
  if (!offered)
  {
    return {Error::TfbusModuleUnavailable, kTfbusModuleKey};
  }
  return {};
}

// A type the board does not offer becomes the default type.
bool fallback_tfbus(Settings &s, const Settings &defaults, const TfbusChoices &choices)
{
  if (validate_tfbus(s, choices).ok())
  {
    return false;
  }
  s.tfbus_module = defaults.tfbus_module;
  return true;
}

// The hooks of the TF-Bus module field group (no migration).
const GroupOps &tfbus_group()
{
  static constexpr GroupOps kOps{ read_tfbus, validate_tfbus_fields, tfbus_to_json, nullptr };
  return kOps;
}

} // namespace settings

#pragma once

// Internal helpers of the settings model (lib/core/settings_model), shared by its core (settings_model.cpp), the
// optional field groups (settings_clu.cpp, settings_mqtt.cpp) and the portal group (settings_portal.cpp): text copy
// and checks, typed JSON field reads.  Not part of the public API; include only from the library's sources.
//
// Only pure functions: call from any task.

#include "copy_bounded.h"
#include "settings_model.h"

#include <ArduinoJson.h>

#include <cstddef>
#include <cstring>

namespace settings::detail
{

// Returns true when `value` is one of the NUL-terminated strings in `table`.
inline bool in_string_table(const char *value, const char *const *table)
{
  for (; *table != nullptr; ++table)
  {
    if (std::strcmp(value, *table) == 0)
    {
      return true;
    }
  }
  return false;
}

template <size_t N>
// Copies `src` into the fixed-size `dst`, truncating to fit and always NUL-terminating.
// `src` == nullptr writes an empty string.
inline void copy_str(char (&dst)[N], const char *src)
{
  if (src == nullptr)
  {
    dst[0] = '\0';
    return;
  }
  core_text::copy_bounded(dst, src, N - 1);
  dst[N - 1] = '\0';
}

// Returns true when every character of `s` is printable ASCII (0x20–0x7E).
inline bool printable_ascii(const char *s)
{
  for (; *s != '\0'; ++s)
  {
    const unsigned char c = static_cast<unsigned char>(*s);
    if (c < 0x20 || c > 0x7e)
    {
      return false;
    }
  }
  return true;
}

template <size_t N>
// Reads string field `key` from JSON into fixed-size `dst`.
// Returns FieldTypeMismatch when the value is not a string, FieldTooLong when it exceeds N-1 chars.
// When empty_means_unchanged is true, an empty string leaves `dst` unmodified (password fields).
inline ValidationResult read_str(JsonObjectConst in, const char *key, char (&dst)[N],
                                 bool empty_means_unchanged = false)
{
  JsonVariantConst v = in[key];
  if (v.isNull())
  {
    return {};
  }
  if (!v.is<const char *>())
  {
    return {Error::FieldTypeMismatch, key};
  }
  const char *s = v.as<const char *>();
  if (empty_means_unchanged && s[0] == '\0')
  {
    return {};
  }
  if (std::strlen(s) > N - 1)
  {
    return {Error::FieldTooLong, key};
  }
  copy_str(dst, s);
  return {};
}

// Reads uint32 field `key` from JSON into `dst`.
// Returns FieldTypeMismatch when the value is not a non-negative integer.
inline ValidationResult read_u32(JsonObjectConst in, const char *key, uint32_t &dst)
{
  JsonVariantConst v = in[key];
  if (v.isNull())
  {
    return {};
  }
  // is<uint32_t>() odrzuca liczby ujemne, ułamkowe i spoza zakresu
  if (!v.is<uint32_t>())
  {
    return {Error::FieldTypeMismatch, key};
  }
  dst = v.as<uint32_t>();
  return {};
}

// Reads bool field `key` from JSON into `dst`.
// Returns FieldTypeMismatch when the value is not a bool.
inline ValidationResult read_bool(JsonObjectConst in, const char *key, bool &dst)
{
  JsonVariantConst v = in[key];
  if (v.isNull())
  {
    return {};
  }
  if (!v.is<bool>())
  {
    return {Error::FieldTypeMismatch, key};
  }
  dst = v.as<bool>();
  return {};
}

// Reads the MQTT topic prefix field `key` (mqtt_prefix, gate_alarm_*_prefix; 64 characters) into `dst`: a text with
// a NUL inside gives `invalid`, one trailing '/' is collapsed, over 64 characters after that is FieldTooLong; the
// group's check judges the rest (mqtt_text prefix_valid).  Defined in settings_mqtt.cpp.
ValidationResult read_topic_prefix(JsonObjectConst in, const char *key, char (&dst)[kMqttPrefixMax + 1],
                                   Error invalid);

} // namespace settings::detail

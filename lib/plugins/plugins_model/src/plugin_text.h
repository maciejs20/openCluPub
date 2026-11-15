#pragma once

// Text helpers shared by the plugin configuration readers (mqtt_model, modbus_model, plugins_model bus files) and
// the MQTT plugin: a bounded copy into a char[N] and the embedded-NUL check of a JSON string.  Pure inline
// functions, no state; callable from any thread.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstring>

namespace plugins
{

// Copies `src` (nullptr = "") into `dst` of `cap` bytes (cap >= 1), always NUL-terminated.  Returns false when it
// did not fit (`dst` then holds the cut text).  memcpy instead of snprintf: callers may copy between parts of one
// work block, which the compiler cannot prove apart (-Wrestrict).
inline bool copy_text(char *dst, std::size_t cap, const char *src)
{
  const char *text = src != nullptr ? src : "";
  const std::size_t len = strnlen(text, cap);
  const std::size_t n = len < cap ? len : cap - 1;
  std::memcpy(dst, text, n);
  dst[n] = '\0';
  return len < cap;
}

// True when the JSON string `v` holds a U+0000 ("\u0000"), which a C string would silently cut off.
inline bool has_nul(JsonVariantConst v)
{
  return v.is<JsonString>() && v.as<JsonString>().size() != std::strlen(v.as<const char *>());
}

} // namespace plugins

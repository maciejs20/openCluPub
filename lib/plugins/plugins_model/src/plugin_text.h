#pragma once

// Text helpers shared by the plugin configuration readers and writers (mqtt_model, modbus_model, onewire_model,
// plugins_model files) and the MQTT plugin: a bounded copy into a char[N], the embedded-NUL check of a JSON string,
// the common file header and the serialise-when-it-fits step.  Pure inline functions, no state; callable from any
// thread.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>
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

// Clears `doc` and writes the common fields of a plugin file in their file order: type, name, schema, board.
inline void write_file_header(JsonDocument &doc, const char *type, const char *name, uint16_t schema,
                              const char *board_id)
{
  doc.clear();
  doc["type"] = type;
  doc["name"] = name;
  doc["schema"] = schema;
  doc["board"] = board_id;
}

// True when the text of `doc` and its NUL fit `cap` bytes (cap 0 never fits).
inline bool json_fits(const JsonDocument &doc, std::size_t cap)
{
  return cap != 0 && measureJson(doc) + 1 <= cap;
}

// Serialises `doc` into `out` of `cap` bytes when the text and its NUL fit; returns the text length, 0 (nothing
// written) otherwise.  Measured first so a cut text is never written.
inline std::size_t serialize_fit(const JsonDocument &doc, char *out, std::size_t cap)
{
  return json_fits(doc, cap) ? serializeJson(doc, out, cap) : 0;
}

} // namespace plugins

// Payload decoding of an MQTT input channel (mqtt_payload.h).  Pure logic, part of lib/plugins/mqtt_model.

#include "mqtt_payload.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace mqtt_model
{
namespace
{

// Longest text that can still be a number or a binary word; longer text is neither.
constexpr std::size_t kWordMax = 40;

// Allocator handed to ArduinoJson when the caller gives none.
ArduinoJson::Allocator *pick(ArduinoJson::Allocator *alloc)
{
  return alloc != nullptr ? alloc : ArduinoJson::detail::DefaultAllocator::instance();
}

// Binary value of a text: exactly "0", "1", "false" or "true".  Returns false for anything else.
bool text_binary(const char *text, std::size_t len, bool &out)
{
  if ((len == 1 && text[0] == '0') || (len == 5 && std::strncmp(text, "false", 5) == 0))
  {
    out = false;
    return true;
  }
  if ((len == 1 && text[0] == '1') || (len == 4 && std::strncmp(text, "true", 4) == 0))
  {
    out = true;
    return true;
  }
  return false;
}

// True for the white space a bare payload may end with.
bool is_space(char c)
{
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

// True when the text is a hexadecimal number after an optional sign ("0x10", "-0X1p3"), which strtod would take.
bool hex_form(const char *text, std::size_t len)
{
  const std::size_t i = len > 0 && (text[0] == '+' || text[0] == '-') ? 1 : 0;
  return len >= i + 2 && text[i] == '0' && (text[i + 1] == 'x' || text[i + 1] == 'X');
}

// Number of a text: the whole text is one finite decimal number (strtod syntax without the hexadecimal form, no
// leading space).  Returns false for anything else.
bool text_number(const char *text, std::size_t len, double &out)
{
  if (len == 0 || len > kWordMax || is_space(text[0]) || hex_form(text, len))
  {
    return false;
  }
  // strtod needs a NUL-terminated copy; the payload is not terminated.
  char buf[kWordMax + 1];
  std::memcpy(buf, text, len);
  buf[len] = '\0';
  char *end = nullptr;
  const double v = std::strtod(buf, &end);
  if (end != buf + len || !std::isfinite(v))
  {
    return false;
  }
  out = v;
  return true;
}

// Value of a JSON variant for `target`.  Strings follow the text rules; numbers and bools the JSON
// rules of the header.
DecodeError from_variant(JsonVariantConst v, Target target, Decoded &out)
{
  if (target == Target::Binary)
  {
    if (v.is<bool>())
    {
      out.binary = v.as<bool>();
      return DecodeError::Ok;
    }
    if (v.is<double>())
    {
      const double d = v.as<double>();
      if (d == 0.0 || d == 1.0)
      {
        out.binary = d == 1.0;
        return DecodeError::Ok;
      }
      return DecodeError::NotBinary;
    }
    if (v.is<const char *>())
    {
      const char *s = v.as<const char *>();
      return text_binary(s, std::strlen(s), out.binary) ? DecodeError::Ok : DecodeError::NotBinary;
    }
    return DecodeError::NotBinary;
  }
  if (v.is<bool>())
  {
    return DecodeError::NotNumber;
  }
  if (v.is<double>())
  {
    out.number = v.as<double>();
    return std::isfinite(out.number) ? DecodeError::Ok : DecodeError::NotNumber;
  }
  if (v.is<const char *>())
  {
    const char *s = v.as<const char *>();
    return text_number(s, std::strlen(s), out.number) ? DecodeError::Ok : DecodeError::NotNumber;
  }
  return DecodeError::NotNumber;
}

// Walks the dot-separated `path` from the object `root`.  Returns a null variant when a name is
// missing or a level is not an object.
JsonVariantConst walk(JsonVariantConst root, const char *path)
{
  JsonVariantConst cur = root;
  const char *p = path;
  while (*p != '\0')
  {
    const char *dot = std::strchr(p, '.');
    const std::size_t n = dot != nullptr ? static_cast<std::size_t>(dot - p) : std::strlen(p);
    if (!cur.is<JsonObjectConst>())
    {
      return JsonVariantConst();
    }
    JsonVariantConst next;
    for (JsonPairConst kv : cur.as<JsonObjectConst>())
    {
      const char *key = kv.key().c_str();
      if (std::strlen(key) == n && std::strncmp(key, p, n) == 0)
      {
        next = kv.value();
        break;
      }
    }
    if (next.isNull())
    {
      return JsonVariantConst();
    }
    cur = next;
    p += n;
    if (*p == '.')
    {
      ++p;
    }
  }
  return cur;
}

// Range check of a number.
DecodeError check_range(Range range, const Decoded &d)
{
  return d.number < range.min || d.number > range.max ? DecodeError::OutOfRange : DecodeError::Ok;
}

// A bare payload (no field path): the whole text is the value.  Trailing white space is ignored; the result is
// written to `out` only when valid.
DecodeError decode_bare(const char *data, std::size_t len, Target target, Range range, Decoded &out)
{
  Decoded d = out;
  // Command-line tools add a line end ("echo 33 | mosquitto_pub -s"); trailing white space is not part of the value.
  while (len > 0 && is_space(data[len - 1]))
  {
    --len;
  }
  if (len == 0)
  {
    return DecodeError::Empty;
  }
  // The whole payload is the value, read as text (a bare payload is never JSON-parsed, so "1abc"
  // is not taken as 1).
  if (target == Target::Binary)
  {
    if (!text_binary(data, len, d.binary))
    {
      return DecodeError::NotBinary;
    }
    out = d;
    return DecodeError::Ok;
  }
  if (!text_number(data, len, d.number))
  {
    return DecodeError::NotNumber;
  }
  const DecodeError r = check_range(range, d);
  if (r == DecodeError::Ok)
  {
    out = d;
  }
  return r;
}

} // namespace

// Length checks, then the plain or JSON form, then the range of a number.
DecodeError decode_payload(const char *data, std::size_t len, const char *field, Target target, Range range,
                           std::size_t max_len, ArduinoJson::Allocator *alloc, Decoded &out)
{
  if (data == nullptr || len == 0)
  {
    return DecodeError::Empty;
  }
  if (len > max_len)
  {
    return DecodeError::TooLong;
  }
  Decoded d = out;
  if (field == nullptr || field[0] == '\0')
  {
    return decode_bare(data, len, target, range, out);
  }
  JsonDocument doc(pick(alloc));
  if (deserializeJson(doc, data, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>())
  {
    return DecodeError::NotJson;
  }
  const JsonVariantConst v = walk(doc.as<JsonVariantConst>(), field);
  if (v.isNull())
  {
    return DecodeError::FieldMissing;
  }
  DecodeError r = from_variant(v, target, d);
  if (r == DecodeError::Ok && target == Target::Number)
  {
    r = check_range(range, d);
  }
  if (r == DecodeError::Ok)
  {
    out = d;
  }
  return r;
}

// Fixed API text per error.
const char *decode_error_name(DecodeError error)
{
  switch (error)
  {
  case DecodeError::Ok: return "ok";
  case DecodeError::Empty: return "empty";
  case DecodeError::TooLong: return "too_long";
  case DecodeError::NotJson: return "not_json";
  case DecodeError::FieldMissing: return "field_missing";
  case DecodeError::NotBinary: return "not_binary";
  case DecodeError::NotNumber: return "not_number";
  case DecodeError::OutOfRange: return "out_of_range";
  }
  return "?";
}

} // namespace mqtt_model

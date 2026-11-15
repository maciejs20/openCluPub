// Purpose: cJSON_Print layout of the CLU for CONFIG.JSON and the rewrite decision of create_config_json (see
// cjson_print.h).  Recursive over at most kCjsonMaxDepth levels; no allocation.

#include "cjson_print.h"

#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace grenton::proto
{
namespace
{

// Output cursor: appends text while it fits; `ok` turns false on the first overflow.
struct Out
{
  char *buf = nullptr;
  std::size_t cap = 0;
  std::size_t used = 0;
  bool ok = true;

  // Appends `n` bytes (keeps room for the NUL).
  void put(const char *text, std::size_t n)
  {
    if (!ok || used + n + 1 > cap)
    {
      ok = false;
      return;
    }
    std::memcpy(buf + used, text, n);
    used += n;
    buf[used] = '\0';
  }

  // Appends a NUL-terminated text.
  void put(const char *text) { put(text, std::strlen(text)); }

  // Appends `count` tabs.
  void tabs(int count)
  {
    for (int i = 0; i < count; ++i)
    {
      put("\t", 1);
    }
  }
};

// print_number of cJSON: see cjson_print.h.
void print_number(Out &out, double d)
{
  char text[64];
  const double rounded = std::floor(d);
  if (d == 0)
  {
    std::snprintf(text, sizeof text, "0");
  }
  else if (std::fabs(d - std::trunc(d)) <= DBL_EPSILON && d <= INT_MAX && d >= INT_MIN)
  {
    std::snprintf(text, sizeof text, "%d", static_cast<int>(d));
  }
  else if (std::fabs(rounded - d) <= DBL_EPSILON && std::fabs(d) < 1.0e60)
  {
    std::snprintf(text, sizeof text, "%.0f", d);
  }
  else if (std::fabs(d) < 1.0e-6 || std::fabs(d) > 1.0e9)
  {
    std::snprintf(text, sizeof text, "%e", d);
  }
  else
  {
    std::snprintf(text, sizeof text, "%f", d);
  }
  out.put(text);
}

// print_string of cJSON: quotes, the escapes \" \\ \b \f \n \r \t and \u00xx for other bytes below 32.
void print_string(Out &out, const char *text)
{
  out.put("\"", 1);
  for (const char *p = text != nullptr ? text : ""; *p != '\0'; ++p)
  {
    const auto c = static_cast<unsigned char>(*p);
    const char *escape = nullptr;
    switch (c)
    {
    case '"':
      escape = "\\\"";
      break;
    case '\\':
      escape = "\\\\";
      break;
    case '\b':
      escape = "\\b";
      break;
    case '\f':
      escape = "\\f";
      break;
    case '\n':
      escape = "\\n";
      break;
    case '\r':
      escape = "\\r";
      break;
    case '\t':
      escape = "\\t";
      break;
    default:
      break;
    }
    if (escape != nullptr)
    {
      out.put(escape);
    }
    else if (c < 32)
    {
      char code[8];
      std::snprintf(code, sizeof code, "\\u%04x", c);
      out.put(code);
    }
    else
    {
      out.put(p, 1);
    }
  }
  out.put("\"", 1);
}

void print_value(Out &out, JsonVariantConst value, int depth);

// print_object of cJSON at `depth` (the entries one tab deeper, the closing brace at `depth`).
void print_object(Out &out, JsonObjectConst object, int depth)
{
  if (object.size() == 0)
  {
    out.put("{\n", 2);
    out.tabs(depth - 1);
    out.put("}", 1);
    return;
  }
  const int inner = depth + 1;
  out.put("{\n", 2);
  std::size_t left = object.size();
  for (JsonPairConst pair : object)
  {
    out.tabs(inner);
    print_string(out, pair.key().c_str());
    out.put(":\t", 2);
    print_value(out, pair.value(), inner);
    left -= 1;
    out.put(left > 0 ? ",\n" : "\n");
  }
  out.tabs(inner - 1);
  out.put("}", 1);
}

// print_array of cJSON: the values at depth + 1 joined by ", ".
void print_array(Out &out, JsonArrayConst array, int depth)
{
  out.put("[", 1);
  bool first = true;
  for (JsonVariantConst item : array)
  {
    if (!first)
    {
      out.put(", ", 2);
    }
    first = false;
    print_value(out, item, depth + 1);
  }
  out.put("]", 1);
}

// print_value of cJSON for `value` at `depth`.
void print_value(Out &out, JsonVariantConst value, int depth)
{
  if (depth > kCjsonMaxDepth)
  {
    out.ok = false;
    return;
  }
  if (value.is<JsonObjectConst>())
  {
    print_object(out, value.as<JsonObjectConst>(), depth);
  }
  else if (value.is<JsonArrayConst>())
  {
    print_array(out, value.as<JsonArrayConst>(), depth);
  }
  else if (value.is<bool>())
  {
    out.put(value.as<bool>() ? "true" : "false");
  }
  else if (value.is<double>())
  {
    print_number(out, value.as<double>());
  }
  else if (value.is<const char *>())
  {
    print_string(out, value.as<const char *>());
  }
  else
  {
    out.put("null");
  }
}

} // namespace

// cJSON_Print of `value` into `out`.
std::size_t cjson_print(JsonVariantConst value, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return 0;
  }
  Out cursor{out, cap, 0, true};
  out[0] = '\0';
  print_value(cursor, value, 0);
  return cursor.ok ? cursor.used : 0;
}

// The memcmp rule of create_config_json over the old size.
bool config_json_needs_rewrite(const char *old_text, std::size_t old_n, const char *new_text, std::size_t new_n)
{
  if (old_n == 0 || old_text == nullptr || new_text == nullptr)
  {
    return true;
  }
  if (old_n > new_n)
  {
    // The CLU compares past the end of the new text (its NUL first): never equal to a stored text byte.
    return true;
  }
  return std::memcmp(old_text, new_text, old_n) != 0;
}

} // namespace grenton::proto

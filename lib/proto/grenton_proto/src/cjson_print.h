#pragma once

// Purpose: the text layout of cJSON_Print of the CLU (create_config_json, 5.15.24 N:142169-142213) for a:\CONFIG.JSON,
// and the rewrite decision of create_config_json (N:142181-142193).  Pure functions, any thread.
// Layout (the old cJSON print_value with fmt = 1): an object as "{\n", every entry indented with one tab more than
// the object's depth as "\"key\":\t<value>" with ",\n" between entries and "\n" after the last, then the closing
// brace indented with the object's depth; an array as "[" with the values joined by ", " and "]"; a number as "%d"
// when integral and within int, "%.0f" when integral and |d| < 1e60, "%e" when |d| < 1e-6 or > 1e9, else "%f"; text
// in quotes with the cJSON escapes; no newline after the last brace.  The empty object "{\n<tabs>}", the empty
// array "[]" and the number branches not seen in the production files are hypotheses (Z-entry of 0.2.26).

#include <ArduinoJson.h>

#include <cstddef>

namespace grenton::proto
{

// Writes `value` like cJSON_Print into `out` with a terminating NUL.  Returns the text length, 0 when it does not
// fit `cap` or nests deeper than kCjsonMaxDepth.
std::size_t cjson_print(JsonVariantConst value, char *out, std::size_t cap);

// Deepest nesting cjson_print follows (CONFIG.JSON: object, array, object).
constexpr int kCjsonMaxDepth = 4;

// create_config_json: the stored file is written again when it is empty (`old_n` 0) or its first `old_n` bytes differ
// from the new text (memcmp over the old size; an old text that is a prefix of the new one is kept, like the CLU).
bool config_json_needs_rewrite(const char *old_text, std::size_t old_n, const char *new_text, std::size_t new_n);

} // namespace grenton::proto

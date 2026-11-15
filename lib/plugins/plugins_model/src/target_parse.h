#pragma once

// Syntax check of the `target` field of a module port (binding to a plugin channel).
// Format: "<plugin>/<channel>", each part [a-z0-9-], up to 16 characters.
// An empty string is allowed (no binding).
//
// Callable from any thread (pure logic, no I/O).

#include <cstdint>

namespace plugins
{

// Maximum length of each part (plugin, channel): 16 characters.
constexpr uint8_t kTargetPartMax = 16;
// Whole target length = "plugin/channel" + '\0' = 16+1+16+1 = 34.
constexpr uint8_t kTargetMax = 33;

enum class TargetParseError : uint8_t
{
  Ok = 0,
  Empty,         // empty string: allowed, no binding
  TooLong,       // the whole string exceeds kTargetMax
  BadChar,       // a character outside [a-z0-9-/]
  NoSlash,       // no '/' separator
  PartEmpty,     // one part (plugin or channel) is empty
  PartTooLong,   // one part exceeds kTargetPartMax
};

// Result of a target parse.
struct TargetParts
{
  char plugin[kTargetPartMax + 1] = {}; // plugin instance id
  char channel[kTargetPartMax + 1] = {}; // channel id
};

// Parses a target. Returns Ok for an empty string (no binding).
// With Ok and a non-empty target fills `parts`.
TargetParseError parse_target(const char *target, TargetParts &parts);

// True when the character is allowed in a plugin or channel name.
inline bool target_char_ok(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
}

} // namespace plugins

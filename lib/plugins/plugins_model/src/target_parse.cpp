// Syntax check of the `target` field of a module port (binding to a plugin channel, see target_parse.h). Pure logic,
// tested natively.

#include "target_parse.h"

#include <cstring>

namespace plugins
{

// Splits `target` into its parts in `parts`; returns TargetParseError::None or the first syntax error found.
TargetParseError parse_target(const char *target, TargetParts &parts)
{
  if (target == nullptr || target[0] == '\0')
  {
    return TargetParseError::Empty;
  }
  const size_t len = std::strlen(target);
  if (len > kTargetMax)
  {
    return TargetParseError::TooLong;
  }

  // Szukamy separatora '/'.
  const char *slash = nullptr;
  for (size_t i = 0; i < len; ++i)
  {
    const char c = target[i];
    if (c == '/')
    {
      if (slash != nullptr)
      {
        // Drugi ukośnik – niedozwolony.
        return TargetParseError::BadChar;
      }
      slash = target + i;
    }
    else if (!target_char_ok(c))
    {
      return TargetParseError::BadChar;
    }
  }

  if (slash == nullptr)
  {
    return TargetParseError::NoSlash;
  }

  const size_t plugin_len = static_cast<size_t>(slash - target);
  const size_t channel_len = len - plugin_len - 1;

  if (plugin_len == 0 || channel_len == 0)
  {
    return TargetParseError::PartEmpty;
  }
  if (plugin_len > kTargetPartMax || channel_len > kTargetPartMax)
  {
    return TargetParseError::PartTooLong;
  }

  std::memcpy(parts.plugin, target, plugin_len);
  parts.plugin[plugin_len] = '\0';
  std::memcpy(parts.channel, slash + 1, channel_len);
  parts.channel[channel_len] = '\0';

  return TargetParseError::Ok;
}

} // namespace plugins

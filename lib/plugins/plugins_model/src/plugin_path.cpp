// Path check of the plugin file writes (see plugin_path.h).

#include "plugin_path.h"

#include <cstring>

namespace plugins
{

// Prefix, length, then the file name: no subdirectory and no "." / ".." segment, so a write never leaves the
// plugin directory.
bool plugin_path_ok(const char *path, std::size_t path_max)
{
  constexpr std::size_t kPrefixLen = sizeof kPluginDir - 1;
  if (path == nullptr || std::strncmp(path, kPluginDir, kPrefixLen) != 0 || std::strlen(path) >= path_max)
  {
    return false;
  }
  const char *name = path + kPrefixLen;
  if (name[0] == '\0' || std::strchr(name, '/') != nullptr)
  {
    return false;
  }
  return std::strcmp(name, ".") != 0 && std::strcmp(name, "..") != 0;
}

} // namespace plugins

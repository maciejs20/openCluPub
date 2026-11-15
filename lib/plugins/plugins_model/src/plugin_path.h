#pragma once

// Path check of the plugin file writes (/api/plugins/... -> the cluplug task, docs/clu-plugins.md 4.7): only a file
// directly in the plugin directory may be written or removed.  Pure function, no state; callable from any thread.

#include <cstddef>

namespace plugins
{

// Directory of the plugin files; every writable path is "<kPluginDir><name>".
inline constexpr char kPluginDir[] = "/plugins/";

// True when `path` is "/plugins/<name>" with a non-empty `name` that holds no '/' and is not "." or "..", and the
// whole path is shorter than `path_max` characters.  False for nullptr.
bool plugin_path_ok(const char *path, std::size_t path_max);

} // namespace plugins

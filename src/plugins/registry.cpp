// Registry of the connection plugin types: one function per type.  The built-in "esp32" plugin
// is the only one today.  The host (host/host.cpp) gets its plugin from here.
// docs/clu-plugins.md 4.1, 4.2

#include "plugins/registry.h"

namespace plugins
{

// Returns the single built-in ESP32 plugin.  The function-local static is initialised once,
// thread-safely, on the first call.
EspPlugin &builtin_esp32()
{
  static EspPlugin instance;
  return instance;
}

} // namespace plugins

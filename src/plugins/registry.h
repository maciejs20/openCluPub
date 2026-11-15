#pragma once

// Purpose: registry of the connection plugins (docs/clu-plugins.md 4.1, 4.2).  One accessor
// per plugin type; the host takes its plugins from here, so there is exactly one instance of
// each.  Today only the built-in "esp32" plugin exists.

#include "plugins/esp32/esp32_plugin.h"

namespace plugins
{

// Returns the single built-in ESP32 plugin (created on first use, never destroyed).
EspPlugin &builtin_esp32();

} // namespace plugins

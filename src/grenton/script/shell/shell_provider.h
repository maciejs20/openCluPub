#pragma once

// Data source of the port 24 shell (telnetshell::Provider, lib/proto/telnet_shell shell_data.h) built from the grenton
// module state and the public APIs of other modules: the CLU firmware version, the CLU serial number, the module list
// and the Lua objects of the grenton runtime (`lsmod`), the heap (ESP-IDF heap_caps), the disk (LittleFS), the network
// snapshot (net::status() and config_store::get(), never the Wi-Fi API), the Grenton file store (shell reader, copy,
// delete, rename, format), the settings of the web page (`setsn`, `set_key`), the restart through the supervisor
// (`reset`, `killme`, `update`), the emulated modules (`tfbus_ver`, `force_ask`, `reset_tfbus`), the frame debug of
// `msg_debug` and the UDP test socket of `sendto`.  Internal to src/grenton/script/shell/ (built only with Lua).
// Grenton task only.

#include "shell_data.h"

namespace grenton::internal
{

// The data source of the port 24 shell sessions (one object for the whole run).
telnetshell::Provider &shell_provider();

} // namespace grenton::internal

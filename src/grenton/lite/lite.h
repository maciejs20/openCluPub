#pragma once

// Internal header of the static engine glue of the grenton module (src/grenton/lite/, built only on a board without
// Lua: scripts/build/features.py "static_engine", requires_off lua): the one executor of lib/clu/clu_static_engine
// with the firmware hooks (files of the store, clock, memory within the script reserve, the module list, remote calls,
// the CLU settings and log) and the helpers shared by the files of this directory.  The rest of the module reaches it
// only through grenton/engine.h; nothing outside this directory includes this header.
//
// Threads: grenton task only.  Invariant: LiteState::open is true exactly after open() configured the executor; the
// executor's own blocks come and go with its loads (static_engine.h).

#include <cstddef>
#include <cstdint>

#include "static_engine.h"

#include "grenton/engine.h"
#include "grenton/internal/runtime.h"

namespace grenton::internal
{

// Client reports taken from the executor per batch; the send step takes batches until one is not full (Z-746).
constexpr std::size_t kLiteReportsPerLoop = 4;

// State of the static engine glue (one function static, internal RAM).
struct LiteState
{
  static_engine::Engine engine;
  // The executor is configured (open() ran); every engine:: function checks it.
  bool open = false;
  // Telnet log levels set by CLU:set(31/32) (TelnetLogLevel, TelnetLogLevelDev), kept across loads like the Vm's.
  std::int8_t telnet_level = 0;
  std::int8_t telnet_dev_level = 0;
  // openClu settings mirrored into the CLU object (NTPServer 22, TimeZone 23; D-23), copied by apply_settings().
  char ntp_server[100] = {};
  std::uint32_t time_zone = 0;
};

// The one state of the static engine glue.
LiteState &lite();

// The firmware hooks of the executor (platform.cpp).
static_engine::Platform lite_platform();
// The sizes of the executor from the board spec and app_config.h (platform.cpp).
static_engine::Sizes lite_sizes();
// Loads the project like Lua_Task (load.cpp): the executor's load, the tree names, the CLU address check; after a
// failure the CLU's failed start (error history, bad main.lua rule, emergency state).  Grenton task.
void load_lite_project();
// Builds the dashboard report of the executor and publishes it with its anomaly list (status.cpp).  Grenton task.
void publish_lite_report();

} // namespace grenton::internal

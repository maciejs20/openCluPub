#pragma once

// Input of the Grenton status texts of lib/ui/grenton_screen (phase, address lines, SN, Lua state) from the Grenton
// snapshot: one copy for the Grenton tab of the service UI (src/ui/service/grenton_status.cpp). The irregularity
// count comes from the firmware fault list (faults::count_areas, 1.22.0). Header-only, so it is compiled only by the
// screens whose builds carry grenton_screen (scripts/build/features.py).
//
// Threads: the caller's task; reads only the passed copy.

#include "bsp/board.h"
#include "grenton/grenton.h"
#include "status_view.h"

namespace grenton
{

// Fills the grenton_screen input from the snapshot `g` and `secret_key` (the Secret Key setting shown in the factory
// phase; nullptr when the screen does not show it).
inline grenton_screen::StatusInput screen_input(const Snapshot &g, const char *secret_key)
{
  grenton_screen::StatusInput in;
  in.running = g.running;
  in.static_engine = board::kFeatures.clu && !board::kFeatures.lua;
  in.phase = g.phase;
  in.ip = g.ip;
  in.sn = g.sn;
  in.lua = g.lua;
  in.secret_key = secret_key;
  return in;
}

} // namespace grenton

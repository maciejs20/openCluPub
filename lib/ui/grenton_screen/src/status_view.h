#pragma once

// Logic of the Grenton status screen (docs/grenton.md D-12, plan 2.3): the texts of its lines. The irregularity count
// is the number of CLU and GATE faults of the firmware fault list (faults::count_areas, 1.22.0), the same items the
// web dashboard lists for the CLU emulation; the caller passes it in. No LVGL: the ui task fills StatusInput from its
// snapshots and only sets the label texts.
//
// Pure functions; any thread.  Texts are for the user, so they are Polish.

#include <cstddef>
#include <cstdint>

namespace grenton_screen
{

// What the status screen shows, copied from the grenton status snapshot and the few other sources
// of the dashboard list.  Pointers may be nullptr (treated as an empty text).
struct StatusInput
{
  bool running = false;          // the grenton task published a status
  bool static_engine = false;    // LITE: the project line says "Projekt", there is no Lua (Z-902)
  const char *phase = nullptr;   // "off", "factory" or "project"
  const char *ip = nullptr;
  std::uint32_t sn = 0;
  const char *lua = nullptr;     // Lua state text of the snapshot
  const char *secret_key = nullptr; // Secret Key from the settings (shown only in the factory phase)
};

// Texts of the screen lines.  `secret` is empty outside the factory phase (the label is hidden).
struct StatusLines
{
  char phase[48] = {};
  char ip[32] = {};
  char sn[32] = {};
  char secret[40] = {};
  char lua[96] = {};
  char issues[96] = {};
};

// Polish name of a phase: "fabryczna", "projektu" or "wyłączona" (any other text).
const char *phase_text(const char *phase);

// True only in the factory phase: the Secret Key is the label OM needs to add this CLU (D-12).
bool shows_secret_key(const char *phase);

// Fills every line of the screen from `in`; the irregularity line shows `issues` (the CLU and GATE faults).
void format_status(const StatusInput &in, StatusLines &out, std::uint16_t issues);

// True when a new snapshot replaces the shown one.  status() returns an empty snapshot when its lock
// is busy; the grenton task never stops once it ran, so a "not running" copy after a running one is
// such a timeout and the screen keeps the previous data for this refresh.
bool accept_snapshot(bool shown_running, bool next_running);

} // namespace grenton_screen

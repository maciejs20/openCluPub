#pragma once

// Polish texts of device states for the panel screen: the wake cause, the reason of the last reset, the crash
// escalation state and the startupPortal registration state, which the firmware keeps as English API names
// (docs/api.md "device", `portalState`).  The web page maps the same names in web/js/util.js (WAKE_NAMES,
// RESET_NAMES, RESTART_NAMES) and web/js/status.js (PORTAL_STATES); the lists must stay equal.
//
// Pure logic (no Arduino or ESP-IDF), native test test/native/ui/test_status_text.  Constant data and
// caller buffers only, so any task may call it.

#include <cstddef>

#include "crash_escalation.h"
#include "portal_reg.h"

namespace status_text
{

// Polish name of a wake cause API name ("power-on/reset", "touch", "timer", "other"); an unknown or
// null name is returned as it is ("" for null).
const char *wake_cause(const char *name);

// Writes the Polish form of a reset reason text into `out` (`size` > 0) and returns `out`.  A known
// leading name is replaced and the rest kept ("task watchdog (ui/ui_render)" -> "watchdog zadań
// (ui/ui_render)"); "restart: <reason>" names the restart reason ("restart: user" -> "restart na
// żądanie"); anything else is copied unchanged.  The text is cut to fit `out`.
const char *reset_reason(const char *text, char *out, std::size_t size);

// Writes the Polish state of the crash escalation for the service screen into `out` (`size` > 0) and returns `out`:
// "nie" on a normal boot, otherwise "częściowy" or "ratunkowy" with ", wył.:" and the parts left out ("Grenton",
// "wtyczki", "ekran", "część WWW" / "WWW", "zapisana sieć" / "sieć poza AP", "zapisane ustawienia").  Cut to fit.
const char *safe_mode(const crash_escalation::Decision &d, char *out, std::size_t size);

// Polish word of a startupPortal registration state for the System tab ("zarejestrowany", "nie znaleziono", ...); an
// unknown value gives "?".
const char *portal_state(portal_reg::State s);

} // namespace status_text

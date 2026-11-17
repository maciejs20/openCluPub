#pragma once

// Zarządca zasilania – wykonuje decyzje polityki (lib/power/power_policy):
//  - Active    : podświetlenie włączone, UI renderuje,
//  - ScreenOff : backlight off, UI paused, ST7262 held in reset, pixel clock and CPU clock lowered
//                (app_config.h, operator decision 2026-10-12; the CPU stays at the active clock while
//                the grenton task loads scripts, set_cpu_boost); the RGB stream keeps running (IDF 5.4
//                cannot stop the panel without a DISP line); touch is still read – the first touch
//                only wakes the screen; network and web keep working, the Wi-Fi radio in modem
//                sleep (operator decision 2026-10-12).  On wake the clocks return
//                first and the backlight follows the ST7262 start-up,
//  - CPU clock : the active clock is the cpu_clock setting (80/160/240/auto, 1.11.0, every board); the screen-off
//                clock is the lower-power of the setting and app_config.h; a setting change applies at once from
//                the app loop (tick), no restart,
//  - DeepSleep : Wi-Fi wyłączone, LCD w resecie, układ śpi; budzi dotyk
//                (GT911 INT, GPIO4) albo timer; wybudzenie = pełny restart.
//
//
// Dependency exception (CLAUDE.md §4): power calls ui::set_active() (screen off / wake, deep sleep),
// ui::stop_display() (display stop before deep sleep, Z-581), net::shutdown()
// and plugins::shutdown() (before deep sleep, deep_sleep.cpp) and net::set_power_save() (Wi-Fi modem sleep while the
// screen is off: on after the CPU clock is lowered, off before it is raised).
//
// Wątki: tick() wyłącznie z pętli aplikacji; pozostałe funkcje są bezpieczne
// z dowolnego zadania (blokada wewnętrzna).
// Lock order (audit A1-06, Z-874): the settings are copied (config_store lock, heap copy, no Settings on the stack)
// before the power mutex is taken; no function takes the config_store lock while holding the power mutex.

#include <cstdint>

#include "cpu_clock_plan.h"
#include "power_policy.h"

namespace power_manager
{

// Why the chip started (read once in init()).
enum class WakeCause : uint8_t
{
  PowerOn = 0, // włączenie zasilania / reset
  Touch,
  Timer,
  Other,
};

// API text of a wake cause.
const char *wake_cause_name(WakeCause c);

// Copy of the power state for the web page.
struct Status
{
  power::State state;
  uint32_t next_transition_ms; // UINT32_MAX = brak
  uint32_t inhibit_mask;
  WakeCause wake_cause;
  bool backlight_external; // a module output owns the backlight (decision 2026-10-10)
  cpu_clock::Mode cpu_mode; // CPU clock mode in effect; outside the enum ("?") when the lock timed out
  // false: the lock timed out and state/next_transition_ms are defaults, not the real state.
  // A caller that acts on a state change must keep its last value then.
  bool read_ok;
};

// Na starcie (po config_store::init, przed ui::start): przyczyna wybudzenia
// i stan początkowy (wybudzenie timerem -> ekran pozostaje zgaszony).
void init();
// App loop step: flags, automatic transitions, delayed backlight.  App loop only.
void tick();

// Ponowne wyliczenie konfiguracji polityki – po uruchomieniu sprzętu (od
// gotowości dotyku zależy, czy wolno zasnąć automatycznie).
void refresh_config();

// Aktywność użytkownika (dotyk) – woła zadanie UI. Tanie, bez blokowania.
void note_activity();

// Manual request (web page, UI).
enum class Action : uint8_t
{
  ScreenOff,
  Wake,
  DeepSleep,
};

// Executes a manual request under the lock (busy = Inhibited).  Any task.
power::RequestResult request(Action action);
// Backlight channel of the ESP32 plugin (docs/clu-plugins.md 3.3): on = wake the screen, off = turn
// it off.  While the channel is bound to a module output it is the only control of the screen
// (set_backlight_external).  Any task (internal lock with a bounded wait).
void request_backlight(bool on);

// Decision 2026-10-10: a module output bound to the backlight channel takes the screen from the
// screen-off timer, the touch wake and the manual requests; unbinding gives it back (the screen wakes
// and the timer starts again).  Called by the cluplug task when the binding changes.  Any task.
// Returns false when the change could not be applied (lock busy); the caller tries again later.
bool set_backlight_external(bool on);

// Sets or clears inhibit bits (power::kInhibit*).  Any task.  The change is kept in a request that the
// app loop applies, so a busy lock delays it by one tick but never drops it (Z-157); kInhibitOtaVerify
// belongs to the manager and is ignored here.
void set_inhibit(uint32_t bits, bool on);
// Grenton integration active: blocks deep sleep only (D-07).  Any task.
void set_grenton_inhibit(bool on);
// Script-load boost (operator decision 2026-10-12): while on, the CPU runs at the active clock also with
// the screen off, because the load budget cfg::kGrentonLuaLoadMaxMs was measured at that clock.  Takes
// effect at once while the screen is off; off returns to the screen-off clock.  Any task (internal lock
// with a bounded wait; a busy lock is logged and the call has no effect).
void set_cpu_boost(bool on);

// Copy of the state; read_ok false when the lock timed out.  Any task.
Status status();

} // namespace power_manager

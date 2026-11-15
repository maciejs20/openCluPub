#pragma once

// PANEL_BUTTON state of the smart_panel plugin that is SmartPanel-only: the LED (CLU lButtClass
// LED methods, docs/non-free/clu-firmware/code/objects/smartpanel.c) and the per-slot storage.  The press
// timing (counter, OnHold, release class, replay rules) is shared with DIN and lives in
// lib/modules/button_timing (Z-109); ButtonSlot holds its Channel.
//
// LED state: GREEN = LedSwitchOn, RED = RedLedSwitchOn, BLINK_OK = ShowOK,
// BLINK_ERROR = ShowError (each blink lasts 2 s at 500 ms: module behaviour from the manual, F-78 / Z-192; the CLU
// only sends the LED mode, lButtClass_Show dump 282443-282481).
// The CLU LED field (clu_led: 4 or 2) is kept as CLU state; its mode RECOVER (8) and the reconnect paths of
// lButtClass_Isr are never triggered on the panel (no TF-Bus module that reconnects, I-13).
//
// Counters are stored in per-slot flat arrays; the caller manages the storage.
// All functions are thread-safe for distinct slots; concurrent access to the
// same slot is the caller's responsibility.
//
// Called from the grenton task only.

#include <cstdint>

#include "button_timing.h"

namespace smartpanel
{

// LED state of one PANEL_BUTTON button (LED mode values of lButtClass_Show dump 282443-282481; timing F-78 / Z-192).
enum class LedState : std::uint8_t
{
  Off = 0,   // all LEDs off (LedSwitchOff)
  Green = 1, // green on (LedSwitchOn)
  Red = 2,   // red on (RedLedSwitchOn)
  BlinkOk = 3,    // ShowOK: green blinks 2 s at 500 ms; red off during blink
  BlinkError = 4, // ShowError: red blinks 2 s at 500 ms; green off during blink
};

// Values of the CLU LED field (ButtonSlot::clu_led): 4 at creation and after any code but 2, 2 after code 2.
// The CLU mode RECOVER (8) needs a module reconnect the panel never has (I-13).
constexpr std::uint8_t kCluLedIdle  = 4;
constexpr std::uint8_t kCluLedGreen = 2;

// Per-button mutable state: one block per PANEL_BUTTON, created at OBJECT:new (object_table, on demand).
// The caller (smartpanel_objects) owns the memory.
struct ButtonSlot
{
  // Press timing shared with DIN (counter, INITIALIZED; lib/modules/button_timing).
  grenton::button_timing::Channel timing;

  // LED state (lButtClass ShowOK/ShowError/LedSwitchOn/…, F-78).
  LedState led = LedState::Off;

  // CLU LED field (lButtClass +0x2c, init 4, IMG 0x9a8f8): CLU state only, the screen follows `led`.
  std::uint8_t clu_led = kCluLedIdle;

  // Remaining blink time (ms); > 0 only for BlinkOk/BlinkError.
  // Decremented each tick by kTimerStepMs; LED returns to Off when it reaches 0.
  std::uint32_t blink_remaining_ms = 0;

  // Phase within the 500 ms blink period; controls whether the LED is visually on
  // during a blink.  Range [0, kBlinkPeriodMs).
  std::uint32_t blink_phase_ms = 0;

  // Last physical key state seen (also during cleaning mode) and the state last applied as input; they differ
  // only when a touch arrived during cleaning, and the end of cleaning applies `touched` (SmartPanel module:
  // events suppressed while cleaning, all keys re-evaluated at its end).
  bool touched = false;
  bool applied = false;
};

// CLU timer step (LUATIMER_DELAY = 100 ms; dump:281874, F-70).
// The grenton task calls the tick once per step.
constexpr std::uint32_t kTimerStepMs = grenton::button_timing::kTimerStepMs;

// ShowOK / ShowError: 2 s total blink duration (module behaviour, manual F-78 / Z-192; not in the CLU).
constexpr std::uint32_t kBlinkDurationMs = 2000u;

// Blink period: LED is on for the first half, off for the second half (500 ms each; module behaviour, manual
// F-78 / Z-192, not in the CLU).
constexpr std::uint32_t kBlinkPeriodMs = 500u;

// Advances the LED blink state by one timer step.
// Returns true when the blink just ended (remaining reached 0) so the caller can
// update the snapshot even when no button event happened.
bool tick_led(ButtonSlot &slot);

// Applies a ShowOK command: starts a 2 s green blink.
// The LED starts from OFF (module behaviour, F-78 / Z-192).
void apply_show_ok(ButtonSlot &slot);

// Applies a ShowError command: starts a 2 s red blink.
void apply_show_error(ButtonSlot &slot);

// Returns true when the LED is visually lit at the current blink phase.
// Used to drive the on-screen LED indicator.
bool led_is_on(const ButtonSlot &slot);

// ---------------------------------------------------------------------------
// LED code of the CLU Show methods (build/spec-smartpanel-objects.md B2)
//
// PANEL_BUTTON methods 0, 1 and 2 are one CLU function lButtClass_Show (IMG 0x1ff04..0c): the LED code is the
// argument (uint8 of luaL_checkinteger), the method index is ignored.  OM passes the XML set= value of the chosen
// method (kFw0Obj0Methods[], F-79).  Codes the module 7.0.6 handles (proto_req18_testkeyboard):
constexpr std::uint8_t kLedCodeShowOk    = 0;  // ShowOK
constexpr std::uint8_t kLedCodeShowError = 1;  // ShowError
constexpr std::uint8_t kLedCodeGreenOn   = 2;  // LedSwitchOn
constexpr std::uint8_t kLedCodeOff       = 4;  // LedSwitchOff
constexpr std::uint8_t kLedCodeRedOn     = 16; // RedLedSwitchOn

// Screen action of a LED code.
enum class LedExecuteAction : std::uint8_t
{
  None      = 0, // code the module ignores – no change
  ShowOk    = 1,
  ShowError = 2,
  LedOn     = 3, // green solid
  RedOn     = 4, // red solid
  LedOff    = 5, // all LEDs off
};

// Maps a LED code to its action; None for every code the module ignores.
LedExecuteAction led_action_for_code(std::uint8_t code);

// CLU LED field after a Show call with `code`: kCluLedGreen for code 2, else kCluLedIdle.
std::uint8_t clu_led_after_show(std::uint8_t code);

// Applies a LedExecuteAction to a ButtonSlot; does nothing for None.
void apply_led_action(ButtonSlot &slot, LedExecuteAction action);

} // namespace smartpanel

// PANEL_BUTTON LED state machine (pure logic, no Lua, no hardware): ShowOK/ShowError blinks,
// solid LEDs and the LED code of the CLU Show methods (F-78, F-79; build/spec-smartpanel-objects.md B2).  The press
// timing is in lib/modules/button_timing, shared with DIN (Z-109).
//
// All functions are called from the grenton task only (or from native tests).

#include "smartpanel_button.h"

namespace smartpanel
{

// Advances the LED blink counter by one timer step.
// Returns true when the blink period just ended (blink_remaining_ms reached 0).
bool tick_led(ButtonSlot &slot)
{
  if (slot.blink_remaining_ms == 0)
  {
    return false;
  }
  // Advance blink phase within the period.
  slot.blink_phase_ms = (slot.blink_phase_ms + kTimerStepMs) % kBlinkPeriodMs;
  if (slot.blink_remaining_ms <= kTimerStepMs)
  {
    // Blink ended: LED returns to Off.
    slot.blink_remaining_ms = 0;
    slot.blink_phase_ms     = 0;
    slot.led = LedState::Off;
    return true;
  }
  slot.blink_remaining_ms -= kTimerStepMs;
  return false;
}

// Starts a 2 s green blink (ShowOK; module timing F-78 / Z-192).
void apply_show_ok(ButtonSlot &slot)
{
  slot.led                 = LedState::BlinkOk;
  slot.blink_remaining_ms  = kBlinkDurationMs;
  slot.blink_phase_ms      = 0;
}

// Starts a 2 s red blink (ShowError; module timing F-78 / Z-192).
void apply_show_error(ButtonSlot &slot)
{
  slot.led                 = LedState::BlinkError;
  slot.blink_remaining_ms  = kBlinkDurationMs;
  slot.blink_phase_ms      = 0;
}

// LED is visually lit when it is a solid state or in the first half of the blink period.
bool led_is_on(const ButtonSlot &slot)
{
  switch (slot.led)
  {
  case LedState::Green:
  case LedState::Red:
    return true;
  case LedState::BlinkOk:
  case LedState::BlinkError:
    // First half of each 500 ms period is "on" (module timing F-78 / Z-192).
    return slot.blink_phase_ms < kBlinkPeriodMs / 2;
  default:
    return false;
  }
}

// ---------------------------------------------------------------------------
// LED code of the CLU method lButtClass_Show (methods 0, 1 and 2, the method index is ignored) as the module
// SmartPanel 7.0.6 handles it (proto_req18_testkeyboard): 0 OK blink, 1 error blink, 2 green, 4 off, 16 red; any
// other code is acknowledged and ignored (None).
LedExecuteAction led_action_for_code(std::uint8_t code)
{
  switch (code)
  {
  case kLedCodeShowOk:
    return LedExecuteAction::ShowOk;
  case kLedCodeShowError:
    return LedExecuteAction::ShowError;
  case kLedCodeGreenOn:
    return LedExecuteAction::LedOn;
  case kLedCodeOff:
    return LedExecuteAction::LedOff;
  case kLedCodeRedOn:
    return LedExecuteAction::RedOn;
  default:
    return LedExecuteAction::None;
  }
}

// CLU LED field after lButtClass_Show with `code` (IMG 0x9a80c): 2 when the code is 2, else 4.
std::uint8_t clu_led_after_show(std::uint8_t code)
{
  return code == kLedCodeGreenOn ? kCluLedGreen : kCluLedIdle;
}

// Applies a LedExecuteAction to a ButtonSlot.  None is a no-op.
void apply_led_action(ButtonSlot &slot, LedExecuteAction action)
{
  switch (action)
  {
  case LedExecuteAction::ShowOk:
    apply_show_ok(slot);
    break;
  case LedExecuteAction::ShowError:
    apply_show_error(slot);
    break;
  case LedExecuteAction::LedOn:
    slot.led                = LedState::Green;
    slot.blink_remaining_ms = 0;
    break;
  case LedExecuteAction::RedOn:
    slot.led                = LedState::Red;
    slot.blink_remaining_ms = 0;
    break;
  case LedExecuteAction::LedOff:
    slot.led               = LedState::Off;
    slot.blink_remaining_ms = 0;
    slot.blink_phase_ms    = 0;
    break;
  default:
    break; // None: no change
  }
}

} // namespace smartpanel

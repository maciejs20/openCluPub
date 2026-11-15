#pragma once

// Button timing of the CLU, shared by the DIN class of IO_MODULE_DIN_8 (lDinClass) and the
// PANEL_BUTTON class of SMART_PANEL_FM_4 (lButtClass).  Pure logic: no Lua, no hardware.
//
// Both CLU classes run the same algorithm (dump_CLU_ZWAVE_2-19-1-3-5.13.02-2419):
//   - on_timer (DIN dump:277144, BUTT dump:282987): every LUATIMER_DELAY (100 ms) step while
//     Value > 0 the press counter grows by 100; OnHold fires when the counter has reached
//     ROUND_INT_TO(HoldDelay, 100) and the distance from it is a multiple of
//     ROUND_INT_TO(HoldInterval, 100);
//   - Isr with a state-change report (DIN dump:277014-277124, BUTT dump:282898-282986): the same
//     value as the stored one replays the missed edge, then the new value is stored and its
//     events are sent.  A DIN report reaches the Isr only through the TF-Bus gate of
//     TFBus_2_0_ActionDIN (5.15.24 N:151679, tfbus_din_gate below), which drops a report whose bit
//     equals the stored one; so the same-value branches run only after InputType 1 inverted the
//     stored bit (lDinClass_input_type N:112623) or, for PANEL_BUTTON, on the module's own repeats;
//   - SendOnChangeEvents (DIN dump:276906-276968, BUTT dump:282695-282758): OnValueChange with
//     the value as an int argument; for 1 then OnSwitchOn; for 0 then exactly one of
//     OnLongPress (counter > 2000) / OnShortPress / OnClick, counter = 0, OnSwitchOff.
// The differences between the classes are the Params below.
//
// Threads: called from the grenton task only (or from native tests).  A Channel is owned by
// the caller; the functions keep no state of their own.

#include <cstdint>

namespace grenton::button_timing
{

// CLU Lua timer step LUATIMER_DELAY (the `ADDS R0, R0, #100` in on_timer, DIN 0x996ce).
constexpr std::uint32_t kTimerStepMs = 100u;

// OnLongPress when the counter is above this value (`CMP.W R0, #2000` + BLS: DIN 0x99588,
// BUTT 0x9bd40).
constexpr std::uint32_t kLongPressAboveMs = 2000u;

// Initial HoldDelay of both classes (lDinClass_Init, lButtClass_Init dump:282598).
constexpr std::uint32_t kDefaultHoldDelayMs = 1000u;

// Events of SendOnChangeEvents and on_timer.  The values are the event indices of both XML
// interfaces (DIN kFw0Obj1Events, PANEL_BUTTON kFw0Obj0Events), which are identical.
enum class Event : std::uint8_t
{
  OnValueChange = 0,
  OnSwitchOn    = 1,
  OnSwitchOff   = 2,
  OnShortPress  = 3,
  OnLongPress   = 4,
  OnHold        = 5,
  OnClick       = 6,
};

// What differs between DIN and PANEL_BUTTON.
struct Params
{
  // OnShortPress when the counter is at least this value (otherwise OnClick).
  std::uint32_t short_press_min_ms;
  // Initial HoldInterval feature value.
  std::uint32_t default_hold_interval_ms;
  // The same value 0 replays a press only when the channel is INITIALIZED.
  bool same_zero_needs_initialized;
};

// DIN: OnShortPress for counter >= 751 (`MOVW R1, #751` + BCC, 0x9959a); HoldInterval 500
// (lDinClass_Init); same value 0 checks LDIN_FIELD_INITIALIZED (0x99688).
inline constexpr Params kDinParams{751u, 500u, true};

// PANEL_BUTTON: OnShortPress for counter > 500 (`CMP.W R0, #500` + BLS, 0x9bd52), i.e. >= 501
// in 100 ms steps; HoldInterval 100 (`MOVS R0,#100`, dump:282601); same value 0 always
// replays (no INITIALIZED check, 0x9bebc).
inline constexpr Params kPanelButtonParams{501u, 100u, false};

// Per-channel state (one DIN or one PANEL_BUTTON).
struct Channel
{
  // Press counter in ms (LDIN_FIELD_COUNTER / LBUTT_FIELD_COUNTER).  Grows only while Value > 0
  // and is cleared only by a release; a press does not clear it (as in the CLU).
  std::uint32_t counter_ms = 0;
  // LDIN_FIELD_INITIALIZED: set by the first state-change report, never by a first update.
  bool initialized = false;
};

// One event to raise.  `value` is the int argument of OnValueChange (0 or 1); other events
// ignore it.
struct Step
{
  Event event;
  std::uint8_t value;
};

// Result of a state-change report: whether to store the reported Value, and the events in
// order.  Two SendOnChangeEvents runs at most: 2 + 3 steps.
struct ReportPlan
{
  bool store = false;
  std::uint8_t count = 0;
  Step steps[5] = {};
};

// ROUND_INT_TO(value, step) of the CLU (DIN dump 0x992a4): (v + step/2) - ((v + step/2) % step)
// with signed C division, then taken as uint32 like the unsigned comparison in on_timer.
// A negative result therefore becomes a very large number (HoldDelay -200 → never reached).
// step = 0 returns 0 (not used by the CLU, which always passes 100).
std::uint32_t round_to_step(std::int64_t value, std::uint32_t step = kTimerStepMs);

// One on_timer step.  When `value_on` grows the counter by kTimerStepMs and returns true when
// OnHold fires (hold features raw, rounded here).  A HoldInterval rounding to 0 fires only at
// the first hit (UDIV by 0 gives 0 on the CLU's Cortex-M, so the remainder is the dividend).
// Returns false and changes nothing when `value_on` is false.
bool tick(Channel &channel, bool value_on, std::int64_t hold_delay_ms, std::int64_t hold_interval_ms);

// Release classification of SendOnChangeEvents: OnLongPress / OnShortPress / OnClick from the
// counter, then clears the counter.
Event classify_release(Channel &channel, const Params &params);

// TF-Bus 2.0 DIN gate of TFBus_2_0_ActionDIN (5.15.24 N:151679): `last_masked` is the item's stored masked bit
// (item+0x18, 0 after every Lua load), `idx` the DIN number, `bit` the reported module level.  The masked bit is
// `bit ? 1 << idx : 0` (ARM LSL: a shift of 32 or more gives 0).  Returns true when it differs from `last_masked`
// (the report goes to lDinClass_Isr as D_EV_STATE_CHANGE); the masked bit is stored in both cases.
bool tfbus_din_gate(std::uint32_t &last_masked, std::uint8_t idx, bool bit);

// InputType set to 1 (lDinClass_input_type N:112623): item+0x18 = ~item+0x18 & 1.  For a DIN with idx > 0 this
// stores 1, not its own masked bit (a CLU quirk, reproduced).
void tfbus_input_type_inverts(std::uint32_t &last_masked);

// Level lDinClass_Isr works with (objects-io-automation.c:556): the reported bit for InputType 0, the inverted
// bit for any other value (hypothesis: only 0 is normal, the reconstruction tests `== NO`).
bool din_value_now(std::int64_t input_type, bool raw);

// Isr with a state-change report: `stored` is the current Value, `reported` the new one.
//   - different value: events of `reported`;
//   - same value 1: events of 0 (missed release), then of 1;
//   - same value 0: nothing when params.same_zero_needs_initialized and the channel is not
//     initialized (store = false); otherwise events of 1 then of 0 (press of length 0).
// When store is true the channel becomes initialized and the caller writes `reported` to
// Value before raising the events, so every handler of one report reads the final Value.
ReportPlan plan_state_change(Channel &channel, const Params &params, bool stored, bool reported);

} // namespace grenton::button_timing

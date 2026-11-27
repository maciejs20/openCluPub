// Purpose: CLU behaviour of the IO_MODULE_DIN_8 DOUT and DIN objects (see io8.h), part of module_logic.
//
// DOUT: a Value write and execute(method, time) drive the output: the module switches at once (the output callback
//       gets the new level), and the CLU object learns it from the module report: Value, OnValueChange and
//       OnSwitchOn/OnSwitchOff follow on the next 100 ms tick when the reported value differs from Value
//       (_lDoutClass_accept_new_value returns early for TF-Bus 2.0, dump 277369-277437; lDoutClass_Isr
//       D_EV_STATE_CHANGE, US:5136-5149; operator P-6 2026-10-13: next tick).  SwitchOn(t) with t > 0 switches on
//       now and OFF after t, also when the output was on before (the CLU sets the base value CLROUT and
//       lDoutClass_setBaseValue sends it from its timer, lDoutClass_SwitchOn dump 277715-277782; Z-51, operator
//       2026-10-12); the return is an MQX one-shot timer in ms (lBaseClass_restoreBaseValueAfter,
//       _timer_start_oneshot_after dump 277606-277616 and 364119-364164; SysTick and kernel tick 1 ms, dump
//       4576-4608; Z-828), so it runs in poll_outputs() with ms resolution.  Switch(t)
//       and SwitchOff(t) with t > 0 are module work: the CLU sends TFB_REQ_BLINK with the module time
//       (t / 10) & 0xFFFFFF (5.15.24 N:112853-112950); the module applies the mode now and toggles once at
//       now + time * 10 ms (`dout_blink` 0x3032, `dout_poll` 0x3148), so Switch returns to the state before the call
//       and SwitchOff switches the output on (Z-501).  Module time 0 (t 1-9 ms) is permanent.  The module deadline
//       runs in poll_outputs() with ms resolution.  t = 0 is permanent.  A new call or a Value write cancels the
//       pending return, as _lDout_cancel_timer (and a new SET_OUT/BLINK in the module) does.  Each DOUT has at most
//       one pending return (no shared pool, F-76).  Hidden features (lDoutClass_Properties dump 0x206d8,
//       objects-io-automation.c:606-640, 771-800): 3 VoltageType, 4 VoltageValue, 5 Power, 7 Overload,
//       8 Frequency; IO_MODULE_DIN_8 sends no power record, so Power stays 0.
//
// DIN: apply_din_input() is TFBus_2_0_ActionDIN (5.15.24 N:151679): the gate drops a level equal to the stored masked
//      bit (reset at every project load), then lDinClass_Isr with the state-change report; the decisions (replay of a
//      missed edge, INITIALIZED, release class, OnHold) come from lib/modules/button_timing with kDinParams (Z-20,
//      Z-26, Z-109).  Inertion (feature 1): the CLU stores (uint32)v and sends (uint8)(v / 10) to the module
//      (lib/modules/din_module_filter).  InputType (hidden feature 7, lDinClass_input_type N:112623): 1 inverts the
//      stored masked bit, any value other than 0 inverts the reported level.
//
// Grenton task only.

#include "io8.h"

#include "button_timing.h"
#include "clu_number.h"
#include "din_module_filter.h"
#include "slot_cap.h"

#include <climits>
#include <cstdlib>
#include <cstring>

#include "ms_clock.h"

namespace module_logic::io8
{
namespace
{

// VoltageType values AC 0, DC 1; anything else becomes SIGNAL 2 (lDoutClass_SetVoltageType).
constexpr std::int64_t kVoltageSignal = 2;
// Power and Overload are kept in tenths in the CLU (`overload = v * 10`, get `/ 10`).
constexpr float kDoutTenths = 10.0f;
// BLINK request: module time = (t / 10) & 0xFFFFFF in units of 10 ms (lDoutClass_Switch/SwitchOff).
constexpr std::uint32_t kBlinkUnitMs = 10u;
constexpr std::uint32_t kBlinkTimeMask = 0x00FFFFFFu;

// Pending return of one DOUT (Switch/SwitchOn/SwitchOff with a time, Z-51, Z-501), the module output level and the
// module report waiting for the next tick.  All zero = nothing pending.
struct DoutTimer
{
  // SwitchOn: CLU one-shot timer in ms, valid while `clu_armed`: ms still to run and the host time they were
  // counted at (a countdown, so every uint32_t time works, also near 2^32).
  std::uint32_t clu_left_ms;
  std::uint32_t clu_last_ms;
  bool clu_armed;
  // Switch/SwitchOff: module deadline (host ms clock), valid while `module_armed`.
  std::uint32_t due_ms;
  // Value to set when the time runs out.
  std::uint8_t restore;
  bool module_armed;
  // Module report for the next tick: 1 + the level the module switched to, 0 when none waits.
  std::uint8_t report;
};

// Timing state of one DIN slot.
struct DinState
{
  // Press counter and INITIALIZED of lDinClass (lib/modules/button_timing).
  grenton::button_timing::Channel channel;
  // Masked module bit stored by TFBus_2_0_ActionDIN (item+0x18); 0 after every project load.
  std::uint32_t last_masked;
  // The slot holds a DIN object of the current project (set by din_construct).
  bool is_din;
  // Module level of the last input (before the gate and InputType); 0 after every project load.  A module reset
  // reports it again after its first reply of 0.
  bool level;
};

// Entries of the per-slot arrays: the board's object slot limit (set_slot_count), at most kVmSlotCap.
int s_slot_count = grenton::runtime::kVmSlotCap;
// Per-slot DOUT returns and DIN timing state, allocated once by allocate().  Grenton task only.
DoutTimer *s_dout_timers = nullptr;
DinState *s_din_states = nullptr;
// True once allocate() asked for the arrays (alloc_failed reads it).
bool s_arrays_requested = false;
// Allocator and one-shot warning injected by the firmware (nullptr in native tests).
void *(*s_alloc)(std::size_t bytes, const char *name) = nullptr;
void (*s_alloc_warn)(const char *msg) = nullptr;
// Output and Inertion hooks injected by the firmware (the port bridge and the module input filter).
void (*s_output_cb)(std::uint32_t sn, std::uint8_t number, std::int32_t level) = nullptr;
void (*s_inertia_cb)(std::uint32_t sn, std::uint8_t number, std::uint8_t byte) = nullptr;
void (*s_inertia_reset_cb)() = nullptr;

// Allocates `bytes` zeroed bytes via the injected allocator or std::calloc; nullptr on failure.  The size is placed
// explicitly so it never depends on the SDK threshold of plain calloc (Z-108).
void *alloc_zeroed(std::size_t bytes, const char *name)
{
  if (s_alloc == nullptr)
  {
    return std::calloc(1, bytes);
  }
  void *p = s_alloc(bytes, name);
  if (p != nullptr)
  {
    std::memset(p, 0, bytes);
  }
  return p;
}

// DOUT timer of `slot`, or nullptr when the slot is out of range or the array is missing.
DoutTimer *dout_timer(int slot)
{
  if (s_dout_timers == nullptr || slot < 0 || slot >= s_slot_count)
  {
    return nullptr;
  }
  return &s_dout_timers[slot];
}

// DIN state of `slot`, or nullptr when the slot is out of range or the array is missing.
DinState *din_state(int slot)
{
  if (s_din_states == nullptr || slot < 0 || slot >= s_slot_count)
  {
    return nullptr;
  }
  return &s_din_states[slot];
}

// Cancels the pending return of `slot` (_lDout_cancel_timer of the CLU, a new request in the module).
void cancel_dout_timer(int slot)
{
  DoutTimer *timer = dout_timer(slot);
  if (timer != nullptr)
  {
    timer->clu_armed = false;
    timer->module_armed = false;
  }
}

// The module switches output `slot` to `value` (SETOUT / CLROUT / BLINK): the level goes to the output callback on
// every write, also an equal one (the CLU sends SETOUT / CLROUT on every set, lDoutClass_Value), and the module
// report waits for the next tick.  An output without a module SN is not reported to the bridge.
void drive_dout(FeatureHost &host, int slot, int value)
{
  DoutTimer *timer = dout_timer(slot);
  if (timer == nullptr)
  {
    return;
  }
  const auto level = static_cast<std::uint8_t>(value != 0 ? 1 : 0);
  timer->report = static_cast<std::uint8_t>(level + 1);
  const std::uint32_t sn = host.module_sn(slot);
  if (s_output_cb != nullptr && sn != 0)
  {
    s_output_cb(sn, host.element_number(slot), static_cast<std::int32_t>(level));
  }
}

// lDoutClass_Isr with D_EV_STATE_CHANGE: a reported value that differs from Value raises OnValueChange (the value as
// its int argument, F-72), then OnSwitchOn or OnSwitchOff, and becomes Value; an equal one changes nothing.
void apply_dout_report(FeatureHost &host, int slot, int value)
{
  std::int64_t current = 0;
  if (!host.read_int(slot, kValue, current))
  {
    current = 0;
  }
  if (current == value)
  {
    return;
  }
  host.raise_int(slot, kDoutOnValueChange, value);
  host.raise(slot, value != 0 ? kDoutOnSwitchOn : kDoutOnSwitchOff);
  host.write_int(slot, kValue, value);
}

// Raises one planned DIN event; OnValueChange carries the value as its int argument
// (lua_cmd_system_event_with_args with EVENT_ARGS_INT, dump 0x99566).
void raise_din_step(FeatureHost &host, int slot, const grenton::button_timing::Step &step)
{
  const int event = static_cast<int>(step.event);
  if (step.event == grenton::button_timing::Event::OnValueChange)
  {
    host.raise_int(slot, event, step.value);
    return;
  }
  host.raise(slot, event);
}

// One on_timer step of one DIN (dump:277144): the counter grows while Value > 0 and OnHold fires by the
// HoldDelay/HoldInterval rule of button_timing.  A DIN whose features cannot be read is skipped.
void tick_din(FeatureHost &host, int slot, DinState &din)
{
  std::int64_t value = 0;
  std::int64_t hold_delay = 0;
  std::int64_t hold_interval = 0;
  if (!host.read_int(slot, kValue, value) || !host.read_int(slot, kFeatHoldDelay, hold_delay) ||
      !host.read_int(slot, kFeatHoldInterval, hold_interval))
  {
    return;
  }
  if (grenton::button_timing::tick(din.channel, value > 0, hold_delay, hold_interval))
  {
    raise_din_step(host, slot, {grenton::button_timing::Event::OnHold, 1u});
  }
}

// One tick of one DOUT slot: the module report waiting since the last tick (P-6).  The SwitchOn return runs in
// poll_outputs() on its ms deadline; its report then waits here for the next tick.
void tick_dout(FeatureHost &host, int slot, DoutTimer &timer)
{
  if (timer.report != 0u)
  {
    const int value = timer.report - 1;
    timer.report = 0u;
    apply_dout_report(host, slot, value);
  }
}

// Steps the SwitchOn CLU countdown of `slot` to `now_ms` and drives the restore value when it ran out.
void poll_clu_return(FeatureHost &host, int slot, DoutTimer &timer, std::uint32_t now_ms)
{
  const std::uint32_t elapsed = now_ms - timer.clu_last_ms;
  timer.clu_last_ms = now_ms;
  if (elapsed >= timer.clu_left_ms)
  {
    timer.clu_armed = false;
    drive_dout(host, slot, timer.restore);
    return;
  }
  timer.clu_left_ms -= elapsed;
}

// Ms left on the module deadline (0 when due; wrap-safe signed difference, module times stay below 2^31 ms).
std::uint32_t module_left_ms(const DoutTimer &timer, std::uint32_t now_ms)
{
  const auto diff = static_cast<std::int32_t>(timer.due_ms - now_ms);
  return diff > 0 ? static_cast<std::uint32_t>(diff) : 0u;
}

// Ms left on the SwitchOn countdown at `now_ms` (0 when due).
std::uint32_t clu_left_ms(const DoutTimer &timer, std::uint32_t now_ms)
{
  const std::uint32_t elapsed = now_ms - timer.clu_last_ms;
  return timer.clu_left_ms - (elapsed < timer.clu_left_ms ? elapsed : timer.clu_left_ms);
}

// Delivers one level that passed the TF-Bus gate as the module's state-change report (lDinClass_Isr,
// D_EV_STATE_CHANGE, dump 0x99670-0x996a8): button_timing plans the events from the current Value (Z-26: same value
// 1 → release then press; same value 0 → nothing until INITIALIZED, then a press of length 0; both reachable only
// with InputType 1), Value is written and the events are raised.
void deliver_din_report(FeatureHost &host, int slot, DinState *din, bool value)
{
  std::int64_t current = 0;
  if (!host.read_int(slot, kValue, current))
  {
    current = 0;
  }
  // Without the state array (allocation failed, reported once) a fresh channel keeps the events going; only the
  // press length and INITIALIZED are lost.
  grenton::button_timing::Channel scratch;
  grenton::button_timing::Channel &channel = (din != nullptr) ? din->channel : scratch;
  const grenton::button_timing::ReportPlan plan =
      grenton::button_timing::plan_state_change(channel, grenton::button_timing::kDinParams, current > 0, value);
  if (plan.store)
  {
    host.write_int(slot, kValue, value ? 1 : 0);
  }
  for (std::uint8_t i = 0; i < plan.count; ++i)
  {
    raise_din_step(host, slot, plan.steps[i]);
  }
}

} // namespace

// --- Per-slot state and hooks ---

// Stores the allocator of the per-slot arrays.
void set_allocator(void *(*allocate)(std::size_t bytes, const char *name))
{
  s_alloc = allocate;
}

// Clamps the slot count to 1..kVmSlotCap; no effect once an array exists.
void set_slot_count(int slots)
{
  if (s_dout_timers != nullptr || s_din_states != nullptr)
  {
    return;
  }
  s_slot_count = slots < 1 ? 1 : (slots > grenton::runtime::kVmSlotCap ? grenton::runtime::kVmSlotCap : slots);
}

// Entries of the per-slot arrays.
int slot_count()
{
  return s_slot_count;
}

// Stores the allocation warning hook.
void set_alloc_warn(void (*warn)(const char *msg))
{
  s_alloc_warn = warn;
}

// Allocates the arrays that are still missing; each failure is warned once (Z-117).
void allocate()
{
  const auto n = static_cast<std::size_t>(s_slot_count);
  s_arrays_requested = true;
  if (s_dout_timers == nullptr)
  {
    s_dout_timers = static_cast<DoutTimer *>(alloc_zeroed(n * sizeof(DoutTimer), "dout_timers"));
    if (s_dout_timers == nullptr && s_alloc_warn != nullptr)
    {
      s_alloc_warn("io_din8: dout_timers alloc failed; timed switching disabled");
    }
  }
  if (s_din_states == nullptr)
  {
    s_din_states = static_cast<DinState *>(alloc_zeroed(n * sizeof(DinState), "din_states"));
    if (s_din_states == nullptr && s_alloc_warn != nullptr)
    {
      s_alloc_warn("io_din8: din_states alloc failed; timing events disabled");
    }
  }
}

// True when an array allocate() asked for is missing.
bool alloc_failed()
{
  return s_arrays_requested && (s_dout_timers == nullptr || s_din_states == nullptr);
}

// Stores the output callback.
void set_output_cb(void (*cb)(std::uint32_t sn, std::uint8_t number, std::int32_t level))
{
  s_output_cb = cb;
}

// Stores the Inertion callbacks.
void set_inertia_cb(void (*cb)(std::uint32_t sn, std::uint8_t number, std::uint8_t byte), void (*reset)())
{
  s_inertia_cb = cb;
  s_inertia_reset_cb = reset;
}

// Clears the DIN timing state (counter, INITIALIZED, stored masked bit, DIN mark) and the DOUT pending returns: they
// are keyed by slot, and a new project puts other objects (or none) under the same slots.  The Inertion transport
// forgets the bytes of the old project (the modules are reset with the CLU start).
void reset_state()
{
  if (s_inertia_reset_cb != nullptr)
  {
    s_inertia_reset_cb();
  }
  for (int i = 0; i < s_slot_count; ++i)
  {
    if (s_dout_timers != nullptr)
    {
      s_dout_timers[i] = DoutTimer{};
    }
    if (s_din_states != nullptr)
    {
      s_din_states[i] = DinState{};
    }
  }
}

// Every slot in ascending order: DOUT report and return, then the DIN step.  Slots without a pending report, return
// or DIN are skipped cheaply.
void tick(FeatureHost &host)
{
  for (int i = 0; i < s_slot_count; ++i)
  {
    if (s_dout_timers != nullptr)
    {
      tick_dout(host, i, s_dout_timers[i]);
    }
    if (s_din_states != nullptr && s_din_states[i].is_din)
    {
      tick_din(host, i, s_din_states[i]);
    }
  }
}

// --- DOUT ---

// SwitchOn (1) → OFF, the base value CLROUT of lDoutClass_SwitchOn (dump 277715-277782); Switch (0) → the
// state from before the call (module BLINK mode 2 toggles back); SwitchOff (2) → ON (BLINK mode 0: off now, one
// toggle at the deadline).
int dout_return_value(int method, int before)
{
  if (method == kMethodSwitchOn)
  {
    return 0;
  }
  return method == kMethodSwitchOff ? 1 : before;
}

// (t / 10) & 0xFFFFFF, back in ms.
std::uint32_t dout_module_time_ms(std::uint32_t t)
{
  return ((t / kBlinkUnitMs) & kBlinkTimeMask) * kBlinkUnitMs;
}

// VoltageValue (4), Power (5) and Overload (7) are float in the CLU, starting at 0.0 (lDoutClass_Init).
bool dout_number_feature(int feature)
{
  return feature == kFeatVoltageValue || feature == kFeatPower || feature == kFeatOverload;
}

// lDoutClass_Value: the output is on for a value above 0 only (`0 < value`, useful-asm.txt 0x998c8-0x998d4): -1
// switches it off, 0.5 on.
void dout_write_value(FeatureHost &host, int slot, double requested)
{
  if (slot < 0)
  {
    return;
  }
  cancel_dout_timer(slot);
  drive_dout(host, slot, requested > 0 ? 1 : 0);
}

// lDoutClass_Control (us:4994): cancels the pending return and switches on for a value above 0, off otherwise.
void dout_control(FeatureHost &host, int slot, float value)
{
  if (slot < 0)
  {
    return;
  }
  cancel_dout_timer(slot);
  drive_dout(host, slot, value > 0.0f ? 1 : 0);
}

// The pending return is cancelled and the new value driven; SwitchOn with a time arms the CLU timer (100 ms step),
// Switch/SwitchOff with a module time > 0 arm the module deadline (ms resolution).  Without the timer array the
// change stays permanent (the allocation failure was warned once).
void dout_execute(FeatureHost &host, int slot, int method, std::uint32_t time_ms)
{
  if (slot < 0 || method < kMethodSwitch || method > kMethodSwitchOff)
  {
    return;
  }
  cancel_dout_timer(slot);
  std::int64_t current = 0;
  host.read_int(slot, kValue, current);
  const int before = (current != 0) ? 1 : 0;
  int next = 1 - before;
  if (method == kMethodSwitchOn)
  {
    next = 1;
  }
  else if (method == kMethodSwitchOff)
  {
    next = 0;
  }
  drive_dout(host, slot, next);
  DoutTimer *timer = dout_timer(slot);
  if (time_ms == 0u || timer == nullptr)
  {
    return;
  }
  const auto restore = static_cast<std::uint8_t>(dout_return_value(method, before));
  if (method == kMethodSwitchOn)
  {
    timer->clu_left_ms = time_ms;
    timer->clu_last_ms = host.now_ms();
    timer->clu_armed = true;
    timer->restore = restore;
    return;
  }
  const std::uint32_t module_ms = dout_module_time_ms(time_ms);
  if (module_ms > 0u)
  {
    timer->due_ms = host.now_ms() + module_ms;
    timer->module_armed = true;
    timer->restore = restore;
  }
}

// lDoutClass_SetVoltageType: the low byte of the value is stored (dump 0x99ca8-0x99cbe), then a byte other than
// AC 0 / DC 1 → SIGNAL 2 (and Power 0, which IO_MODULE_DIN_8 never sets): 256 → 0, 257 → 1, 258 → 2
// (Z-844).  The module request has no visible effect.
void dout_set_voltage_type(FeatureHost &host, int slot, std::uint32_t value)
{
  const auto byte = static_cast<std::uint8_t>(value);
  const std::int64_t stored = byte <= 1u ? static_cast<std::int64_t>(byte) : kVoltageSignal;
  host.write_int(slot, kFeatVoltageType, stored);
}

// lDoutClass_SetVoltageValue: 0 takes the CLU DefaultVoltageValue (as float).
void dout_set_voltage_value(FeatureHost &host, int slot, float value)
{
  if (value == 0.0f)
  {
    value = static_cast<float>(host.clu_feature(kCluDefaultVoltageValue));
  }
  host.write_number(slot, kFeatVoltageValue, static_cast<double>(value));
}

// lDoutClass_overload: overload = (float)(v * 10); OnOverload when power (0) > overload, so a negative value raises
// it.  The cell keeps what the getter returns (overload / 10 in float).
void dout_set_overload(FeatureHost &host, int slot, double value)
{
  const auto overload = static_cast<float>(value * kDoutTenths);
  host.write_number(slot, kFeatOverload, static_cast<double>(overload / kDoutTenths));
  const float power = 0.0f;
  if (power > overload)
  {
    host.raise(slot, kDoutOnOverload);
  }
}

// Frequency (8) is the CLU VoltageFrequency truncated to an integer.
std::int64_t dout_frequency(FeatureHost &host)
{
  return static_cast<std::int64_t>(host.clu_feature(kCluVoltageFrequency));
}

// Drives the restore value of every DOUT whose SwitchOn CLU countdown or Switch/SwitchOff module deadline is due.
void poll_outputs(FeatureHost &host, std::uint32_t now_ms)
{
  if (s_dout_timers == nullptr)
  {
    return;
  }
  for (int i = 0; i < s_slot_count; ++i)
  {
    DoutTimer &timer = s_dout_timers[i];
    if (timer.clu_armed)
    {
      poll_clu_return(host, i, timer, now_ms);
    }
    if (timer.module_armed && ms_clock::reached(now_ms, timer.due_ms))
    {
      timer.module_armed = false;
      drive_dout(host, i, timer.restore);
    }
  }
}

// Smallest time to a SwitchOn countdown or module deadline; the grenton task shortens its sleep with it.
std::uint32_t outputs_left_ms(std::uint32_t now_ms)
{
  std::uint32_t left = UINT32_MAX;
  if (s_dout_timers == nullptr)
  {
    return left;
  }
  for (int i = 0; i < s_slot_count; ++i)
  {
    const DoutTimer &timer = s_dout_timers[i];
    if (timer.module_armed)
    {
      const std::uint32_t slot_left = module_left_ms(timer, now_ms);
      left = slot_left < left ? slot_left : left;
    }
    if (timer.clu_armed)
    {
      const std::uint32_t slot_left = clu_left_ms(timer, now_ms);
      left = slot_left < left ? slot_left : left;
    }
  }
  return left;
}

// --- DIN ---

// lDinClass_Init (docs/grenton.md F-70): HoldDelay 1000 ms, HoldInterval 500 ms; all other features start at 0.
bool din_start_value(int feature, double &value)
{
  if (feature == kFeatHoldDelay)
  {
    value = static_cast<double>(grenton::button_timing::kDefaultHoldDelayMs);
    return true;
  }
  if (feature == kFeatHoldInterval)
  {
    value = static_cast<double>(grenton::button_timing::kDinParams.default_hold_interval_ms);
    return true;
  }
  return false;
}

// Sets the DIN mark of `slot` (no effect without the state array).
void din_construct(int slot)
{
  DinState *din = din_state(slot);
  if (din != nullptr)
  {
    din->is_din = true;
  }
}

// _lDinClass_SetInertion: stored as `(uint32)` of the number (get = integer), its byte `(uint8)(v / 10)` goes to the
// module, also for an equal value.  slot < 0 changes nothing.
void din_set_inertion(FeatureHost &host, int slot, double value)
{
  if (slot < 0)
  {
    return;
  }
  host.write_int(slot, kFeatInertion, grenton::runtime::clu_d2uiz(value));
  const std::uint32_t sn = host.module_sn(slot);
  if (s_inertia_cb != nullptr && sn != 0)
  {
    s_inertia_cb(sn, host.element_number(slot), din_module_filter::inertia_byte(value));
  }
}

// lDinClass_input_type: stored; 1 inverts the stored masked bit.  slot < 0 changes nothing.
void din_set_input_type(FeatureHost &host, int slot, std::int64_t type)
{
  if (slot < 0)
  {
    return;
  }
  host.write_int(slot, kFeatInputType, type);
  DinState *din = din_state(slot);
  if (type == 1 && din != nullptr)
  {
    grenton::button_timing::tfbus_input_type_inverts(din->last_masked);
  }
}

// Finds the DIN by (sn, number), stores the module level, passes it through the TF-Bus gate (without the state
// array: no gate) and the InputType inversion, then deliver_din_report().  The CLU has no edge counter: full cycles
// merged before the last edge are not replayed (Z-21, Z-26).
void apply_din_input(FeatureHost &host, std::uint32_t sn, std::uint8_t number, bool value)
{
  const int slot = host.find_element(kDinClass, sn, number);
  if (slot < 0)
  {
    return; // no DIN object for this (sn, number) in the current project
  }
  DinState *din = din_state(slot);
  if (din != nullptr)
  {
    din->level = value;
  }
  if (din != nullptr && !grenton::button_timing::tfbus_din_gate(din->last_masked, number, value))
  {
    return;
  }
  std::int64_t input_type = 0;
  host.read_int(slot, kFeatInputType, input_type);
  deliver_din_report(host, slot, din, grenton::button_timing::din_value_now(input_type, value));
}

// IO_MODULE_DIN_8 RESET (0x07, proto_req_reset 0x20F0; io-module-din-8.md 4.1): outputs off without timers, so every
// DOUT of the module drops its module deadline and drives 0 (its STATUS then reports the output mask 0, which the CLU
// applies to Value on the next tick); the latched DIN mask is 0 until the first STATUS reply (3.1), so every DIN gets
// level 0 and then its real level again (each through the TF-Bus gate, like two polls).
void reset_module(FeatureHost &host, std::uint32_t sn)
{
  if (sn == 0)
  {
    return;
  }
  for (std::uint8_t n = 0; n < kModuleElements; ++n)
  {
    const int out = host.find_element(kDoutClass, sn, n);
    DoutTimer *timer = dout_timer(out);
    if (timer != nullptr)
    {
      timer->module_armed = false;
      drive_dout(host, out, 0);
    }
    const int in = host.find_element(kDinClass, sn, n);
    const DinState *din = din_state(in);
    if (din != nullptr)
    {
      const bool level = din->level;
      apply_din_input(host, sn, n, false);
      apply_din_input(host, sn, n, level);
    }
  }
}

} // namespace module_logic::io8

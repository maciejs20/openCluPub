// SMART_PANEL_FM_4 plugin: PANEL_BUTTON (30), PANEL (29), PANEL_PAGE (19),
// PANELSENSTEMP (20), PANELSENSLIGHT (21) class registrations, plugin tick and reset.
//
// PANEL_BUTTON: implements the CLU lButtClass button timing and LED state
// (docs/non-free/clu-firmware/code/objects/smartpanel.c dump:282582-283000, F-78).  The timing is the
// shared lib/modules/button_timing with kPanelButtonParams (Z-109).
// Press/release are injected via apply_button_input(); tick() advances timers.
//
// PANEL_BUTTON setters and methods like CLU 5.15.24 (build/spec-smartpanel-objects.md B1-B4):
//   Mode (1)                 uint32 of luaL_checkinteger in a 32-bit field (lButtClass_Mode dump 282185-282216):
//                            -1 reads back 4294967295, 4294967298 is 2; 2 (locked) clears Value without events.
//   HoldDelay / HoldInterval (2, 3)  int32 of luaL_checknumber (d2iz), read back zero-extended as uint32 integers
//                            (dump 282249-282251, 282286-282288): -5 reads back 4294967291.
//   Label / IconA / IconB (4-6, methods 3-5)  luaL_checklstring, first 19 / 9 / 9 characters kept.
//   Methods 0, 1, 2          one CLU function lButtClass_Show: the LED code is the uint8 argument, the method index
//                            is ignored; 0 OK blink, 1 error blink, 2 green, 4 off, 16 red, other codes ignored by
//                            the module.  OM passes the XML set= value of the chosen method (F-79).
//   The CLU LED field (ButtonSlot::clu_led, 4 or 2) is kept; its RECOVER mode needs a module reconnect the panel
//   never has (I-13).
//
// PANEL (class 29): objects_panel.cpp.  apply_button_input_impl() checks is_any_panel_cleaning_active() to block
// presses during StartCleaningMode.
// PANEL_PAGE: objects_page.cpp.  PANELSENSTEMP / PANELSENSLIGHT: objects_sensors.cpp (the sensor module stage runs
// in this plugin's tick).
//
// Bistable Value toggling is module behaviour per the manual (ch. XII, F-79):
// the CLU only reads the value the module reports (lButtClass_Value, dump:282142).
// For the panel (no external TF-Bus), each physical press toggles Value.
//
// All functions run on the grenton task only.

#include "smartpanel_objects.h"

#include <climits>
#include <cstdlib>
#include <cstring>

#include "lua.hpp"

#include "class_catalog.h"
#include "object_table.h"
#include "xml_tables.h"

// Shared CLU button timing (lib/modules/button_timing/) and PANEL_BUTTON LED state (lib/smartpanel/smartpanel_button/).
#include "button_timing.h"
#include "smartpanel_button.h"

// CLU number conversions (d2iz) of the setters.
#include "clu_convert.h"

// PANEL_PAGE plugin (write validation + event raise helpers).
#include "objects_page.h"

// PANEL (class 29) plugin (execute, write, host-API).
#include "objects_panel.h"

// Sensor plugin (PANELSENSTEMP/PANELSENSLIGHT callbacks).
#include "objects_sensors.h"

namespace smartpanel
{
namespace
{

// ---------------------------------------------------------------------------
// Note: Class IDs (kClassPanelButton, kClassPanel, etc.) are declared in smartpanel_panel.h.

// ---------------------------------------------------------------------------
// PANEL_BUTTON feature indices (from XML kFw0Obj0Features):
//   0 = Value (read-only), 1 = Mode, 2 = HoldDelay, 3 = HoldInterval,
//   4 = Label (str), 5 = IconA (str), 6 = IconB (str)
constexpr int kFeatValue        = 0;
constexpr int kFeatMode         = 1;
constexpr int kFeatHoldDelay    = 2;
constexpr int kFeatHoldInterval = 3;
constexpr int kFeatLabel        = 4;
constexpr int kFeatIconA        = 5;
constexpr int kFeatIconB        = 6;

// PANEL_BUTTON event indices (XML kFw0Obj0Events): 0=OnValueChange, 1=OnSwitchOn, 2=OnSwitchOff,
// 3=OnShortPress, 4=OnLongPress, 5=OnHold, 6=OnClick.  The press events come from button_timing::Event, whose
// values are these indices.

// PANEL_BUTTON Mode values (lButtClass_Mode, dump:282168, F-78).
constexpr std::int64_t kModeMonostable = 0;
constexpr std::int64_t kModeBistable   = 1;
constexpr std::int64_t kModeLocked     = 2;

// Execute method indices (5.15.24 method table IMG 0x1ff04): 0-2 lButtClass_Show, 3 SetLabel, 4 IconA, 5 IconB.
constexpr int kExecLastShow = 2;
constexpr int kExecSetLabel = 3;
constexpr int kExecSetIconA = 4;
constexpr int kExecSetIconB = 5;

// Characters the CLU keeps of a label / icon name (strncpy 19 into 20 B, 9 into 10 B; IMG 0x9a848, 0x9a882).
constexpr std::size_t kLabelKeep = 19;
constexpr std::size_t kIconKeep = 9;

// ---------------------------------------------------------------------------
// PANEL_BUTTON state: one block per button, created by OBJECT:new (construct_button) and freed on
// script reload; the work path never allocates.
object_table::ObjectTable<ButtonSlot> s_button_slots{"panel_button",
                                                    static_cast<std::size_t>(grenton::runtime::kVmSlotCap)};

// Set when a Show method got a code the module ignores; cleared on reload.  lib/ has no log, so the flag is the
// one-time marker of that case.
bool s_led_unknown_seen = false;

// Set when a key touch was stored during cleaning mode; the first call of reevaluate_buttons_after_cleaning()
// after the end applies the stored states and clears it.  Grenton task only.
bool s_cleaning_touch_pending = false;

// ---------------------------------------------------------------------------
// Helper: return the ButtonSlot of the button at `slot`, or nullptr when the slot is out of range or
// its state was not created (no memory at OBJECT:new).
ButtonSlot *slot_state(int slot)
{
  if (slot < 0 || slot >= grenton::runtime::kVmSlotCap)
  {
    return nullptr;
  }
  return s_button_slots.find(slot);
}

// ---------------------------------------------------------------------------
// PANEL_BUTTON seed: set initial HoldDelay = 1000 ms, HoldInterval = 100 ms
// (lButtClass_Init, dump:282598-282601, F-78).
void seed_button(grenton::runtime::FeatureCell &cell, int index)
{
  if (index == kFeatHoldDelay)
  {
    cell.number = static_cast<double>(grenton::button_timing::kDefaultHoldDelayMs);
  }
  else if (index == kFeatHoldInterval)
  {
    cell.number = static_cast<double>(grenton::button_timing::kPanelButtonParams.default_hold_interval_ms);
  }
}

// ---------------------------------------------------------------------------
// PANEL_BUTTON construct: store (module_sn, button_number) from OBJECT:new args.
// Format: OBJECT:new(30, mm_<SN>, <number>, "PBUnnnn") – same layout as DIN/DOUT.
void construct_button(lua_State *state, int slot)
{
  // The button state is created with the object; without memory the button still works, only the
  // press length and LED state are lost (see apply_button_input_impl).
  s_button_slots.find_or_create(slot);
  std::uint32_t sn = 0;
  if (!grenton::runtime::module_object_sn(state, 3, sn))
  {
    return;
  }
  const std::uint8_t number = lua_isnumber(state, 4)
                                  ? static_cast<std::uint8_t>(lua_tointeger(state, 4))
                                  : 0u;
  grenton::runtime::set_slot_address(state, slot, sn);
  grenton::runtime::set_slot_number(state, slot, number);
}

// ---------------------------------------------------------------------------
// Stores argument 3 (luaL_checklstring: a Lua error for a non-string, a number becomes text) as feature `feature`
// of `slot`, keeping at most `keep` characters like the CLU strncpy, and pushes nil.  Returns 1 (results).
int store_button_text(lua_State *state, int slot, int feature, std::size_t keep)
{
  std::size_t len = 0;
  const char *txt = luaL_checklstring(state, 3, &len);
  char buf[kLabelKeep + 1] = {};
  const std::size_t n = len < keep ? len : keep;
  std::memcpy(buf, txt, n);
  grenton::runtime::write_str_feature(state, slot, feature, buf);
  lua_pushnil(state);
  return 1;
}

// Mode set (lButtClass_Mode dump 282185-282216, IMG 0x9a658): the uint32 of luaL_checkinteger is stored, the locked
// test and the getter use it (Z-845); locked (2) sets Value to 0 without any event and without touching the press
// counter (on_timer counts only while Value != 0).
void set_button_mode(lua_State *state, int slot)
{
  const std::int64_t mode = static_cast<std::uint32_t>(luaL_checkinteger(state, 3));
  grenton::runtime::write_int_feature(state, slot, kFeatMode, mode);
  if (mode == kModeLocked)
  {
    grenton::runtime::write_int_feature(state, slot, kFeatValue, 0);
  }
}

// PANEL_BUTTON obj:set(index, v): Mode, HoldDelay / HoldInterval (int32 of the number), Label / IconA / IconB
// (truncated text); each answers nil.  -1 = not handled (Value and indexes outside the table: the host answers nil).
int write_button_results(lua_State *state, int index)
{
  const int slot = grenton::runtime::self_slot(state);
  switch (index)
  {
  case kFeatMode:
    set_button_mode(state, slot);
    break;
  case kFeatHoldDelay:
  case kFeatHoldInterval:
    grenton::runtime::write_int_feature(state, slot, index, clu_d2iz(luaL_checknumber(state, 3)));
    break;
  case kFeatLabel:
    return store_button_text(state, slot, kFeatLabel, kLabelKeep);
  case kFeatIconA:
  case kFeatIconB:
    return store_button_text(state, slot, index, kIconKeep);
  default:
    return -1;
  }
  lua_pushnil(state);
  return 1;
}

// PANEL_BUTTON getter of HoldDelay / HoldInterval: the stored int32 zero-extended (dump 282249-282251,
// 282286-282288, Z-845); false for the other features (cells).  The timing keeps reading the signed value.
bool push_button(lua_State *state, int index)
{
  if (index != kFeatHoldDelay && index != kFeatHoldInterval)
  {
    return false;
  }
  std::int64_t value = 0;
  grenton::runtime::read_int_feature(state, grenton::runtime::self_slot(state), index, value);
  lua_pushinteger(state, static_cast<lua_Integer>(static_cast<std::uint32_t>(static_cast<std::int32_t>(value))));
  return true;
}

// lButtClass_Show (methods 0, 1, 2): the uint8 of luaL_checkinteger(3) is the LED code; the CLU LED field follows
// the code, the screen LED follows the module action (an ignored code changes nothing).
void show_led(lua_State *state, ButtonSlot *bs)
{
  const auto code = static_cast<std::uint8_t>(luaL_checkinteger(state, 3));
  const LedExecuteAction action = led_action_for_code(code);
  if (action == LedExecuteAction::None)
  {
    s_led_unknown_seen = true;
  }
  if (bs != nullptr)
  {
    bs->clu_led = clu_led_after_show(code);
    apply_led_action(*bs, action);
  }
}

// PANEL_BUTTON obj:execute(method, v): 0-2 Show (LED code), 3-5 SetLabel / SetIconA / SetIconB (the same code as
// set(4/5/6)); any other method answers nil.
int execute_button(lua_State *state)
{
  const int method = static_cast<int>(luaL_checkinteger(state, 2));
  const int slot   = grenton::runtime::self_slot(state);
  if (method >= 0 && method <= kExecLastShow)
  {
    show_led(state, slot_state(slot));
  }
  else if (method == kExecSetLabel)
  {
    return store_button_text(state, slot, kFeatLabel, kLabelKeep);
  }
  else if (method == kExecSetIconA || method == kExecSetIconB)
  {
    return store_button_text(state, slot, method == kExecSetIconA ? kFeatIconA : kFeatIconB, kIconKeep);
  }
  lua_pushnil(state);
  return 1;
}

// ---------------------------------------------------------------------------
// Raises one planned button event; OnValueChange carries the value as its int argument
// (lButtClass_SendOnChangeEvents, EVENT_ARGS_INT, dump:282698).
void raise_step(lua_State *state, int slot, const grenton::button_timing::Step &step)
{
  const int event = static_cast<int>(step.event);
  if (step.event == grenton::button_timing::Event::OnValueChange)
  {
    grenton::runtime::raise_event_with_int(state, slot, event, step.value);
    return;
  }
  grenton::runtime::raise_event(state, slot, event);
}

// Maximum number of PANEL_BUTTON objects per script.  16 per panel; one panel per
// controller.  The stack budget for collect_class_slots is 16×4 = 64 bytes.
constexpr int kMaxPanelButtons = 16;

// ---------------------------------------------------------------------------
// tick: advances the sensor module stage, the module page report, the PANEL_BUTTON press counters (OnHold)
// and LED blink.
// Uses collect_class_slots so only PANEL_BUTTON (class 30) slots are processed;
// slots of other classes that happen to have feature-index 0 == 1 (e.g. pressed DIN)
// are not touched.  Called once per kLuaTimerStepMs by the Vm loop.
void tick(lua_State *state)
{
  // Module sampling stage of the PANELSENSTEMP / PANELSENSLIGHT objects (100 ms like the module io_task).
  tick_sensors(state);
  // First page report of the module (PageNr 0 after OBJECT:new becomes the module's page).
  panel_module_page_reports(state);
  int slots[kMaxPanelButtons];
  const int count = grenton::runtime::collect_class_slots(state, kClassPanelButton, slots,
                                                          kMaxPanelButtons);

  for (int idx = 0; idx < count; ++idx)
  {
    const int i = slots[idx];
    if (i < 0 || i >= grenton::runtime::kVmSlotCap)
    {
      continue;
    }
    ButtonSlot *found = slot_state(i);
    if (found == nullptr)
    {
      continue;
    }
    ButtonSlot &bs = *found;

    // Advance LED blink (runs even when not pressed).
    tick_led(bs);

    // Advance press counter for pressed buttons (Value == 1).
    std::int64_t value = 0;
    if (!grenton::runtime::read_int_feature(state, i, kFeatValue, value) || value == 0)
    {
      continue;
    }
    std::int64_t hold_delay    = grenton::button_timing::kDefaultHoldDelayMs;
    std::int64_t hold_interval = grenton::button_timing::kPanelButtonParams.default_hold_interval_ms;
    grenton::runtime::read_int_feature(state, i, kFeatHoldDelay, hold_delay);
    grenton::runtime::read_int_feature(state, i, kFeatHoldInterval, hold_interval);
    // on_timer of lButtClass (dump:282987): counts only while Value > 0.
    if (grenton::button_timing::tick(bs.timing, true, hold_delay, hold_interval))
    {
      raise_step(state, i, {grenton::button_timing::Event::OnHold, 1u});
    }
  }
}

// ---------------------------------------------------------------------------
// reset_state: frees the button state on script reload, clears the ignored-code marker and frees the PANEL,
// PANEL_PAGE and sensor state of the old script.
void reset_state()
{
  // Free all button state (timing counter and INITIALIZED, led, blink).
  s_button_slots.clear();
  s_led_unknown_seen = false;
  s_cleaning_touch_pending = false;
  // Free the PANEL, PANEL_PAGE and sensor state of the old script.
  reset_panel_state();
  reset_page_state();
  reset_sensor_state();
}

// ---------------------------------------------------------------------------
// PANEL_BUTTON: apply a press or release event from the host as the module's state-change
// report (lButtClass_Isr, D_EV_STATE_CHANGE, dump:282898-282986).
// Press reports 1.  Release reports 0, or in bistable mode the toggled Value (module behaviour
// per the SmartPanel manual, ch. XII, F-79; the CLU only reads the reported value).
// The events follow button_timing: press OnValueChange(1) → OnSwitchOn; release
// OnValueChange(0) → OnClick/OnShortPress/OnLongPress → OnSwitchOff; the same value replays the
// missed edge.  Locked buttons drop the input; cleaning mode stores it for the end of cleaning.
void apply_button_input_impl(lua_State *state, int slot, bool pressed)
{
  // Cleaning mode on any PANEL slot: the module processes the touch with events suppressed and re-evaluates
  // every key at the end (docs/smartpanel-firmware/reference/behaviour.md, cleaning mode), so only the
  // physical state is kept.  is_any_panel_cleaning_active() uses the injected clock.
  ButtonSlot *bs = slot_state(slot);
  if (smartpanel::is_any_panel_cleaning_active())
  {
    if (bs != nullptr)
    {
      bs->touched = pressed;
      s_cleaning_touch_pending = true;
    }
    return;
  }
  if (bs != nullptr)
  {
    bs->touched = pressed;
    bs->applied = pressed;
  }

  // Check mode: locked buttons ignore all input; module behaviour (the module does not report presses in this mode,
  // manual ch. XII), the CLU lButtClass_Mode only stores the value.
  std::int64_t mode = kModeMonostable;
  grenton::runtime::read_int_feature(state, slot, kFeatMode, mode);
  if (mode == kModeLocked)
  {
    return;
  }

  // Without the slot array (allocation failed) the events still go out with a fresh channel,
  // so only the press length is lost (every release counts as OnClick).
  grenton::button_timing::Channel scratch;
  grenton::button_timing::Channel &channel = (bs != nullptr) ? bs->timing : scratch;
  std::int64_t current = 0;
  grenton::runtime::read_int_feature(state, slot, kFeatValue, current);
  const bool stored = current != 0;
  const bool reported = pressed || (mode == kModeBistable && !stored);
  const grenton::button_timing::ReportPlan plan = grenton::button_timing::plan_state_change(
      channel, grenton::button_timing::kPanelButtonParams, stored, reported);
  if (plan.store)
  {
    grenton::runtime::write_int_feature(state, slot, kFeatValue, reported ? 1 : 0);
  }
  for (std::uint8_t i = 0; i < plan.count; ++i)
  {
    raise_step(state, slot, plan.steps[i]);
  }
}

} // namespace

// ---------------------------------------------------------------------------
// Public API: apply a button press or release by (module_sn, button_number).
bool apply_button_input(lua_State *state, std::uint32_t module_sn, std::uint8_t button_number,
                        bool value)
{
  const int slot = grenton::runtime::find_module_element(
      state, kClassPanelButton, module_sn, button_number);
  if (slot < 0)
  {
    return false; // button not found in script
  }
  apply_button_input_impl(state, slot, value);
  return true;
}

// ---------------------------------------------------------------------------
// End of cleaning mode: applies every key whose physical state changed during cleaning as a normal input, with
// its events (module re-evaluates all keys at the end of cleaning).  Does nothing while cleaning still runs or
// when no touch was stored.  Grenton task only.
void reevaluate_buttons_after_cleaning(lua_State *state)
{
  if (state == nullptr || !s_cleaning_touch_pending || smartpanel::is_any_panel_cleaning_active())
  {
    return;
  }
  s_cleaning_touch_pending = false;
  int slots[kMaxPanelButtons];
  const int count = grenton::runtime::collect_class_slots(state, kClassPanelButton, slots, kMaxPanelButtons);
  for (int idx = 0; idx < count; ++idx)
  {
    const ButtonSlot *bs = slot_state(slots[idx]);
    if (bs != nullptr && bs->touched != bs->applied)
    {
      apply_button_input_impl(state, slots[idx], bs->touched);
    }
  }
}

// ---------------------------------------------------------------------------
// Resolves module SN from slot_number == button_nr - 1 and dispatches input.
bool dispatch_smartpanel_button_input(lua_State *state, std::uint8_t button_nr, bool value,
                                      std::uint32_t fallback_sn)
{
  if (state == nullptr || button_nr < 1 || button_nr > 16)
  {
    return false;
  }
  std::uint32_t module_sn = fallback_sn;
  int btn_slots[16];
  const int count = grenton::runtime::collect_class_slots(state, kClassPanelButton, btn_slots, 16);
  for (int i = 0; i < count; ++i)
  {
    if (grenton::runtime::slot_number(state, btn_slots[i]) == static_cast<int>(button_nr - 1))
    {
      module_sn = grenton::runtime::slot_address(state, btn_slots[i]);
      break;
    }
  }
  return apply_button_input(state, module_sn, static_cast<std::uint8_t>(button_nr - 1), value);
}

// ---------------------------------------------------------------------------
// Returns the LED state, blink-on flag, and blink phase for the PANEL_BUTTON at Vm slot.
// All outputs are read from the same ButtonSlot in one call.
bool get_button_led(int slot, LedState &led, bool &led_on, std::uint32_t &blink_phase_ms)
{
  const ButtonSlot *bs = slot_state(slot);
  if (bs == nullptr)
  {
    return false;
  }
  led            = bs->led;
  led_on         = led_is_on(*bs);
  blink_phase_ms = bs->blink_phase_ms;
  return true;
}

// ---------------------------------------------------------------------------
// register_plugin: register all five SmartPanel classes and the module descriptor.
bool register_plugin()
{
  using namespace grenton::gen::module_SMART_PANEL_FM_4_fv07_03;

  // Register each object class from the generated XML table.
  for (std::size_t i = 0; i < kObjectsCount; ++i)
  {
    grenton::runtime::ClassPlugin plugin;
    plugin.class_id      = kObjects[i].class_id;
    plugin.name          = kObjects[i].name;
    plugin.features      = kObjects[i].features;
    plugin.feature_count = kObjects[i].feature_count;

    if (kObjects[i].class_id == kClassPanelButton)
    {
      plugin.seed          = &seed_button;
      plugin.write_results = &write_button_results;
      plugin.push          = &push_button;
      plugin.execute   = &execute_button;
      plugin.construct = &construct_button;
    }
    else if (kObjects[i].class_id == kClassPanelSensTemp ||
             kObjects[i].class_id == kClassPanelSensLight)
    {
      // lSensClass callbacks (objects_sensors.cpp); Value 0.0 until the first module report (Z-110).
      configure_sensor_plugin(plugin);
    }
    else if (kObjects[i].class_id == kClassPanelPage)
    {
      // PANEL_PAGE setters, getters and methods like CLU 5.15.24 (objects_page.cpp).
      configure_page_plugin(plugin);
    }
    else if (kObjects[i].class_id == kClassPanel)
    {
      // PANEL methods, setters and getters (objects_panel.cpp).
      configure_panel_plugin(plugin);
    }

    if (!grenton::runtime::register_class(plugin))
    {
      return false;
    }
  }

  // Register the SMART_PANEL_FM_4 module descriptor.
  const grenton::runtime::ModulePlugin module{
      .name       = kModuleName,
      .type_id    = kTypeId,
      .fw_type    = kObjects[0].fw_type,
      .fw_api_ver = kObjects[0].fw_api_ver,
  };
  return grenton::runtime::register_module(module) &&
         grenton::runtime::register_tick(&tick) &&
         grenton::runtime::register_reset(&reset_state);
}

} // namespace smartpanel

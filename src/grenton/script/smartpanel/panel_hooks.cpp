// SmartPanel hooks of the grenton module (panel_hooks.h): the grenton task loop, start and status snapshot reach
// the PANEL objects, the thermostat page, the SmartPanel snapshot and the input queue only through these functions.
// Built only on a board with the SmartPanel feature.  Everything runs on the grenton task except start().

#include "grenton/script/smartpanel/panel_hooks.h"

#include "app/app_config.h"
#include "core/log.h"
#include "grenton/script/script.h"
#include "grenton/smartpanel/panel_internal.h"
#include "grenton/script/smartpanel/smartpanel_therm.h"
#include "smartpanel_ui.h"
#include "objects_page.h"
#include "objects_panel.h"
#include "objects_sensors.h"
#include "power/power_manager.h"
#include "smartpanel_objects.h"
#include "smartpanel_panel.h"
#include "task_loop.h"

namespace grenton::internal::panel_hooks
{

namespace
{
constexpr const char *kTag = "clu";

// LCD wake hook of PANEL SwitchOnDisplay: wakes our LCD through power_manager; the events follow from the LCD
// state change (Z-138).  When a module output owns the backlight the request is refused: logged once, nothing
// done.  Grenton task (called from Lua).
void panel_display_hook(bool on)
{
  static bool s_warned = false;
  const auto st = power_manager::status();
  if (st.backlight_external)
  {
    if (!s_warned)
    {
      s_warned = true;
      LOGW(kTag, "PANEL SwitchOnDisplay: backlight owned externally, ignored");
    }
    return;
  }
  s_warned = false;
  power_manager::request(on ? power_manager::Action::Wake : power_manager::Action::ScreenOff);
}

// Sets display_on of every PANEL object of `state` to `lcd_on` (raises OnDisplayOn/Off on a change).  The slots
// come from the VM: after a reload the slot table of the plugin is empty.  Grenton task.
void set_panel_displays(lua_State *state, bool lcd_on)
{
  int panel_slots[smartpanel::kMaxPanels];
  const int count =
      grenton::runtime::collect_class_slots(state, smartpanel::kClassPanel, panel_slots, smartpanel::kMaxPanels);
  for (int i = 0; i < count; ++i)
  {
    smartpanel::tick_panel_display(state, panel_slots[i], lcd_on);
  }
}

// Handler-fail hook of the Vm: a failed handler of a PANEL_BUTTON event (press, release, hold) or a failed remote
// call made by it is a failed key action (red error frame); handlers of other objects are not.  Grenton task.
void key_handler_failed(lua_State *state, int sender_slot, grenton::runtime::HandlerFail kind)
{
  if (grenton::runtime::slot_class(state, sender_slot) != smartpanel::kClassPanelButton)
  {
    return;
  }
  if (kind == grenton::runtime::HandlerFail::Remote)
  {
    note_key_remote_failed();
  }
  else
  {
    note_key_handler_error();
  }
}

// Kind of a button input event for the red-frame decision.
smartpanel_ui::PostedInput button_kind(const SmartPanelInputEvent &ev)
{
  return ev.value ? smartpanel_ui::PostedInput::Press : smartpanel_ui::PostedInput::Release;
}

// Delivers one input event to the PANEL objects of the open Lua `state`.  Grenton task.
void deliver_input(lua_State *state, const SmartPanelInputEvent &ev, std::uint32_t now, std::uint32_t module_sn)
{
  if (ev.kind == SmartPanelEventKind::Button)
  {
    // Virtual buttons Mode..Plus (101..104) are the fields of the thermostat page.
    if (ev.button_nr >= smartpanel_ui::kThermostatButtonMode && ev.button_nr <= smartpanel_ui::kThermostatButtonPlus)
    {
      handle_therm_button_input(state, ev.button_nr, ev.value, ev.big_icon, now);
    }
    else
    {
      // Z-132: Dispatches to PANEL_BUTTON using slot module SN.  A press no PANEL_BUTTON takes is a failed key.
      if (!smartpanel::dispatch_smartpanel_button_input(state, ev.button_nr, ev.value, module_sn) &&
          smartpanel_ui::key_failure_raises_frame(button_kind(ev)))
      {
        note_key_undelivered();
      }
    }
    return;
  }
  int panel_slots[smartpanel::kMaxPanels];
  const int count =
      grenton::runtime::collect_class_slots(state, smartpanel::kClassPanel, panel_slots, smartpanel::kMaxPanels);
  for (int i = 0; i < count; ++i)
  {
    if (ev.kind == SmartPanelEventKind::Gesture)
    {
      smartpanel::on_gesture(state, panel_slots[i], ev.gesture_dir);
    }
    else
    {
      smartpanel::on_touch_presence(state, panel_slots[i], now);
    }
  }
}

} // namespace

// Creates the snapshot mutex and the input queue.  grenton::start().
void start()
{
  create_snap_mutex();
  create_input_queue();
}

// Allocates the snapshot and the thermostat page state in PSRAM.  Grenton task, at start.
void init()
{
  ensure_smart_panel_snap();
  init_therm_state();
}

// Installs the PANEL / PANEL_PAGE hooks.  Grenton task, at start.
void register_hooks(std::uint32_t (*now_ms)())
{
  smartpanel::register_page_id_refused_hook(note_therm_id_set_refused);
  // Inject the monotonic clock for the PANEL cleaning mode and hint timer.
  smartpanel::register_panel_clock(now_ms);
  // Inject the hint display duration (kPanelHintDurationMs, 500 ms of the module, Z-192).
  smartpanel::register_panel_hint_duration(cfg::kPanelHintDurationMs);
  // The module XML has no "switch off" method; the hook only wakes (Z-138).
  smartpanel::register_panel_display_hook(panel_display_hook);
}

// Before a script load: an Object_X_Id set refused while om.lua runs is recorded in the fresh page state.
void on_unload()
{
  reset_therm_state();
}

// After a successful load: snapshot cost log armed, snapshot published, PANEL display state set (operator
// 2026-10-12, Z-138).  Grenton task.
void on_load(runtime::Vm &vm, bool lcd_on)
{
  vm.set_handler_fail_hook(key_handler_failed);
  log_next_smart_panel_snap_cost();
  update_smart_panel_snap(vm);
  set_panel_displays(vm.state(), lcd_on);
}

// No SmartPanel objects in the emergency script: the snapshot is reset.  Grenton task.
void on_load_failed(runtime::Vm &vm)
{
  vm.set_handler_fail_hook(key_handler_failed);
  update_smart_panel_snap(vm);
}

// PANEL timers, then the LCD mirror while Lua is open.  Grenton task, before Lua advances.
void tick(lua_State *state, std::uint32_t now, bool lcd_on)
{
  // Tick the PANEL hint timer to clear the overlay when it expires (Z-116).
  smartpanel::tick_all_panel_hints(now);
  // Tick the FreeDraw timeout (2000 ms) for PANEL slots (manual 5.8).
  smartpanel::tick_all_panel_freedraw_timeouts(now);
  // Must run before update_smart_panel_snap so the snapshot sees the cleared flag.
  smartpanel::tick_cleaning_mode(now);
  if (state != nullptr)
  {
    // Keys touched during a cleaning that has just ended get their input and events now.
    smartpanel::reevaluate_buttons_after_cleaning(state);
    // Raises OnDisplayOn/Off only on a change (Z-138).
    smartpanel::tick_all_panel_displays(state, lcd_on);
  }
}

// Thermostat page step and the snapshot every cfg::kSmartPanelSnapPeriodMs.  Grenton task, VM open.
void after_lua(runtime::Vm &vm, std::uint32_t now, bool lcd_on)
{
  // SmartPanel thermostat page: no polling while the screen is off (A-37).
  step_therm_page(vm.state(), now, lcd_on);
  static std::uint32_t s_last_snap_update_ms = 0;
  if (now - s_last_snap_update_ms >= cfg::kSmartPanelSnapPeriodMs)
  {
    s_last_snap_update_ms = now;
    update_smart_panel_snap(vm);
  }
}

// Drains the input queue; events without an open VM are dropped, a dropped button press is a failed key.  Grenton
// task.
void drain_input(lua_State *state, std::uint32_t now, std::uint32_t module_sn)
{
  SmartPanelInputEvent ev;
  while (take_smartpanel_input(ev))
  {
    if (state != nullptr)
    {
      deliver_input(state, ev, now, module_sn);
    }
    else if (ev.kind == SmartPanelEventKind::Button && smartpanel_ui::key_failure_raises_frame(button_kind(ev)))
    {
      note_key_undelivered();
    }
  }
}

// Thermostat page reply of a finished deferred call.  Grenton task.
bool handle_reply(std::uint32_t job, const char *req_text, runtime::ReqKind kind)
{
  return handle_therm_query_reply(job, req_text, kind);
}

// A controller has at most one SMART_PANEL_FM_4 (devices validation), so the first slot of the sensor class is
// its sensor.  Grenton task.
void apply_sensor(lua_State *state, bool temperature, double value)
{
  const int cls = temperature ? smartpanel::kClassSensTemp : smartpanel::kClassSensLight;
  int slot = 0;
  if (grenton::runtime::collect_class_slots(state, cls, &slot, 1) == 1)
  {
    smartpanel::set_sensor_value(state, slot, cls, value);
  }
}

// Both classes get their seed; a class without a held value goes back to the filler.  Grenton task.
void seed_sensors(bool has_temp, double temp, bool has_light, double light)
{
  smartpanel::seed_sensor_input(smartpanel::kClassSensTemp, has_temp, temp);
  smartpanel::seed_sensor_input(smartpanel::kClassSensLight, has_light, light);
}

// Logs once per episode when a PANEL FreeDraw command list fills up (Z-146); the dashboard shows the same flag.
void log_freedraw_overflow()
{
  static bool s_seen = false;
  if (task_loop::should_log_flag_rise(s_seen, smartpanel::is_any_panel_freedraw_overflow()))
  {
    LOGW(kTag, "FreeDraw list full (%d commands): further drawing dropped", smartpanel::kDrawCmdCapacity);
  }
}

// SmartPanel fields of the status snapshot.  Grenton task.
void build_snapshot(Snapshot &next)
{
  next.freedraw_overflow = smartpanel::is_any_panel_freedraw_overflow();
  next.smartpanel_input_dropped = input_dropped();
  next.smartpanel_key_undelivered = key_undelivered();
  next.smartpanel_key_handler_errors = key_handler_errors();
  next.smartpanel_key_remote_failed = key_remote_failed();
  next.smartpanel_therm_ids_refused = therm_ids_refused();
  next.smartpanel_therm_req_dropped = therm_requests_dropped();
}

} // namespace grenton::internal::panel_hooks

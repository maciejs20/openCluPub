// SmartPanel snapshot: PSRAM allocation, mutex creation and snapshot update.
// ensure_smart_panel_snap() is called once at grenton task startup (before scripts load).
// update_smart_panel_snap() builds a new snapshot in the PSRAM staging buffer, compares
// it against the currently held snapshot and only overwrites + increments
// smart_panel_snap_seq when the visible content has changed (snap_should_publish).
// LED state comes from the smart_panel plugin via get_button_led() (grenton task only).
// PANEL (class 29) state (display on/off, draw list, beep flag, cleaning mode, etc.)
// comes from the PANEL per-slot struct via get_panel_slot() (grenton task only).
// Only the grenton task may call these functions (reads the Lua Vm directly).

#include "grenton/script/script.h"

#include <cstring>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"

// Plugin-side LED and PANEL slot accessor (lib/smartpanel/smartpanel_objects/src/).
#include "smartpanel_objects.h"
#include "objects_page.h"
#include "objects_panel.h"

// snap_should_publish (lib/smartpanel/smartpanel_snap/).
#include "smartpanel_snap.h"

#include "grenton/smartpanel/panel_internal.h"
#include "grenton/script/smartpanel/smartpanel_therm.h"

namespace grenton::internal
{

namespace
{
constexpr const char *kTag = "clu";

// Flag to log update_smart_panel_snap cost once per script load (Z-131, Z-136).
bool s_snap_cost_logged = false;

// Held snapshot in PSRAM: allocated once in ensure_smart_panel_snap() and published with a release store; the ui
// task reads the pointer with an acquire load, then copies under s_snap_mu (load/store only: SRAM not needed).
std::atomic<smartpanel::SmartPanelSnap *> s_snap{nullptr};
// Staging buffer in PSRAM (grenton task only, no lock needed): update_smart_panel_snap() builds the new snapshot
// here, then compares with s_snap under the mutex; the held copy is overwritten only when they differ.
smartpanel::SmartPanelSnap *s_snap_stage = nullptr;
SemaphoreHandle_t s_snap_mu = nullptr;
StaticSemaphore_t s_snap_mu_buf{};
// Incremented by the grenton task only when the visible snapshot content changes (SRAM atomic).
std::atomic<std::uint32_t> s_snap_seq{0};

// Snapshot capacities: buttons and pages of one SmartPanel.
constexpr int kMaxButtons = smartpanel::kSmartPanelMaxButtons;
constexpr int kMaxPages   = smartpanel::kSmartPanelMaxPages;

// Fills one PanelButtonSnap from the live Vm feature cells and the plugin LED state.
// LED state is read from the smart_panel plugin via get_button_led() which accesses
// the per-slot ButtonSlot array allocated by the plugin.
// button_nr is set to the 1-based button number, i.e., slot_number + 1 (Z-118).
void fill_button_snap(lua_State *state, int slot, smartpanel::PanelButtonSnap &out)
{
  out = {};
  std::int64_t iv = 0;
  if (grenton::runtime::read_int_feature(state, slot, smartpanel::kBtnFeatValue, iv))
  {
    out.value = static_cast<std::uint8_t>(iv & 0xff);
  }
  if (grenton::runtime::read_int_feature(state, slot, smartpanel::kBtnFeatMode, iv))
  {
    out.mode = static_cast<std::uint8_t>(iv & 0xff);
  }
  grenton::runtime::read_str_feature(state, slot, smartpanel::kBtnFeatLabel, out.label,  sizeof out.label);
  grenton::runtime::read_str_feature(state, slot, smartpanel::kBtnFeatIconA, out.icon_a, sizeof out.icon_a);
  grenton::runtime::read_str_feature(state, slot, smartpanel::kBtnFeatIconB, out.icon_b, sizeof out.icon_b);
  // Button number: third OBJECT:new(30, sn, nr) argument + 1, 1-based (Z-118).
  out.button_nr = grenton::runtime::slot_number(state, slot) + 1;
  // LED state and blink phase from the plugin's per-slot array.
  // PanelLed and LedState have identical numeric values (both come from F-78).
  smartpanel::LedState ls = smartpanel::LedState::Off;
  bool lon = false;
  std::uint32_t blink_phase = 0;
  if (smartpanel::get_button_led(slot, ls, lon, blink_phase))
  {
    out.led           = static_cast<smartpanel::PanelLed>(ls);
    out.led_on        = lon;
    out.blink_phase_ms = blink_phase;
  }
}

// Fills one PanelPageSnap from the live Vm feature cells for `slot`.
void fill_page_snap(lua_State *state, int slot, smartpanel::PanelPageSnap &out)
{
  out = {};
  std::int64_t iv = 0;
  if (grenton::runtime::read_int_feature(state, slot, smartpanel::kPageFeatPageType, iv))
  {
    out.page_type = static_cast<std::uint8_t>(iv & 0xff);
  }
  grenton::runtime::read_str_feature(state, slot, smartpanel::kPageFeatPageName, out.page_name, sizeof out.page_name);
  for (int x = 0; x < 4; ++x)
  {
    // Object_X_Id as the module received it (text on a thermostat page, else the button number).
    smartpanel::page_object_id_text(state, slot, x, out.object_id[x], sizeof out.object_id[x]);
    grenton::runtime::read_str_feature(state, slot, smartpanel::kPageFeatObjectName[x],
                                       out.object_name[x], sizeof out.object_name[x]);
    grenton::runtime::read_str_feature(state, slot, smartpanel::kPageFeatObjectIcon[x],
                                       out.object_icon[x], sizeof out.object_icon[x]);
  }
}

// Fills PanelSnap from the live Vm feature cells and the PANEL per-slot runtime state.
// The PANEL per-slot state (display_on, display_mode, draw_list, beep_flag, cleaning_end_ms)
// is read from the PanelSlot allocated by panel.cpp, accessed via get_panel_slot().
// Gesture icon names are read from the Vm feature cells (features 4–7).
// Called from update_smart_panel_snap() for the first (and only) PANEL slot found.
void fill_panel_snap(lua_State *state, int slot, smartpanel::PanelSnap &out)
{
  // The staging buffer keeps the draw list and its generation: the list is copied below only when the
  // slot's generation differs from the kept one.
  smartpanel::panel_snap_reset_keep_draw(out);
  std::int64_t iv = 0;
  if (grenton::runtime::read_int_feature(state, slot, smartpanel::kPanelFeatPageNr, iv))
  {
    out.page_nr = static_cast<std::uint8_t>(iv & 0xff);
  }
  // The LEDs follow the module's value (its default 1 until the CLU sends one), not the CLU feature cell.
  out.buttons_led_mode = smartpanel::panel_module_led_mode(slot);
  if (grenton::runtime::read_int_feature(state, slot, smartpanel::kPanelFeatPageControlMode, iv))
  {
    out.page_ctrl_mode = static_cast<std::uint8_t>(iv & 0xff);
  }
  // Gesture icon names from feature cells (feature indices 4–7).
  grenton::runtime::read_str_feature(state, slot, smartpanel::kPanelFeatGestureIconUp,
                                     out.gesture_icon[0], sizeof out.gesture_icon[0]);
  grenton::runtime::read_str_feature(state, slot, smartpanel::kPanelFeatGestureIconDown,
                                     out.gesture_icon[1], sizeof out.gesture_icon[1]);
  grenton::runtime::read_str_feature(state, slot, smartpanel::kPanelFeatGestureIconLeft,
                                     out.gesture_icon[2], sizeof out.gesture_icon[2]);
  grenton::runtime::read_str_feature(state, slot, smartpanel::kPanelFeatGestureIconRight,
                                     out.gesture_icon[3], sizeof out.gesture_icon[3]);
  // GestureSens feature (16): 1=Low, 2=Mid, 3=High; default 2 per XML.
  if (grenton::runtime::read_int_feature(state, slot, smartpanel::kPanelFeatGestureSens, iv))
  {
    out.gesture_sens = static_cast<std::uint8_t>(iv & 0xff);
  }
  // Runtime state from the PANEL per-slot struct (display on/off, draw list, etc.).
  const smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(slot);
  if (ps != nullptr)
  {
    out.display_on       = ps->display_on;
    out.display_mode     = ps->display_mode;
    out.beep_counter     = ps->beep_counter;
    out.beep_duration_ms = ps->beep_duration_ms;
    // cleaning_mode is active when cleaning_end_ms != 0 (tick_cleaning_mode() clears it
    // when the deadline passes; snapshot reflects the current state).
    out.cleaning_mode     = (ps->cleaning_end_ms != 0u);
    out.freedraw_overflow = ps->freedraw_overflow;
    out.freedraw_window_open   = ps->freedraw_timeout_armed;
    out.freedraw_window_end_ms = ps->freedraw_timeout_end_ms;
    // Copy shown_list only when freedraw_gen changed: the list is ~20 KB of PSRAM.
    if (ps->freedraw_gen != out.freedraw_gen)
    {
      if (ps->shown_list != nullptr)
      {
        draw_list_copy(out.draw_list, *ps->shown_list);
      }
      else
      {
        draw_list_clear(out.draw_list);
      }
      out.freedraw_gen = ps->freedraw_gen;
    }
    // Page-change / gesture hint (Z-116).
    // PanelHintKind and smartpanel::PageHintKind share identical underlying values (both uint8).
    out.hint_kind         = static_cast<smartpanel::PageHintKind>(ps->hint_kind);
    out.hint_gesture_dir  = ps->hint_gesture_dir;
    static_assert(sizeof(out.hint_text) >= sizeof(ps->hint_text),
                  "hint_text in PanelSnap must fit PanelSlot::hint_text");
    std::strncpy(out.hint_text, ps->hint_text, sizeof(out.hint_text) - 1u);
    out.hint_text[sizeof(out.hint_text) - 1u] = '\0';
  }
}

// Fills the thermostat snapshot for `page_idx` into `stage`.
// Delegates to fill_therm_snap_from_state in smartpanel_therm (no extern globals, no index writes).
void fill_thermostat_snap(lua_State *state, int page_idx, smartpanel::SmartPanelSnap *stage)
{
  fill_therm_snap_from_state(state, page_idx, stage->active_thermostat);
}

} // namespace

// Creates the snapshot mutex once (static buffer).  grenton::start().
void create_snap_mutex()
{
  if (s_snap_mu == nullptr)
  {
    s_snap_mu = xSemaphoreCreateMutexStatic(&s_snap_mu_buf);
  }
}

// Allocates the SmartPanel snapshot and staging buffer once in PSRAM.
// Must be called from the grenton task startup before any script is loaded (after create_snap_mutex()).
void ensure_smart_panel_snap()
{
  if (s_snap.load(std::memory_order_acquire) == nullptr)
  {
    void *mem = psram::allocate(sizeof(smartpanel::SmartPanelSnap), "smart_panel_snap", kTag);
    if (mem != nullptr)
    {
      s_snap.store(new (mem) smartpanel::SmartPanelSnap{}, std::memory_order_release);
    }
    else
    {
      LOGW(kTag, "smart_panel_snap alloc failed");
    }
  }
  // Staging buffer: used by the grenton task only (no lock) to build a candidate
  // snapshot before comparing it to the held copy under the mutex.
  if (s_snap_stage == nullptr)
  {
    void *mem = psram::allocate(sizeof(smartpanel::SmartPanelSnap), "smart_panel_snap_stage", kTag);
    if (mem != nullptr)
    {
      s_snap_stage = new (mem) smartpanel::SmartPanelSnap{};
    }
    else
    {
      LOGW(kTag, "smart_panel_snap_stage alloc failed");
    }
  }
}

// Rebuilds the SmartPanel snapshot into the staging buffer, then publishes it to the held
// buffer only when the content has changed (snap_should_publish).  Increments
// smart_panel_snap_seq only on a visible change, so the ui task is not woken needlessly.
// Only from the grenton task while the Lua Vm is running.
namespace
{
// Body of update_smart_panel_snap(); every return path goes back through the wrapper, which restores
// the supervisor stage.
void build_and_publish_snap(runtime::Vm &vm)
{
  Runtime &rt = runtime();
  smartpanel::SmartPanelSnap *const held  = s_snap.load(std::memory_order_acquire);
  smartpanel::SmartPanelSnap *const stage = s_snap_stage;
  if (held == nullptr || stage == nullptr || s_snap_mu == nullptr)
  {
    return;
  }

  lua_State *state = vm.state();

  // Collect PANEL_BUTTON, PANEL_PAGE and PANEL slots (stack: kMaxButtons + kMaxPages + 1 ints).
  int btn_slots[kMaxButtons];
  const int btn_count = grenton::runtime::collect_class_slots(state, smartpanel::kClassPanelButton,
                                                              btn_slots, kMaxButtons);
  int page_slots[kMaxPages];
  const int page_count = grenton::runtime::collect_class_slots(state, smartpanel::kClassPanelPage,
                                                               page_slots, kMaxPages);
  int panel_slot_arr[1]; // at most one PANEL per module; one module per controller
  const int panel_count = grenton::runtime::collect_class_slots(state, smartpanel::kClassPanel,
                                                                panel_slot_arr, 1);

  // Build the candidate snapshot in the staging buffer (grenton task only, no lock needed).
  stage->valid        = (btn_count > 0);
  stage->button_count = static_cast<std::uint8_t>(btn_count);
  stage->page_count   = static_cast<std::uint8_t>(page_count);
  for (int i = 0; i < btn_count; ++i)
  {
    fill_button_snap(state, btn_slots[i], stage->buttons[i]);
  }
  // Clear slots beyond the new count so stale data does not affect the comparison.
  for (int i = btn_count; i < kMaxButtons; ++i)
  {
    stage->buttons[i] = {};
  }
  for (int i = 0; i < page_count; ++i)
  {
    fill_page_snap(state, page_slots[i], stage->pages[i]);
  }
  for (int i = page_count; i < kMaxPages; ++i)
  {
    stage->pages[i] = {};
  }
  // Fill PANEL (class 29) snapshot.
  if (panel_count > 0)
  {
    fill_panel_snap(state, panel_slot_arr[0], stage->panel);
  }
  else
  {
    // No PANEL: defaults for every field, but the list and generation stay as they are. display_mode is
    // back to buttons, so the list is not drawn, and keeping it saves zeroing ~20 KB of PSRAM on every
    // build; a PANEL that comes back (slots keep counting generations over a reload) is compared against it.
    smartpanel::panel_snap_reset_keep_draw(stage->panel);
  }

  // Fill thermostat snapshot for the current page when it is a thermostats page (type 2).
  // The active page index is taken from the PANEL snapshot (1-based).
  {
    const int page_nr = stage->panel.page_nr;
    const int page_idx = (page_nr >= 1 && page_nr <= kMaxPages) ? (page_nr - 1) : 0;
    if (page_idx < page_count && stage->pages[page_idx].page_type == 2)
    {
      fill_thermostat_snap(state, page_idx, stage);
    }
    else
    {
      stage->active_thermostat = {};
    }
  }

  // Fill no-CLU sign: show the crossed CLU indicator when Lua scripts are not loaded.
  // rt.scripts_loaded is set to true only after successful script load (F-74).
  stage->no_clu_sign = !rt.scripts_loaded;

  // Compare and publish under the mutex only when the content changed.
  bool changed = false;
  {
    rtos::MutexLock lock(s_snap_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
    if (!lock.locked())
    {
      LOGW(kTag, "update_smart_panel_snap: lock timeout");
      return;
    }
    if (smartpanel::snap_should_publish(*stage, *held))
    {
      smartpanel::snap_copy(*held, *stage);
      changed = true;
    }
  }
  if (changed)
  {
    s_snap_seq.fetch_add(1u, std::memory_order_release);
  }
}
} // namespace

// Builds and publishes the snapshot (see build_and_publish_snap) under its own supervisor stage, then
// returns to the Lua stage. Logs the duration of the first call after a script load (Z-131, Z-136).
void update_smart_panel_snap(runtime::Vm &vm)
{
  supervisor::mark(supervisor::Task::Grenton, supervisor::Stage::GrentonSmartPanelSnap);
  const int64_t start_us = esp_timer_get_time();
  build_and_publish_snap(vm);
  const int64_t dur_us = esp_timer_get_time() - start_us;
  if (!s_snap_cost_logged && runtime().scripts_loaded)
  {
    s_snap_cost_logged = true;
    LOGI(kTag, "update_smart_panel_snap: first run took %lld us", static_cast<long long>(dur_us));
  }
  supervisor::mark(supervisor::Task::Grenton, supervisor::Stage::GrentonLua);
}

// Arms the one-time duration log for the next update_smart_panel_snap() call (after a script load).
void log_next_smart_panel_snap_cost()
{
  s_snap_cost_logged = false;
}

} // namespace grenton::internal

namespace grenton
{

// Returns the current SmartPanel snapshot sequence number.  Readable from any task.
std::uint32_t smart_panel_snap_seq()
{
  return internal::s_snap_seq.load(std::memory_order_relaxed);
}

// Copies the SmartPanel snapshot under a mutex with the module's lock wait.  ui task.
// The ~20 KB FreeDraw list is copied only when its generation changed (snap_copy); the no-CLU fields the ui task owns
// stay as they are in `snap` (snap_copy_keep_ui, UI-5).
bool copy_smart_panel_snap(smartpanel::SmartPanelSnap &snap)
{
  const smartpanel::SmartPanelSnap *const held = internal::s_snap.load(std::memory_order_acquire);
  if (held == nullptr || internal::s_snap_mu == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(internal::s_snap_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  smartpanel::snap_copy_keep_ui(snap, *held);
  return true;
}

} // namespace grenton

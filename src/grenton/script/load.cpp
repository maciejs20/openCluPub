// Project load of the Lua engine (src/grenton/script/, built only with Lua), like the CLU Lua_Task: the start of
// a:\MAIN.LUA, the tree names and the CLU address check after a start, the error history, the bad main.lua rule and
// the emergency script after a failure, the GATE configuration check, the reload of engine::reload() and the forget of
// engine::forget().  Grenton task only.

#include "grenton/script/script.h"

#include <Arduino.h>

#include <algorithm>
#include <cstdio>

#include "clu_registry.h"
#include "storage/storage.h"
#include "task_loop.h"

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/supervisor.h"
#include "grenton/modules/names/element_names.h"
#include "grenton/proto/tcp/tcp.h"
#include "grenton/script/smartpanel/panel_hooks.h"

namespace grenton::internal
{

namespace
{
constexpr const char *kTag = "clu";

// Counts a successful load (Snapshot::lua_loads, the ESP32 plugin's reload signal) and arms the fixed supply
// reports for the first Lua pass; the runtime error log limit forgets the sources of the previous project.  Grenton
// task, where rt.scripts_loaded becomes true.
void note_scripts_loaded()
{
  count_lua_load();
  reset_lua_error_log();
  script().supply_report_pending = true;
}

// Converts a CLU address (high byte = first octet) to IPv4 text; 0 gives an empty text.
void u32_to_ip(std::uint32_t addr, char *buf, std::size_t len)
{
  if (addr == 0)
  {
    buf[0] = '\0';
    return;
  }
  std::snprintf(buf, len, "%lu.%lu.%lu.%lu",
                static_cast<unsigned long>((addr >> 24) & 0xffu),
                static_cast<unsigned long>((addr >> 16) & 0xffu),
                static_cast<unsigned long>((addr >> 8) & 0xffu),
                static_cast<unsigned long>(addr & 0xffu));
}

// Starts the CLU emergency script in `vm` after a failed start.  As LuaRunEmergency (dump:445532-445583, F-74) a
// missing a:\EMERGNCY.LUA is first written with the default text (Z-106); the Vm reads the file (chunk
// "@a:\emergncy.lua") and takes the built-in text only when it cannot be read.  A load error of the emergency script
// goes to the error history.  Sets rt.scripts_loaded and rt.emergency_mode on success.  Grenton task only.
void load_emergency_mode(runtime::Vm &vm)
{
  Runtime &rt = runtime();
  if (rt.files_ok && rt.files != nullptr)
  {
    ensure_emergency_script();
  }
  if (vm.load_emergency(runtime::clu_env::kEmergencyFile, clu_emergency::kDefaultScript,
                        sizeof clu_emergency::kDefaultScript - 1, host_now_ms, cfg::kGrentonLuaLoadMaxMs,
                        feed_lua_load))
  {
    rt.scripts_loaded = true;
    script().emergency_failed = false;
    note_scripts_loaded();
    rt.emergency_mode = true;
    // The CLU turns telnet logging on in emergency mode (telnsrv_set_dbg_enabled(TRUE),
    // docs/non-free/clu-firmware/code/useful-source.c:16158).
    rt.telnet.force_logging(true);
    std::snprintf(rt.lua_note, sizeof rt.lua_note, "%s", vm.load_diag());
    LOGW(kTag, "CLU emergency mode active: %s", rt.lua_note);
  }
  else
  {
    std::snprintf(rt.lua_note, sizeof rt.lua_note, "%s", vm.load_diag());
    LOGE(kTag, "emergency script load failed: %s", rt.lua_note);
    script().emergency_failed = true;
    save_lua_error(vm.load_error());
  }
}

// ElementSource of the tree names over the Vm slots (ctx = the Vm): the elements of the started scripts.
bool vm_source(void *ctx, std::size_t index, tree_names::Element &out)
{
  const runtime::Vm *vm = static_cast<const runtime::Vm *>(ctx);
  // The source ends at the last slot; slots that are not elements are passed on with an empty symbol.
  if (static_cast<int>(index) >= vm->object_count())
  {
    return false;
  }
  int class_id = 0;
  std::uint32_t sn = 0;
  std::uint8_t number = 0;
  const char *symbol = "";
  if (!vm->element_at(static_cast<int>(index), class_id, sn, number, symbol))
  {
    out = tree_names::Element{};
    return true;
  }
  out.sn = sn;
  out.class_id = static_cast<std::uint8_t>(class_id);
  out.number = number;
  out.symbol = symbol;
  return true;
}

// Streams OM.LUA through the local reader and publishes the tree names of the started scripts (F-45; no copy of the
// file); no names without the file.  Grenton task only.
void publish_names_from_om(runtime::Vm &vm)
{
  Runtime &rt = runtime();
  tftp::Reader *reader = rt.files != nullptr ? rt.files->read_local(tftp::Volume::A, "OM.LUA") : nullptr;
  if (reader == nullptr)
  {
    return;
  }
  publish_element_names(&vm_source, &vm, reader);
  reader->close();
}

// After a successful start: the note, the tree names, the CLU address check, the SmartPanel snapshot and the
// display state of every PANEL object.  Grenton task only.
void after_scripts_started(runtime::Vm &vm)
{
  Runtime &rt = runtime();
  rt.scripts_loaded = true;
  note_scripts_loaded();
  std::snprintf(rt.lua_note, sizeof rt.lua_note, "%s", vm.load_diag());
  rt.lua_stubs = static_cast<std::uint16_t>(std::clamp(vm.stub_count(), 0, 0xFFFF));
  rt.lua_missing_modules = static_cast<std::uint16_t>(std::clamp(vm.missing_modules(), 0, 0xFFFF));
  LOGI(kTag, "lua scripts loaded, stubs %d, modules off the list %d, pool full %d", vm.stub_count(),
       vm.missing_modules(), vm.pool_full());
  // Objects past the board's object slots got nil (once per load; the dashboard shows limit_overflow).
  const runtime::Vm::SlotOverflow &over = vm.slot_overflow();
  if (over.count > 0)
  {
    LOGW(kTag, "object slots full (%d): %d objects refused, first %s", over.max, over.count, over.name);
  }
  publish_names_from_om(vm);
  // The address of OBJECT:new(0, ip, ...) is compared now and after every openClu address change (D-06).
  u32_to_ip(clu_registry::declared_clu_ip_u32(), rt.clu_ip, sizeof rt.clu_ip);
  check_clu_ip();
  // SmartPanel snapshot from the freshly loaded scripts and the PANEL display state set to the LCD state
  // (operator 2026-10-12, Z-138).
  if constexpr (board::kFeatures.smartpanel)
  {
    panel_hooks::on_load(vm, lcd_is_on());
  }
}

// GATE identity, right after the project load: a Modbus object (ModbusRTU, slave, client or server) with DataType
// float and DataWidth 16 or 48 is a configuration error that sends the GATE into emergency mode (manual M:6304,
// Z-552), so openClu starts the emergency script with that cause and the object's name on the dashboard.  True when
// it did.  Grenton task only.
bool gate_config_forces_emergency(runtime::Vm &vm)
{
  if constexpr (kGateAvailable)
  {
    char name[sizeof runtime().lua_note] = {};
    if (gate_mode() && gate_modbus_emergency_object(vm.state(), name, sizeof name))
    {
      LOGW(kTag, "GATE Modbus object %s: float with DataWidth 16/48, emergency mode", name);
      load_emergency_mode(vm);
      note_emergency_cause(EmergencyCause::GateModbusFloat);
      // The object's symbol for the dashboard text (grenton.lua with lua_emergency_cause gate_modbus_float).
      std::snprintf(runtime().lua_note, sizeof runtime().lua_note, "%s", name);
      if constexpr (board::kFeatures.smartpanel)
      {
        panel_hooks::on_load_failed(vm);
      }
      return true;
    }
  }
  return false;
}

} // namespace

// Returns whether our LCD is on (power state Active), the PANEL display state (Z-138).  When the
// power lock times out the status is a default, not the real state: keep the last answer, otherwise
// one busy lock would raise OnDisplayOn/OnDisplayOff in the script.  Grenton task only.
bool lcd_is_on()
{
  static bool s_last_on = true;
  const power_manager::Status st = power_manager::status();
  if (st.read_ok)
  {
    s_last_on = (st.state == power::State::Active);
  }
  return s_last_on;
}

// A failed start, or the end of a started main.lua, after `elapsed_ms` (Lua_Task after Lua_Execute): the read error
// path (Z-881) or the error history with the bad main.lua rename and restart when the CLU does it
// (after_load_failure), then the emergency script.  Grenton task.
void after_start_failed(runtime::Vm &vm, std::uint32_t elapsed_ms)
{
  Runtime &rt = runtime();
  rt.scripts_loaded = false;
  LOGW(kTag, "lua scripts not loaded: %s", vm.load_diag());
  // A quick end with main.lua renames it and restarts the board (does not return then).
  after_load_failure(elapsed_ms, vm.load_error());
  load_emergency_mode(vm);
  // No SmartPanel objects in the emergency script; reset the snapshot.
  if constexpr (board::kFeatures.smartpanel)
  {
    panel_hooks::on_load_failed(vm);
  }
}

// Starts the project like Lua_Task: a:\MAIN.LUA in `vm` (it requires USER.LUA and OM.LUA), with the SETTINGS.USR
// records of the start read first; on a failure the CLU path of after_start_failed (no MAIN.LUA: the open error and
// emergency mode, NEW-16).  Grenton task only.
void load_configured_scripts(runtime::Vm &vm)
{
  // Every load (also the emergency script after a failure) runs at the active CPU clock.
  const CpuBoostGuard boost;
  Runtime &rt = runtime();
  rt.scripts_loaded = false;
  rt.emergency_mode = false;
  script().emergency_failed = false;
  script().main_started_ms = 0;
  // Emergency mode ends with the reload (the CLU reboots instead): telnet logging follows the levels again.
  rt.telnet.force_logging(false);
  // OnTimeChange tick state is intentionally not reset on reload: the CLU keeps its time-change check running
  // across script reloads.
  // The reload drops the coroutines of waiting req: (as the CLU drops them on reset): no answer goes.
  if (script().block != nullptr)
  {
    for (DeferredReq &slot : script().block->deferred_req)
    {
      slot = {};
    }
  }
  // The QoS peers belong to the RemoteClu objects of the old script; the new one builds its own list (and links).
  tcp::close_qos();
  // The names belong to the scripts in the Vm: none until this load succeeds (F-45).
  publish_element_names(nullptr, nullptr, nullptr);
  // Forget the address of OBJECT:new(0, ...) from the previous scripts before loading.
  clu_registry::reset_declared_clu_ip();
  rt.clu_ip[0] = '\0';
  rt.clu_ip_cmp = grenton_ip::CluIpCompare::NoCluIp;
  if (!rt.files_ok || rt.files == nullptr)
  {
    std::snprintf(rt.lua_note, sizeof rt.lua_note, "%s", "pliki skryptów niedostępne");
    LOGW(kTag, "lua scripts skipped, no file store");
    return;
  }
  // l_module_settings_init: the records of a:\SETTINGS.USR for the first updates while om.lua runs.
  restore_object_settings();
  // Before the load: an Object_X_Id set refused while om.lua runs is recorded in the fresh page state, and the sensor
  // objects of the new script start from the held source values (SP-1).
  if constexpr (board::kFeatures.smartpanel)
  {
    panel_hooks::on_unload();
    seed_panel_sensors();
  }
  const std::uint32_t load_start_ms = static_cast<std::uint32_t>(millis());
  // No MAIN.LUA fails the start like any load error (the CLU path); the cause only tells the page why (A-130).  A
  // BAD_M.LUA means a project was there and failed, so that is a load error, not a board without a project.
  const bool none = task_loop::no_project_files(project_stored(), bad_main_stored());
  note_emergency_cause(none ? EmergencyCause::NoProject : EmergencyCause::LoadError);
  begin_project_load();
  if (vm.load_main(runtime::clu_env::kMainFile, host_now_ms, cfg::kGrentonLuaLoadMaxMs, feed_lua_load))
  {
    if (gate_config_forces_emergency(vm))
    {
      return;
    }
    script().main_started_ms = load_start_ms;
    after_scripts_started(vm);
    return;
  }
  after_start_failed(vm, static_cast<std::uint32_t>(millis()) - load_start_ms);
}

} // namespace grenton::internal

namespace grenton::engine
{

// Reloads the scripts into the VM (after a TFTP upload; a VM closed by "forget" opens again, Z-39) and
// publishes the status.  Returns true when they loaded.  Grenton task only.
bool reload()
{
  using namespace internal;
  Runtime &rt = internal::runtime();
  ScriptState &s = script();
  if (s.lua == nullptr)
  {
    return false;
  }
  supervisor::mark(supervisor::Task::Grenton, supervisor::Stage::GrentonLuaLoad);
  if constexpr (kGateBuild)
  {
    if (gate_mode())
    {
      note_gate_start(false);
    }
  }
  load_configured_scripts(*s.lua);
  note_emergency_state(static_cast<std::uint32_t>(millis()));
  publish_status();
  return rt.scripts_loaded;
}

// Z-39 (operator 2026-10-12): the Storage boxes of the forgotten project are cleared and its Lua machine is closed with
// all its memory freed at once; the reload that follows opens a new one (without om.lua it runs the emergency script,
// F-74).  Grenton task, from forget_project().
void forget()
{
  clu_objects::storage::clear();
  internal::ScriptState &s = internal::script();
  if (s.lua != nullptr)
  {
    s.lua->close();
  }
}

} // namespace grenton::engine

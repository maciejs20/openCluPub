#pragma once

// Internal header of the Lua engine of the grenton module (src/grenton/script/, built only on a board with
// board::kFeatures.lua, scripts/build/features.py "lua"): the engine state (the Vm, its heap budget and its loop
// buffers), the helpers shared by the files of this directory and the Lua glue of the CLU objects, modules, files,
// GATE identity and SmartPanel.  The rest of the module reaches the engine only through grenton/engine.h; nothing
// outside this directory includes this header.
//
// Threads: grenton task only, unless a declaration says otherwise.  Invariant: ScriptState::lua is non-null exactly
// while `block` holds an opened Vm (open() sets both, a failed open leaves both null); the loop buffers of `block`
// therefore exist whenever the Vm does.

#include <cstddef>
#include <cstdint>

#include <sys/select.h>

#include "app/app_config.h"
#include "grenton/engine.h"
#include "grenton/internal/runtime.h"
#include "lua_budget.h"
#include "power/power_manager.h"
#include "req_eval.h"

namespace grenton::internal
{

// Client reports taken from the Vm per batch; the send step takes batches until one is not full (Z-746).
constexpr std::size_t kClientReportsPerLoop = 4;

static_assert(engine::kReqResultCap == runtime::kReqResultCap, "req: answer cap of the facade and of the Vm");

// Sender of a req: whose Lua answer is deferred (ReqKind::Pending); `used` marks a taken entry; `job` = the Vm job
// (runtime::ReqReply::job) the answer comes from, so two req: of one session keep their own routes (Z-874 A3-09,
// proto/deferred_req.h).
struct DeferredReq
{
  bool used = false;
  std::uint32_t job = 0;
  std::uint32_t session = 0;
  Route route{};
};

// The Vm and the loop buffers of the Lua engine in one block ("lua_vm", PSRAM first): the client reports of one pass
// (no room for them on the task stack next to the Lua parser) and the senders of deferred req: answers (emptied when
// the scripts reload: the Vm drops the coroutines).
struct LuaBlock
{
  runtime::Vm vm;
  runtime::Vm::ClientReport reports[kClientReportsPerLoop]{};
  DeferredReq deferred_req[cfg::kGrentonDeferredReqMax]{};
};

// State of the Lua engine (one static object, internal RAM).
struct ScriptState
{
  // The opened Vm (&block->vm) and its block; both null until open() succeeds.
  runtime::Vm *lua = nullptr;
  // The Vm could not be created at start (load_error no_interpreter, Z-893); grenton task writes, status reads there.
  bool interpreter_failed = false;
  // The last load ended with the emergency script failing too (load_error emergency_failed, Z-893); grenton task.
  bool emergency_failed = false;
  LuaBlock *block = nullptr;
  // Heap budget of the Vm (a static object of open()); null before open().
  runtime::LuaBudget *lua_budget = nullptr;
  // The fixed supply reports (report_fixed_supply) wait for the first Lua pass after a load, like the module STATUS
  // the CLU postpones until Lua is initialised.
  bool supply_report_pending = false;
  // Millis of the start of the running main.lua (its end in a later pass is judged by the time since, Lua_Task).
  std::uint32_t main_started_ms = 0;
};

// The one state of the Lua engine.
ScriptState &script();

// Raises the CPU clock for the lifetime of the object (script load, operator decision 2026-10-12: the load
// budget cfg::kGrentonLuaLoadMaxMs was measured at the active clock) and drops the boost on every exit
// path through the destructor.  Grenton task.
class CpuBoostGuard
{
public:
  // Starts the boost (takes effect at once while the screen is off).
  CpuBoostGuard()
  {
    power_manager::set_cpu_boost(true);
  }
  // Ends the boost (the CPU returns to the screen-off clock while the screen is off).
  ~CpuBoostGuard()
  {
    power_manager::set_cpu_boost(false);
  }
  CpuBoostGuard(const CpuBoostGuard &) = delete;
  CpuBoostGuard &operator=(const CpuBoostGuard &) = delete;
};

// --- shared helpers of the engine files ---

// Watchdog feed called by the VM while the scripts load and before every timer step it catches up (vm_host.cpp).
void feed_lua_load();
// Whether our LCD is on (the PANEL display state, Z-138), the last answer kept over a busy power lock (load.cpp).
bool lcd_is_on();
// Starts the project like Lua_Task: a:\MAIN.LUA in `vm`, the emergency script after a failure (load.cpp).
void load_configured_scripts(runtime::Vm &vm);
// A failed start, or the end of a started main.lua, after `elapsed_ms` (load.cpp).
void after_start_failed(runtime::Vm &vm, std::uint32_t elapsed_ms);
// Answers the deferred requests whose Lua evaluation finished and frees the stale entries (req.cpp).
void flush_finished_reqs();
// Records a deferred req: whose Lua evaluation failed (no answer, F-31): the log and the dashboard note like an
// immediate rejection, without the body (no longer known) (req.cpp).
void note_deferred_rejected(const runtime::ReqReply &reply);
// Board limit use of the Vm counters (usage.cpp keeps them): object slots and coroutine jobs with their peaks; nothing
// without a Vm (status.cpp).
void note_vm_usage(const runtime::Vm *vm);
// Runtime Lua errors (lua_errors.cpp, Z-880): one loop pass takes the Vm's queued errors, logs them through the
// per-source limit and refreshes the /api/status report; the reset forgets the limit's sources at a new project.
void step_log_lua_errors();
void reset_lua_error_log();

// --- memory (memory_report.cpp) ---

// Allocator pair of the per-object state (runtime cells and event lists, object_table blocks): PSRAM first,
// internal RAM as a fallback down to the script reserve, counted for object_memory().  Installed by prepare().
void *object_allocate(std::size_t bytes, const char *name);
void object_release(void *ptr);
// Allocator pair of the fixed blocks of the Lua runtime (object slot table, job pool): PSRAM first, internal RAM only
// within the script reserve, listed on the memory page.  Installed by prepare().
void *runtime_allocate(std::size_t bytes, const char *name);
void runtime_release(void *ptr);
// True when `bytes` may come from internal RAM for the script (the Lua heap or per-object blocks that fall back to
// internal RAM when PSRAM is exhausted) without leaving less free than the board's reserve (cfg::kLuaReserveInternal,
// Z-515).  Any task.
bool internal_room(std::size_t bytes);

// --- module objects (modules/, built with Lua outside a GATE ALARM image: scripts/build/features.py "clu_classes";
// call only under `if constexpr (kModuleObjects)`) ---

// The image has the TF-Bus module objects (IO_MODULE_DIN_8, DIGITAL_INPUT_MINI_FM, ANALOG_DIN, 1-Wire): every image
// with Lua except the gatealarm class (docs/gate-alarm/alarm.md 1.3).
inline constexpr bool kModuleObjects = !kGateAlarm;

// The module object allocators, slot count and allocation warnings (modules/module_io.cpp).  App task, in prepare().
void prepare_module_objects();
// The DOUT, Inertion and AnalogOUT callbacks of the module objects into the port snapshot.  Grenton task, at start
// before the scripts load.
void install_module_hooks();
// One pass of the module objects: the port-input queue to the DIN objects, the module-side output timing (DOUT
// deadlines, AnalogOUT ramps) and the value-input queue to the value objects.  Grenton task, every loop pass.
void step_module_io();
// Pause pass of the module inputs (Z-1016): drains the port-input and port-value queues, keeps the latest value per
// port, delivers nothing.  Grenton task, every pause pass.
void pause_module_io();
// End of the pause (Z-1016): each port whose latest pause value differs from what Lua last saw reaches Lua once, as
// a value change; without an open Vm the pause values are dropped.  Grenton task, once at the resume.
void resume_module_io();
// Time to the next module-side output deadline [ms] (Z-501), and whether an AnalogOUT ramps (I-15: the loop then
// sleeps at most cfg::kAoutRampPassMs).  While the Vm is open.
std::uint32_t module_outputs_left_ms(lua_State *state, std::uint32_t now);
bool module_aout_ramping();
// True when an io_din8 or value_io object got no state block (MD-1).
bool module_objects_alloc_failed();

// Fixed reports after a script load: 24.0 V on every PowerSupplyVoltage of IO_MODULE_DIN_8 and
// DIGITAL_INPUT_MINI_FM (A-4) and on AnalogIN7 of every ANALOG_DIN whose supply input has no binding (N-8).
// Right after the first Lua pass of a load.
void report_fixed_supply(lua_State *state);
// Before a script load: the SmartPanel sensor objects of the new script start from the last value their bound source
// gave (held in the port-outputs snapshot), else from the A-12 filler.  SmartPanel boards.
void seed_panel_sensors();
// After the first Lua pass of a load: every AnalogIN whose bound source gave a value gets it again, like a real
// module that kept measuring across the reload.  After report_fixed_supply().
void report_held_values(lua_State *state);
// Port 24 TF-Bus requests to the emulated module `sn`: FORCE_GET_STATUS of `force_ask` and RESET of `reset_tfbus`,
// applied like the module firmware does (grenton_devices BusRequestEffect).  Nothing while no script runs or for a
// module not on the list.
void module_force_status(std::uint32_t sn);
void module_reset(std::uint32_t sn);

// --- CLU object glue (clu/) ---

// Installs the CLU log hooks (LOGS.ON check, append, read) in the Vm (clu/clu_log.cpp).
void install_clu_log(runtime::Vm &vm);
// a:\SETTINGS.USR (clu/files/settings_usr_file.cpp, A-46 withdrawn): MD5 hook and flush timer at start; the records
// read at every start of the scripts; one flush try when due.
void start_object_settings(std::uint32_t now);
void restore_object_settings();
void step_flush_object_settings(std::uint32_t now);
// True while a:\SETTINGS.USR was not fully restored or its last write failed, until a write succeeds (Z-864, audit
// A3-04; snapshot object_settings_failed).
bool object_settings_failed();

// --- CLU identity (classes_clu.cpp, built with Lua outside a GATE ALARM image) ---

// Registers the CLU_ZWAVE_2 class set (built-in classes and the SmartPanel classes); false when the catalogue refused
// one.  App task, in prepare().
bool register_clu_classes();

// --- GATE identities (gate/ with grenton::kGateAvailable, gate_alarm/ with grenton::kGateAlarm; call only under
// `if constexpr`) ---

// True when this boot followed a crash (panic or watchdog reset); the GATE start cause of both identities
// (start.cpp).  Any task.
bool boot_after_crash();
// Registers the GATE classes instead of the CLU ones; false when the catalogue refused one.  App task, in prepare().
bool register_gate_classes();
// Registers the GATE ALARM classes (gate_alarm/); false when the catalogue refused one.  App task, in prepare().
bool register_gate_alarm_classes();
// Sets the ResetReason of the GATE CLU object for the coming script start: the first start after boot (power-on or a
// crash by the reset cause) or a reload (new configuration).  Before each load in GATE mode (defined by the identity
// directory of the image: gate/ or gate_alarm/).
void note_gate_start(bool first_after_boot);
// Name of the first GATE ModbusRTU object whose configuration sends the GATE into emergency mode (float with DataWidth
// 16 or 48) into `name`; false when there is none.  Right after the project load in GATE mode.
bool gate_modbus_emergency_object(lua_State *state, char *name, std::size_t cap);
// RS-485 port of the GATE ModbusRTU objects (gate/gate_modbus.cpp): the first enabled RS485 bus.  Installed with the
// GATE classes; the step and the due time run every loop pass while the scripts run in GATE mode.
void install_gate_modbus_port();
void gate_modbus_step(lua_State *state, std::uint32_t now_ms);
std::uint32_t gate_modbus_due_left_ms(std::uint32_t now_ms);
// Sockets of the GATE Modbus TCP objects (gate/gate_modbus_tcp.cpp): the client port handed to the ModbusClient
// objects (installed with the GATE classes), one step of every socket (clients, ModbusServer listeners and
// connections, requests served), the closing of all of them while no scripts run, and the sockets the loop waits on.
void install_gate_modbus_tcp_port();
void gate_modbus_tcp_step(lua_State *state, std::uint32_t now_ms);
void gate_modbus_tcp_close_all();
void gate_modbus_tcp_add_wait_fds(fd_set &set, int &max_fd);
// GATE ALARM runtime (gate_alarm/gate_alarm_runtime.cpp): the first call creates the mapper, loads the map file and
// installs the alarm port; every call takes the session, the settings, the received messages, the timers, the
// commands, the web requests and the map file save.  Grenton task, every loop pass before Lua runs.
void gate_alarm_step(lua_State *state, std::uint32_t now_ms);

} // namespace grenton::internal

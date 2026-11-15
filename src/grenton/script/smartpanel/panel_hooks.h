#pragma once

// SmartPanel hooks of the grenton module: the only way the Lua engine (src/grenton/script/: task loop steps, start,
// status snapshot) reaches the emulated SMART_PANEL_FM_4 (PANEL objects, thermostat page, SmartPanel snapshot and
// input queue).  Declarations only, plain types and forward declarations: this header includes no SmartPanel library,
// so it compiles on every board with Lua.  Every call site wraps the call in
// `if constexpr (board::kFeatures.smartpanel)` (rule G3 of docs/architektura.md); the definitions (panel_hooks.cpp and
// its neighbours) are built only on a board with the SmartPanel feature.
//
// Threads: start() from grenton::start() (app task, before the grenton task runs); all others from the grenton task
// only.  The ui side of the same state is smartpanel_api.h.

#include <cstdint>

struct lua_State;

namespace grenton
{
struct Snapshot;
}

namespace grenton::runtime
{
class Vm;
enum class ReqKind : std::uint8_t;
} // namespace grenton::runtime

namespace grenton::internal::panel_hooks
{

// Creates the snapshot mutex and the input queue (SRAM, static buffers).  Once, from grenton::start().
void start();

// Allocates the SmartPanel snapshot and the thermostat page state in PSRAM.  Grenton task, at start, before the
// scripts load.
void init();

// Installs the hooks the SmartPanel objects call into the panel: refused thermostat ids, the monotonic clock
// `now_ms`, the hint duration and the LCD wake.  Grenton task, at start, before the scripts load.
void register_hooks(std::uint32_t (*now_ms)());

// Before a script load: the thermostat page and its request ring start again.  Grenton task.
void on_unload();

// After a successful script load: arms the snapshot cost log, publishes the snapshot and sets the display state
// of every PANEL object to `lcd_on`.  Grenton task.
void on_load(runtime::Vm &vm, bool lcd_on);

// After a failed load (emergency script, no SmartPanel objects): publishes the reset snapshot.  Grenton task.
void on_load_failed(runtime::Vm &vm);

// Timers of the PANEL objects (hint, FreeDraw timeout, cleaning mode) at `now`; with an open Lua `state`
// (nullptr otherwise) also mirrors `lcd_on` into every PANEL.  Grenton task, every pass, before Lua advances.
void tick(lua_State *state, std::uint32_t now, bool lcd_on);

// After Lua advanced: the thermostat page step (`lcd_on` = screen on) and the periodic snapshot update.
// Grenton task, every pass while the VM is open.
void after_lua(runtime::Vm &vm, std::uint32_t now, bool lcd_on);

// Drains the ui input queue: buttons, gestures and touch presence go to the PANEL objects of the open Lua `state`;
// with `state` nullptr the events are dropped.  `module_sn` = serial number of the emulated module.  Grenton task.
void drain_input(lua_State *state, std::uint32_t now, std::uint32_t module_sn);

// A finished deferred Lua call: true when Vm job `job` belonged to the thermostat page and was handled.  Grenton task.
bool handle_reply(std::uint32_t job, const char *req_text, runtime::ReqKind kind);

// A SmartPanel sensor value from a data port: temperature (`temperature` true) or light.  Grenton task.
void apply_sensor(lua_State *state, bool temperature, double value);

// Start values of the sensor objects of the next script (smartpanel::seed_sensor_input): the held source value of
// the temperature / light port, or the filler when its `has_*` is false.  Grenton task, before the load.
void seed_sensors(bool has_temp, double temp, bool has_light, double light);

// Logs once per episode a full FreeDraw command list (Z-146).  Grenton task, every pass.
void log_freedraw_overflow();

// Fills the SmartPanel fields of the status snapshot `next`.  Grenton task (publish_status).
void build_snapshot(Snapshot &next);

} // namespace grenton::internal::panel_hooks

#pragma once

// IO_MODULE_DIN_8 plugin: DOUT, DIN and PowerSupplyVoltage classes (the DIN class serves DIGITAL_INPUT_MINI_FM
// too; the PowerSupplyVoltage objects of IO_MODULE_DIN_8 and DIGITAL_INPUT_MINI_FM are AnalogIN objects chosen by
// value_io::class12_variant, this class 12 stays for other modules).  Class used by one module lives here; if a
// second module needs it, it moves to its own directory.
// The CLU behaviour is lib/modules/module_logic (io8.h, shared with the static engine); this plugin is its Lua adapter
// and keeps its public API (the setters below forward to module_logic).
//
// All public functions must be called from the grenton task only.

#include <cstddef>
#include <cstdint>

struct lua_State;

namespace modules_objects::io_din8
{

// Registers DOUT, DIN and PowerSupplyVoltage classes and the tick callback.
// Allocates the per-slot DOUT/DIN arrays eagerly (not on first use).
// Must be called once before OBJECT:new (from grenton::start() or a native test).
bool register_plugin();

// Injects the DOUT-change callback (src/ → lib/ injection, rules.md).
// Called once by the grenton task before scripts are loaded.
// cb(sn, port_index, new_value) is invoked on every DOUT.Value write (also an equal value).
// Pass nullptr to unregister.
void set_dout_change_cb(
    void (*cb)(std::uint32_t sn, std::uint8_t port_index, std::int32_t value));

// Injects the DIN Inertion callback (src/ → lib/ injection): cb(sn, din_number, byte) after every
// DIN:set(1, v), also with an equal value, where `byte` is what the CLU sends to the module
// ((uint8)((uint32)v / 10), lib/modules/din_module_filter).  Called by the grenton task before scripts are loaded.
// `reset` is called by the reset hook at every Lua load (module reset with the CLU start): the transport forgets
// the bytes of the old script.  nullptr unregisters.
void set_din_inertia_cb(void (*cb)(std::uint32_t sn, std::uint8_t din_number, std::uint8_t byte),
                        void (*reset)());

// Value a DOUT takes when the time of execute(method, t > 0) runs out (method 0 Switch, 1 SwitchOn,
// 2 SwitchOff; `before` = 0/1 state before the call): SwitchOn → 0 (CLU timer, base value CLROUT); Switch →
// `before` (module BLINK mode 2 toggles back); SwitchOff → 1 (module BLINK mode 0 switches off now and toggles
// once at the deadline, so the output comes on, Z-501).
int dout_return_value(int method, int before);

// Module time of Switch/SwitchOff with time `t` ms: the CLU sends `(t / 10) & 0xFFFFFF` in BLINK; the module
// toggles after that many 10 ms.  0 (t 1-9 ms or a multiple of 167772160 ms) = no deadline (permanent).
std::uint32_t dout_module_time_ms(std::uint32_t t);

// Injects the PSRAM allocator for DOUT/DIN per-slot arrays (Z-108, Z-117).
// Signature matches psram::allocate(bytes, name): PSRAM-first, logs on fallback.
// Must be called from src/ before register_plugin(); without it the arrays (slot count times sizeof(DoutTimer) /
// sizeof(DinState)) land in SRAM via std::calloc.
void set_io_allocator(void *(*allocate)(std::size_t bytes, const char *name));

// Sets the entries of the per-slot DOUT/DIN arrays from the board's object slot limit (clamped to
// 1..grenton::runtime::kVmSlotCap, the CLU bound).  Must be called before register_plugin(); later calls are ignored.
void set_io_slot_count(int slots);
// Entries of the per-slot DOUT/DIN arrays (kVmSlotCap until set_io_slot_count()).
int io_slot_count();

// Injects a one-shot warning log callback for allocation failures in register_plugin() (Z-117).
// Signature: warn(message) – called at most once when DOUT or DIN array allocation fails.
// lib/ cannot use LOGE/LOGW directly; this hook lets src/ log on its behalf.
// Must be called from src/ before register_plugin().  Pass nullptr to suppress.
void set_io_alloc_warn(void (*warn)(const char *msg));
// True when register_plugin() asked for the DOUT or DIN per-slot arrays and one of them could not be allocated
// (the objects run without timed returns or press timing).  Any task reads it after register_plugin().
bool io_alloc_failed();

// Applies a DIN port-input event (the module's level `value` of DIN `port_index` of module `sn`) like
// TFBus_2_0_ActionDIN + lDinClass_Isr: the TF-Bus gate drops a level equal to the stored masked bit (reset at
// every Lua load, button_timing::tfbus_din_gate); a different one is inverted for InputType != 0 and goes to the
// state-change report (button_timing::plan_state_change: Value, events, INITIALIZED).  edge_count (edges merged
// into the event) takes no part in the decision; the CLU has no such counter (Z-26, Z-21).
// Must be called from the grenton task while holding no external locks.
void apply_din_input(lua_State *state, std::uint32_t sn, std::uint8_t port_index, bool value,
                     std::uint8_t edge_count);

// RESET (0x07) of the IO_MODULE_DIN_8 module `sn` from port 24 `reset_tfbus`: its outputs go off (module deadlines
// dropped, the output callback with 0, Value follows on the next tick like a module report) and its DIN objects get
// level 0 and then their last level again.  Grenton task, no external locks.
void reset_module(lua_State *state, std::uint32_t sn);

// Runs the DOUT SwitchOn CLU timer returns and the Switch/SwitchOff module deadlines (ms resolution) due at
// `now_ms`.  Grenton task, every loop pass.
void poll_outputs(lua_State *state, std::uint32_t now_ms);

// Ms until the first DOUT SwitchOn return or module deadline (0 = due now); UINT32_MAX when none is
// armed.  Grenton task.
std::uint32_t outputs_left_ms(lua_State *state, std::uint32_t now_ms);

} // namespace modules_objects::io_din8

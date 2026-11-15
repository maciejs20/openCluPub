#pragma once

// Purpose: CLU behaviour of the IO_MODULE_DIN_8 element objects DOUT (class 4, lDoutClass) and DIN (class 3,
// lDinClass, also the DIN of DIGITAL_INPUT_MINI_FM), without Lua: output switching with the timed returns, the module
// report of the output on the next tick, the TF-Bus DIN gate, InputType, the press timing of
// lib/modules/button_timing, Inertion and the module RESET.  Both engines drive it through a FeatureHost; the
// feature values stay in the engine (Value, HoldDelay, ...), the per-slot timing state lives here.
// The CLU sources of every rule are in the comments of io8.cpp.
//
// Threads: the grenton task only (and a native test).  Invariants: the per-slot arrays are allocated once by
// allocate() and only cleared afterwards (reset_state at every project load); the work path never allocates.

#include "feature_host.h"

#include <cstddef>
#include <cstdint>

namespace module_logic::io8
{

// Class numbers of the elements (module_2_0_IO_MODULE_DIN_8_fv02_02.h).
constexpr int kDinClass = 3;
constexpr int kDoutClass = 4;
// Element numbers a module of this kind can have (IO_MODULE_DIN_8: DIN and DOUT 0-7).
constexpr std::uint8_t kModuleElements = 8;

// Feature 0 = Value of both DIN and DOUT.
constexpr int kValue = 0;
// DIN features (XML indexes) and the hidden InputType (lDinClass_input_type N:112623).
constexpr int kFeatInertion = 1;
constexpr int kFeatHoldDelay = 2;
constexpr int kFeatHoldInterval = 3;
constexpr int kFeatInputType = 7;
// DOUT events (kFw0Obj0Events order) and the hidden OnOverload (L_DOUT_EVENT_VECTOR_ONOVERLOAD).
constexpr int kDoutOnValueChange = 0;
constexpr int kDoutOnSwitchOn = 1;
constexpr int kDoutOnSwitchOff = 2;
constexpr int kDoutOnOverload = 3;
// Hidden DOUT features (lDoutClass_Properties, dump 0x206d8) and methods (lDoutClass_Methods 3, 4).
constexpr int kFeatVoltageType = 3;
constexpr int kFeatVoltageValue = 4;
constexpr int kFeatPower = 5;
constexpr int kFeatOverload = 7;
constexpr int kFeatFrequency = 8;
constexpr int kMethodSwitch = 0;
constexpr int kMethodSwitchOn = 1;
constexpr int kMethodSwitchOff = 2;
constexpr int kMethodSetVoltageType = 3;
constexpr int kMethodSetVoltageValue = 4;
// CLU object (class 0) features read by DOUT: VoltageFrequency 20, DefaultVoltageValue 21 (CLU XML).
constexpr int kCluVoltageFrequency = 20;
constexpr int kCluDefaultVoltageValue = 21;

// --- Per-slot state and output hooks ---

// Injects the allocator of the per-slot arrays (psram::allocate(bytes, name) on the firmware); without it std::calloc.
void set_allocator(void *(*allocate)(std::size_t bytes, const char *name));
// Sets the entries of the per-slot arrays (clamped to 1..grenton::runtime::kVmSlotCap); ignored after allocate().
void set_slot_count(int slots);
// Entries of the per-slot arrays (kVmSlotCap until set_slot_count()).
int slot_count();
// Injects the one-shot warning of an allocation failure in allocate(); nullptr suppresses it.
void set_alloc_warn(void (*warn)(const char *msg));
// Allocates the DOUT and DIN per-slot arrays once (later calls keep them); a failure is warned once and the objects
// work without timed returns or press timing.
void allocate();
// True when allocate() ran and one of the arrays is missing.
bool alloc_failed();

// Output of every DOUT write reaching the module: cb(sn, number, level 0/1), also for an equal level.
void set_output_cb(void (*cb)(std::uint32_t sn, std::uint8_t number, std::int32_t level));
// Inertion byte of every DIN Inertion set: cb(sn, number, byte), also for an equal value; `reset` runs at every
// project load (the module forgets the bytes of the old project).
void set_inertia_cb(void (*cb)(std::uint32_t sn, std::uint8_t number, std::uint8_t byte), void (*reset)());

// Clears every per-slot state (a new project puts other objects under the same slots) and calls the Inertion reset.
void reset_state();

// One CLU timer step (kLuaTimerStepMs): the DOUT module reports waiting since the last step and the DIN press
// counters with OnHold.
void tick(FeatureHost &host);

// --- DOUT ---

// Value a DOUT takes when the time of execute(method, t > 0) runs out (method 0 Switch, 1 SwitchOn, 2 SwitchOff;
// `before` = 0/1 state before the call): SwitchOn → 0, Switch → `before`, SwitchOff → 1 (Z-501).
int dout_return_value(int method, int before);
// Module time of Switch/SwitchOff with time `t` ms: `((t / 10) & 0xFFFFFF) * 10`; 0 = no deadline (permanent).
std::uint32_t dout_module_time_ms(std::uint32_t t);
// True for the DOUT features that are numbers (float) from the start (VoltageValue, Power, Overload); the others
// start as integers 0.
bool dout_number_feature(int feature);
// Value write (feature 0) with the requested number: the pending return is cancelled and the output driven on for a
// value above 0, off otherwise.  slot < 0 changes nothing.
void dout_write_value(FeatureHost &host, int slot, double requested);
// Control function (a Thermostat bound to the output): as dout_write_value with a float.
void dout_control(FeatureHost &host, int slot, float value);
// Switch (0), SwitchOn (1), SwitchOff (2) with `time_ms` (0 = permanent); other methods change nothing.
void dout_execute(FeatureHost &host, int slot, int method, std::uint32_t time_ms);
// SetVoltageType: AC 0 / DC 1 kept, anything else SIGNAL 2.
void dout_set_voltage_type(FeatureHost &host, int slot, std::uint32_t value);
// SetVoltageValue: 0 takes the CLU DefaultVoltageValue.
void dout_set_voltage_value(FeatureHost &host, int slot, float value);
// Overload set: stored as the getter returns it; OnOverload when the power (always 0) is above it.
void dout_set_overload(FeatureHost &host, int slot, double value);
// Frequency getter: the CLU VoltageFrequency as an integer.
std::int64_t dout_frequency(FeatureHost &host);
// Runs the SwitchOn CLU timer returns (ms) and the Switch/SwitchOff module deadlines due at `now_ms` (every loop
// pass).
void poll_outputs(FeatureHost &host, std::uint32_t now_ms);
// Ms until the first SwitchOn CLU timer return or Switch/SwitchOff module deadline (0 = due now);
// UINT32_MAX when none is armed.
std::uint32_t outputs_left_ms(std::uint32_t now_ms);

// --- DIN ---

// Start value of DIN feature `feature` (HoldDelay 1000, HoldInterval 500, F-70); false = it starts at 0.
bool din_start_value(int feature, double &value);
// Marks `slot` as a DIN of the current project (its press counter runs in tick()).
void din_construct(int slot);
// Inertion set with the number `value`: stored as uint32 and its module byte sent through the Inertion callback.
void din_set_inertion(FeatureHost &host, int slot, double value);
// InputType set: stored; 1 inverts the stored masked bit.
void din_set_input_type(FeatureHost &host, int slot, std::int64_t type);
// A module level of DIN `number` of module `sn`: TF-Bus gate, InputType, state-change report with its events.
void apply_din_input(FeatureHost &host, std::uint32_t sn, std::uint8_t number, bool value);

// RESET (0x07) of module `sn`: outputs off without deadlines, every DIN gets level 0 and then its last level again.
void reset_module(FeatureHost &host, std::uint32_t sn);

} // namespace module_logic::io8

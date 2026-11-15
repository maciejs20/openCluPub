#pragma once

// Module filter of one ESP32 input channel bound to a DIN of IO_MODULE_DIN_8 or DIGITAL_INPUT_MINI_FM (S3 of the
// module emulation): the module Inertion filter (lib/modules/din_module_filter) plus the decisions around it that
// the cluplug task makes – power-up reset with the module (CLU restart = Lua unload, A-1), the Inertion byte the
// CLU sent (every send applied once, also an equal byte), the level offered once after a Lua load (the CLU start
// asks every module for its full input mask, FORCEASK) and the levels to post to the DIN after that (each change
// of the filter output).
//
// Pure logic: the caller (cluplug task) owns the object; not thread-safe.

#include <cstdint>

#include "din_module_filter.h"

namespace plugins
{

struct DinChannelFilter
{
  din_module_filter::ModuleFilter filter;
  // Inertion send counter applied last (grenton::devices::OutputModule::inertia_seq; 0 = none since the reset).
  uint8_t last_seq = 0;
  // Level posted to the DIN last; `posted_valid` false = the next sample posts the output (offer after a load).
  bool posted = false;
  bool posted_valid = false;
};

// Filter kind of the DIN of module type `module_type` (module list type name): IO_MODULE_DIN_8 → Io8,
// DIGITAL_INPUT_MINI_FM → DigitalInFm (the DIGITAL_IN_FM 1.1.4 stand-in, Z-505).  false for any other type (no
// module filter).
bool din_filter_kind(const char *module_type, din_module_filter::FilterKind &out);

// New binding (or a module type change): the module's power-up state on the `sample_ms` pin sample grid, nothing
// applied, the level offered.
void din_filter_bind(DinChannelFilter &f, din_module_filter::FilterKind kind, uint8_t sample_ms);
// Lua unloaded (CLU restart resets the modules): power-up state and no Inertion applied.
void din_filter_lua_unloaded(DinChannelFilter &f);
// Lua loaded: the current output is offered with the next sample (the CLU start reads every module input).
void din_filter_lua_loaded(DinChannelFilter &f);
// Inertion byte `byte` with send counter `seq` from the snapshot: applied when the counter changed and is not 0.
// Returns true when it was applied.
bool din_filter_inertia(DinChannelFilter &f, uint8_t byte, uint8_t seq);
// One sample `level` (after inversion / threshold).  Returns true with `post_level` when the DIN has to get a level
// (the filter output changed since the last post, or an offer is due).
bool din_filter_sample(DinChannelFilter &f, bool level, bool &post_level);

} // namespace plugins

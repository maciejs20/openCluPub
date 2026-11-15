#pragma once

// Purpose: the local measurement context of the Statistics / StatisticsPulse objects (classes 47 / 48) of CLU
// 5.15.24 without Lua (lmeasure_* img 0xc0f8e-0xc1d10, decompiled N:142630-143560): the StatisticState, the type and
// subtype of every state, the unit, the load and the accepted-value engine (feed) whose result decides whether a Value
// set changes Value and raises OnValueChange.  The accumulators are kept like the CLU but only the Grenton cloud reads
// them (not emulated, A-6 / A-21).  The context exists only while the global "statistics locked" byte is 0, which is
// the case without a cloud session (H-7); the panel always has it.
// Pure functions; the plugin (statistics.cpp) calls them from the grenton task.

#include <cstdint>

namespace clu_objects::statistics
{

// States 0..10 of StatisticState (one type slot each) and the default type 21 (none).
inline constexpr std::uint8_t kStates = 11;
inline constexpr std::uint8_t kDefaultType = 21;

// One measurement context (0x54 bytes on the CLU) with the defaults of the construct (img 0xc4704).
struct Measure
{
  std::uint8_t state = 0;
  std::uint8_t type[kStates] = {kDefaultType, kDefaultType, kDefaultType, kDefaultType, kDefaultType, kDefaultType,
                                kDefaultType, kDefaultType, kDefaultType, kDefaultType, kDefaultType};
  std::uint8_t subtype[kStates] = {};
  std::uint8_t unit = 7;
  std::uint32_t time_ms = 0;
  float last = 0.0f;
  float load = 0.0f;
  float acc = 0.0f;
  std::uint16_t count = 0;
  bool first = false;
};

// FUN_000c12d6 / c10b4 / c1230 / c127a: offers value `v` (and `v2` to the state-3 path) at `now_ms`; true when the
// value is accepted.  A clamp of the binary and meter types writes the stored value to `*out` (when not null).
bool feed(Measure &m, float v, float v2, float *out, std::uint32_t now_ms);

// StatisticState set (lmeasure_stastistic_state + FUN_000a694c): the low byte of the integer, 0..10 stored; then the
// unit of the state and the fixed types of states 1, 9 and 10.
void set_state(Measure &m, std::int64_t value);

// Load set (FUN_000c1b24): a negative load is stored as 0.0.
void set_load(Measure &m, float value);

// Type set of slot `slot` (FUN_000a6846): only 0..21 is stored.
void set_type(Measure &m, std::uint8_t slot, std::int64_t value);
// Subtype set of slot `slot` (FUN_000a689c): only 0..4 is stored.
void set_subtype(Measure &m, std::uint8_t slot, std::int64_t value);

// Type and subtype of the current state (FUN_000c1bfc / c1c48).
std::uint8_t current_type(const Measure &m);
std::uint8_t current_subtype(const Measure &m);

// Value of StatisticsPulse (FUN_000c1cb4): state 2 -> count x load, state 10 -> count, other states 0.0.
float pulse_value(const Measure &m);

} // namespace clu_objects::statistics

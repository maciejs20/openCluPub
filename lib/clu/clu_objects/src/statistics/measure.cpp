// Purpose: the measurement context of the Statistics objects (see measure.h), written from the behaviour of the
// lmeasure functions of CLU 5.15.24 (FUN_000c10b4, c1230, c127a, c12d6, c1b24, c1b50, c1bce, c1c1a, c1cb4, a6916).

#include "statistics/measure.h"

namespace clu_objects::statistics
{
namespace
{

// Type limits of the setters (FUN_000a6846: 0 <= v < 22; FUN_000a689c: 0 <= v < 5).
constexpr std::int64_t kTypeLimit = 22;
constexpr std::int64_t kSubtypeLimit = 5;
// The binary type clamps at 1.0000001 (DAT_000c14f4).
constexpr float kBinaryHigh = 1.0000001f;
// Unit of a state (table img 0x22570, {state, unit} pairs; state 3 has none and keeps the unit).
constexpr std::uint8_t kUnitMap[][2] = {{0, 7}, {1, 1}, {2, 1}, {4, 0}, {5, 2},
                                        {6, 3}, {7, 4}, {8, 5}, {9, 6}, {10, 6}};
// Types fixed by every StatisticState set (FUN_000a694c: c1bce(item, 10, 1), (18, 9), (19, 10)).
constexpr std::uint8_t kFixedTypes[][2] = {{1, 10}, {9, 18}, {10, 19}};

// Time since the context time base in seconds (FUN_000c0fe8), and the base moved to now.
float take_elapsed(Measure &m, std::uint32_t now_ms)
{
  const float seconds = static_cast<float>(now_ms - m.time_ms) / 1000.0f;
  m.time_ms = now_ms;
  return seconds;
}

// A negative value is stored as 0.0 and written back through `out`.
float clamp_negative(float v, float *out)
{
  if (v < 0.0f)
  {
    if (out != nullptr)
    {
      *out = 0.0f;
    }
    return 0.0f;
  }
  return v;
}

// Accumulating types (0..9, 15, 18).
bool accumulate(Measure &m, float v)
{
  m.first = true;
  m.acc += v;
  m.count = static_cast<std::uint16_t>(m.count + 1);
  m.last = v;
  return true;
}

// Binary type 10: time-weighted, clamped to 0..1.
bool binary(Measure &m, float v, float *out, std::uint32_t now_ms)
{
  m.first = true;
  m.acc += take_elapsed(m, now_ms);
  if (v < 0.0f)
  {
    v = clamp_negative(v, out);
  }
  else if (v >= kBinaryHigh)
  {
    v = 1.0f;
    if (out != nullptr)
    {
      *out = 1.0f;
    }
  }
  m.last = v;
  return true;
}

// Types 13 and 14: the first value, else the lowest value so far; always accepted.
bool minimum(Measure &m, float v, float *out)
{
  v = clamp_negative(v, out);
  if (!m.first)
  {
    m.first = true;
    m.last = v;
    m.acc = v;
    return true;
  }
  if (v < m.last)
  {
    m.last = v;
  }
  m.acc = v;
  return true;
}

// Meter types 11, 12, 20: the first value, then only a value above the highest so far is accepted.
bool meter(Measure &m, float v, float *out)
{
  v = clamp_negative(v, out);
  if (!m.first)
  {
    m.first = true;
    m.last = v;
    m.acc = v;
    return true;
  }
  if (m.acc < v)
  {
    m.acc = v;
    return true;
  }
  return false;
}

// FUN_000c10b4: the path of the current type.
bool type_path(Measure &m, float v, float *out, std::uint32_t now_ms)
{
  const std::uint8_t t = current_type(m);
  if (t < 10 || t == 15 || t == 18)
  {
    return accumulate(m, v);
  }
  if (t == 10)
  {
    return binary(m, v, out, now_ms);
  }
  if (t == 13 || t == 14)
  {
    return minimum(m, v, out);
  }
  if (t == 11 || t == 12 || t == 20)
  {
    return meter(m, v, out);
  }
  return false;
}

// FUN_000c1230 (states 2 and 10): pulse types count a value of at least 1.0.
bool pulse_path(Measure &m, float v)
{
  const std::uint8_t t = current_type(m);
  if (t != 10 && t != 16 && t != 17 && t != 19)
  {
    return false;
  }
  if (v >= 1.0f)
  {
    m.first = true;
    m.count = static_cast<std::uint16_t>(m.count + 1);
  }
  return true;
}

// FUN_000c127a (state 3): only the binary type, time-weighted with the second value.
bool state3_path(Measure &m, float v2, std::uint32_t now_ms)
{
  if (current_type(m) != 10)
  {
    return false;
  }
  m.first = true;
  m.acc += take_elapsed(m, now_ms);
  m.last = v2;
  return true;
}

} // namespace

// FUN_000c12d6: 0 refused; 1 and 4..9 the type path; 2 and 10 the pulse path; 3 the state-3 path; others refused.
bool feed(Measure &m, float v, float v2, float *out, std::uint32_t now_ms)
{
  const std::uint8_t s = m.state;
  if (s == 1 || (s >= 4 && s <= 9))
  {
    return type_path(m, v, out, now_ms);
  }
  if (s == 2 || s == 10)
  {
    return pulse_path(m, v);
  }
  if (s == 3)
  {
    return state3_path(m, v2, now_ms);
  }
  return false;
}

// StatisticState set.
void set_state(Measure &m, std::int64_t value)
{
  const auto byte = static_cast<std::uint8_t>(static_cast<std::uint64_t>(value) & 0xffu);
  if (byte < kStates)
  {
    m.state = byte;
  }
  for (const auto &pair : kUnitMap)
  {
    if (pair[0] == m.state)
    {
      m.unit = pair[1];
      break;
    }
  }
  for (const auto &pair : kFixedTypes)
  {
    m.type[pair[0]] = pair[1];
  }
}

// Load set.
void set_load(Measure &m, float value)
{
  m.load = value < 0.0f ? 0.0f : value;
}

// Type set.
void set_type(Measure &m, std::uint8_t slot, std::int64_t value)
{
  if (slot < kStates && value >= 0 && value < kTypeLimit)
  {
    m.type[slot] = static_cast<std::uint8_t>(value);
  }
}

// Subtype set.
void set_subtype(Measure &m, std::uint8_t slot, std::int64_t value)
{
  if (slot < kStates && value >= 0 && value < kSubtypeLimit)
  {
    m.subtype[slot] = static_cast<std::uint8_t>(value);
  }
}

// Type of the current state.
std::uint8_t current_type(const Measure &m)
{
  return m.type[m.state];
}

// Subtype of the current state.
std::uint8_t current_subtype(const Measure &m)
{
  return m.subtype[m.state];
}

// Pulse value.
float pulse_value(const Measure &m)
{
  if (m.state == 2)
  {
    return static_cast<float>(m.count) * m.load;
  }
  if (m.state == 10)
  {
    return static_cast<float>(m.count);
  }
  return 0.0f;
}

} // namespace clu_objects::statistics

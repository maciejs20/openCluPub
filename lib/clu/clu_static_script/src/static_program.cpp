// Program of the static engine (static_program.h): reset, the counting / fill layout of the action pool, anomaly
// list, object and variable lookup, the event slots and the user.lua anomaly.  The record bytes are
// action_record.cpp.  Pure logic on the caller's tables; called by the parsers and the loader of the executor.

#include "static_program.h"

#include <cstring>

namespace grenton::static_script
{
namespace
{

// A count as a pool size; false when it exceeds 65535.
bool fits16(std::uint32_t n, std::uint16_t &out)
{
  out = static_cast<std::uint16_t>(n);
  return n <= 0xFFFFu;
}

// String buffer bytes of variable `v` after the counting parse (operator 2026-10-19, P-45): none for a number or
// boolean variable (setVar converts every value) or one no string literal is stored into (it grows when a string
// comes), else the longest literal of the project with its NUL rounded up to the program's step, at most its bound.
std::uint32_t buffer_bytes(const Program &p, const Variable &v)
{
  if (!may_hold_text(v.type) || v.text_cap == 0)
  {
    return 0;
  }
  return text_buffer_bytes(v.text_cap, p.var_text_step, p.var_text_max);
}

} // namespace

// Starts an empty program on the caller's tables.
void reset(Program &p, Tables t)
{
  const std::uint16_t step = p.var_text_step;
  const std::uint16_t max = p.var_text_max;
  p = Program{};
  p.t = t;
  p.var_text_step = step;
  p.var_text_max = max;
}

// Sizes of a counting parse: references, load list, records, variable buffers and anomalies.
PoolSizes pool_sizes(const Program &p)
{
  PoolSizes s;
  std::uint32_t text = 0;
  for (std::uint16_t i = 0; i < p.vars; ++i)
  {
    text += buffer_bytes(p, p.t.vars[i]);
  }
  std::uint32_t refs = 0;
  for (std::uint16_t i = 0; i < p.objects; ++i)
  {
    refs += static_cast<std::uint32_t>(p.t.objects[i].events) * kSlotsPerEvent;
  }
  std::uint32_t anomalies = 0;
  for (const std::uint16_t c : p.kind_counts)
  {
    anomalies += c;
  }
  s.loads = p.loads;
  s.fits = fits16(refs, s.refs) && fits16(p.record_peak, s.record_bytes) && fits16(text, s.var_text) &&
           fits16(anomalies, s.anomalies);
  return s;
}

// The fill parse: slots and variable buffers laid out on the entries of the names block, then a program from scratch
// on both blocks (the fill parse declares every object and variable again at the same index).
void prepare_fill(Program &p, const Tables &t)
{
  Tables merged = t;
  merged.objects = p.t.objects;
  merged.object_cap = p.t.object_cap;
  merged.vars = p.t.vars;
  merged.var_cap = p.t.var_cap;
  merged.names = p.t.names;
  merged.names_cap = p.t.names_cap;
  std::uint32_t ref = 0;
  for (std::uint16_t i = 0; i < p.objects; ++i)
  {
    Object &o = p.t.objects[i];
    o.slots = o.events > 0 ? static_cast<std::uint16_t>(ref) : kNone;
    ref += static_cast<std::uint32_t>(o.events) * kSlotsPerEvent;
  }
  for (std::uint32_t r = 0; r < ref && r < t.ref_cap; ++r)
  {
    t.refs[r] = kNone;
  }
  std::uint32_t text = 0;
  for (std::uint16_t i = 0; i < p.vars; ++i)
  {
    Variable &v = p.t.vars[i];
    const std::uint32_t bytes = buffer_bytes(p, v);
    v.text = bytes > 0 ? static_cast<std::uint16_t>(text) : kNone;
    v.text_cap = static_cast<std::uint16_t>(bytes);
    text += bytes;
  }
  const std::uint16_t step = p.var_text_step;
  const std::uint16_t max = p.var_text_max;
  p = Program{};
  p.t = merged;
  p.var_text_step = step;
  p.var_text_max = max;
  p.refs = ref;
  p.var_text = text;
  p.fill = true;
}

// `need` rounded up to `step` (0: unrounded), at most `max` (0: no bound).
std::uint16_t text_buffer_bytes(std::size_t need, std::uint16_t step, std::uint16_t max)
{
  std::size_t n = step > 0 ? (need + step - 1u) / step * step : need;
  if (max > 0 && n > max)
  {
    n = max;
  }
  return static_cast<std::uint16_t>(n < 0xFFFFu ? n : 0xFFFFu);
}

// The OM type texts, by VarType.
std::string_view var_type_name(VarType type)
{
  switch (type)
  {
  case VarType::String:
    return "string";
  case VarType::Number:
    return "number";
  case VarType::Boolean:
    return "boolean";
  case VarType::TimeStamp:
    return "time_stamp";
  case VarType::Table:
    return "table";
  case VarType::Other:
    return "other";
  default:
    return {};
  }
}

// The VarType whose text is `text`.
bool var_type_of(std::string_view text, VarType &out)
{
  for (const VarType t : {VarType::String, VarType::Number, VarType::Boolean, VarType::TimeStamp, VarType::Table,
                          VarType::Other})
  {
    if (var_type_name(t) == text)
    {
      out = t;
      return true;
    }
  }
  return false;
}

// Line number as stored in a table entry: saturated, so a line above 65535 never wraps to a small number.
std::uint16_t line16(std::uint32_t line)
{
  return line > 0xFFFFu ? static_cast<std::uint16_t>(0xFFFFu) : static_cast<std::uint16_t>(line);
}

// Adds one anomaly: the per-kind counter always (saturating), the list entry only while it has room.
void report(Program &p, File file, std::uint32_t line, AnomalyKind kind)
{
  std::uint16_t &count = p.kind_counts[static_cast<std::size_t>(kind)];
  if (count < 0xFFFFu)
  {
    ++count;
  }
  if (p.anomalies < p.t.anomaly_cap)
  {
    p.t.anomalies[p.anomalies++] = Anomaly{line16(line), kind, file};
  }
  else if (p.anomalies_dropped < 0xFFFFu)
  {
    ++p.anomalies_dropped;
  }
}

// Index of the object called `name`, or kNone (linear: a LITE project has tens of objects).
std::uint16_t find_object(const Program &p, std::string_view name)
{
  for (std::uint16_t i = 0; i < p.objects; ++i)
  {
    if (name == p.t.objects[i].name)
    {
      return i;
    }
  }
  return kNone;
}

// Index of the variable called `name`, or kNone (linear: the production project has 23).
std::uint16_t find_variable(const Program &p, std::string_view name)
{
  for (std::uint16_t i = 0; i < p.vars; ++i)
  {
    if (variable_name(p, i) == name)
    {
      return i;
    }
  }
  return kNone;
}

// Name of a variable in the names text.
std::string_view variable_name(const Program &p, std::uint16_t index)
{
  if (index >= p.vars || p.t.names == nullptr)
  {
    return {};
  }
  const Variable &v = p.t.vars[index];
  return std::string_view(p.t.names + v.name, v.name_len);
}

// Only the "number" and "boolean" conversions of setVar exclude a string.
bool may_hold_text(VarType type)
{
  return type != VarType::Number && type != VarType::Boolean;
}

// Reference of one slot: the object's events, then the event, then the slot.
std::uint16_t slot_ref(const Program &p, std::uint16_t object, std::uint8_t event, std::uint8_t k)
{
  if (object >= p.objects || k >= kSlotsPerEvent || p.t.refs == nullptr)
  {
    return kNone;
  }
  const Object &o = p.t.objects[object];
  if (o.slots == kNone || event >= o.events)
  {
    return kNone;
  }
  const std::uint32_t at = static_cast<std::uint32_t>(o.slots) + static_cast<std::uint32_t>(event) * kSlotsPerEvent + k;
  return at < p.t.ref_cap ? p.t.refs[at] : kNone;
}

// The record at `pos.offset` (inside the fourth slot's run) or the next slot's record; the run goes on while the
// records are marked `more`.
bool next_action(const Program &p, std::uint16_t object, std::uint8_t event, BodyPos &pos, Action &out)
{
  const bool in_run = pos.offset != kNone;
  std::uint16_t at = pos.offset;
  if (!in_run)
  {
    at = pos.slot < kSlotsPerEvent ? slot_ref(p, object, event, pos.slot) : kNone;
    if (at == kNone)
    {
      pos.slot = kSlotsPerEvent;
      return false;
    }
  }
  bool more = false;
  std::uint16_t next = 0;
  if (!decode_action(p, at, out, more, next))
  {
    pos = BodyPos{kSlotsPerEvent, kNone};
    return false;
  }
  pos.offset = more ? next : kNone;
  if (!more)
  {
    pos.slot = in_run ? kSlotsPerEvent : static_cast<std::uint8_t>(pos.slot + 1);
  }
  return true;
}

// Walks the body once.
std::uint16_t body_length(const Program &p, std::uint16_t object, std::uint8_t event)
{
  BodyPos pos;
  Action a;
  std::uint16_t n = 0;
  while (next_action(p, object, event, pos, a))
  {
    ++n;
  }
  return n;
}

// One UserScript anomaly at the `require "user"` line when user.lua has statements; at most once per program.
void note_user_script(Program &p, bool user_has_statements)
{
  if (p.user_noted)
  {
    return;
  }
  p.user_noted = true;
  if (user_has_statements && p.user_line != 0)
  {
    report(p, File::Main, p.user_line, AnomalyKind::UserScript);
  }
}

// Anomalies of one kind.
std::uint16_t count_of(const Program &p, AnomalyKind kind)
{
  return p.kind_counts[static_cast<std::size_t>(kind)];
}

// One id per AnomalyKind, in the enum order (static_assert below).
const char *anomaly_kind_name(AnomalyKind kind)
{
  static constexpr const char *kNames[] = {"user_call",      "unsupported",   "line_too_long", "table_full",
                                           "unknown_object", "user_variable", "virtual_object", "name_too_long",
                                           "missing",        "user_script",   "missing_file",  "module_type"};
  static_assert(sizeof kNames / sizeof kNames[0] == kAnomalyKinds, "one name per anomaly kind");
  const auto i = static_cast<std::size_t>(kind);
  return i < kAnomalyKinds ? kNames[i] : "unsupported";
}

// One id per File.
const char *file_name(File file)
{
  switch (file)
  {
  case File::Main:
    return "main";
  case File::User:
    return "user";
  default:
    return "om";
  }
}

} // namespace grenton::static_script

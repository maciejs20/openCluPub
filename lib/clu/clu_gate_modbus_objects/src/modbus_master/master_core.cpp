// Purpose: object logic shared by the GATE ModbusRTU (203) and ModbusClient (205) objects (see master_core.h): value
// state, getters and setters by ModbusRTU feature index, start and end of a transfer.
// Only from the grenton task (and the main thread of a native test).

// <climits> before lua.hpp: ESP <limits.h> is missing LLONG_MAX which Lua 5.3 requires.
#include <climits>

#include "lua.hpp"

#include "modbus_master/master_core.h"

#include "class_catalog.h"

#include <cmath>
#include <cstdlib>

namespace gate_objects::master
{
namespace
{

// Raises the events of a finished transfer of `slot` in their order (rtu::finish_events).
void raise_events(lua_State *state, int slot, const rtu::Events &e)
{
  if (e.error)
  {
    grenton::runtime::raise_event(state, slot, rtu::kOnError);
  }
  if (e.change)
  {
    grenton::runtime::raise_event(state, slot, rtu::kOnValueChange);
  }
  if (e.read)
  {
    grenton::runtime::raise_event(state, slot, rtu::kOnValueRead);
  }
  if (e.written)
  {
    grenton::runtime::raise_event(state, slot, rtu::kOnValueWritten);
  }
}

// Value InitialValue gives (a decimal text); false when it is not a number.
bool initial_number(const rtu::Config &c, double &out)
{
  char *end = nullptr;
  out = std::strtod(c.initial_value, &end);
  return end != c.initial_value && *end == '\0';
}

} // namespace

// Whole values below 2^53 as integers.
void push_number(lua_State *state, double v)
{
  constexpr double kIntLimit = 9007199254740992.0; // 2^53: every whole double below is exact
  if (std::floor(v) == v && std::fabs(v) < kIntLimit)
  {
    lua_pushinteger(state, static_cast<lua_Integer>(v));
    return;
  }
  lua_pushnumber(state, static_cast<lua_Number>(v));
}

// InitialRead, Read and Poll read; the rest write.
bool is_read(rtu::Action a)
{
  return a == rtu::Action::InitialRead || a == rtu::Action::Read || a == rtu::Action::Poll;
}

// State features first, then the configuration through rtu::get_number.
int push_feature(lua_State *state, const State &o, int index)
{
  double number = 0;
  if (index == rtu::kInitialValue)
  {
    return -1;
  }
  if (index == rtu::kDivisor)
  {
    lua_pushstring(state, rtu::divisor_reads_zero(o.config) ? "0" : o.config.divisor);
  }
  else if (index == rtu::kValue || index == rtu::kRawValue)
  {
    push_number(state, index == rtu::kValue ? o.value : o.raw);
  }
  else if (index == rtu::kIsValueValid)
  {
    // The XML declares IsValueValid as a number (unit bool), like the host's numeric cells.
    lua_pushinteger(state, o.valid ? 1 : 0);
  }
  else if (index == rtu::kErrorCode)
  {
    lua_pushinteger(state, o.error);
  }
  else if (rtu::get_number(o.config, index, number))
  {
    push_number(state, number);
  }
  else
  {
    return -1;
  }
  return 1;
}

// Texts through rtu::set_text, numbers through rtu::set_number.
int write_feature(lua_State *state, State &o, int index)
{
  if (index > rtu::kInitialValue)
  {
    return -1;
  }
  if (index == rtu::kDivisor || index == rtu::kInitialValue)
  {
    rtu::set_text(o.config, index, luaL_checkstring(state, 3));
  }
  else if (rtu::set_number(o.config, index, static_cast<double>(luaL_checknumber(state, 3))) &&
           index == rtu::kRefreshInterval)
  {
    o.pending.polled = true;
    o.pending.last_poll_ms = grenton::runtime::host_now(state);
  }
  lua_pushnil(state);
  return 1;
}

// The initial transfer also starts the poll period.
void take_pending(rtu::Pending &p, rtu::Action a, std::uint32_t now_ms)
{
  switch (a)
  {
  case rtu::Action::InitialRead:
  case rtu::Action::InitialWrite:
    p.initial = false;
    p.polled = true;
    p.last_poll_ms = now_ms;
    break;
  case rtu::Action::Write:
    p.write = false;
    break;
  case rtu::Action::Read:
    p.read = false;
    break;
  case rtu::Action::Poll:
  default:
    p.polled = true;
    p.last_poll_ms = now_ms;
    break;
  }
}

// A poll put back is due at once (never polled).
void restore_pending(rtu::Pending &p, rtu::Action a)
{
  if (a == rtu::Action::InitialRead || a == rtu::Action::InitialWrite)
  {
    p.initial = true;
  }
  else if (a == rtu::Action::Write)
  {
    p.write = true;
  }
  else if (a == rtu::Action::Read)
  {
    p.read = true;
  }
  else
  {
    p.polled = false;
  }
}

// Reads from the configuration; writes of WriteValue's value or of InitialValue (a number text).  With `any_unit`
// the request is built for unit 1 (the RTU builder takes the RTU units only) and then given the real unit id.
bool build(const State &o, rtu::Action a, modbus_rtu::Request &req, rtu::Decoded &after, bool any_unit)
{
  rtu::Config c = o.config;
  c.device = any_unit ? 1 : o.config.device;
  bool built = false;
  if (is_read(a))
  {
    built = rtu::build_read(c, req);
  }
  else
  {
    double v = o.write_value;
    if (a == rtu::Action::InitialWrite && !initial_number(c, v))
    {
      return false;
    }
    built = !std::isnan(v) && rtu::build_write(c, v, o.raw_word, req, after);
  }
  req.unit = o.config.device;
  return built;
}

// Success takes the new state (a change or the first valid value fires OnValueChange); a failed read clears
// IsValueValid.
void complete(lua_State *state, int slot, State &o, rtu::Action a, std::int16_t code, const rtu::Decoded &got)
{
  const bool ok = code == rtu::kErrNone;
  bool changed = false;
  if (ok)
  {
    changed = !o.valid || o.value != got.value;
    o.value = got.value;
    o.raw = got.raw;
    o.raw_word = got.raw_word;
    o.valid = true;
  }
  else if (is_read(a))
  {
    o.valid = false;
  }
  o.error = code;
  raise_events(state, slot, rtu::finish_events(a, ok, changed));
}

// The code first; a successful read is decoded (an unusable format ends with -6).
void finish(lua_State *state, int slot, State &o, rtu::Action a, const modbus_rtu::Result &result,
            const rtu::Decoded &after)
{
  rtu::Decoded got = after;
  std::int16_t code = rtu::error_code(result.error, result.response.raw_exception);
  if (code == rtu::kErrNone && is_read(a) && !rtu::decode_read(o.config, result.response, got))
  {
    code = rtu::kErrInvalidState;
  }
  complete(state, slot, o, a, code, got);
}

} // namespace gate_objects::master

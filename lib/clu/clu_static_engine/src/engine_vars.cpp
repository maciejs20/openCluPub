// User variables and the Storage object of the static engine (static_engine.h; operator decision 2 of 2026-10-19):
// the globals om.lua declares (`x = 0 -- number`, `_type["x"] = "number"`, Z-740) with their values, read by getVar
// and the bare name, written by the declaration (raw) and by the OM helper setVar with the conversion of its _type
// (tostring, tonumber, toboolean of om.lua 795-826); and the Storage object (class 44) over the shared store of
// clu_engine_core storage_store.h like clu_objects storage.cpp: Set / Get / Delete / Erase / RegisterFeature /
// RegisterObjectFeature with their events, Keys and UsedSpace, a registered variable restored from its box and stored
// by the poll of every CLU poll tick (the CLU keeps it over a restart), with the overflow telnet lines.
// Grenton task only.

#include "static_engine.h"

#include <cstdio>
#include <cstring>
#include <new>

#include "lua_args.h"
#include "storage_space.h"
#include "storage_store.h"

namespace grenton::static_engine
{
namespace
{

namespace store = grenton::runtime::storage_store;
namespace space = grenton::runtime::storage_space;

// Storage methods (lStorage_Methods, clu_objects storage.cpp): 0 Set, 1 Get, 2 Delete, 3 Erase, 4 RegisterFeature,
// 5 RegisterObjectFeature; events 0 OnChange, 1 OnNotStored.
constexpr int kStorageSet = 0;
constexpr int kStorageGet = 1;
constexpr int kStorageDelete = 2;
constexpr int kStorageErase = 3;
constexpr int kStorageRegister = 4;
constexpr int kStorageOnChange = 0;
constexpr int kStorageNotStored = 1;

// Argument `i` of a call or nil (a missing argument reads as none, lua_isnoneornil).
const ss::Value &arg_at(const ss::Value *args, std::uint8_t argc, std::uint8_t i)
{
  static const ss::Value kNil{};
  return i < argc ? args[i] : kNil;
}

// A value in the bytes of the store (read_value of storage.cpp): Boolean 1 byte, Integer and Float 8 bytes, String
// its text; any other kind is none.  `scratch` holds the number bytes while `out` is used.
store::FeatureValue store_value(const ss::Value &v, std::uint64_t &scratch)
{
  store::FeatureValue out;
  switch (v.kind)
  {
  case ss::ArgKind::Boolean:
    scratch = v.integer != 0 ? 1u : 0u;
    out.kind = store::kKindBool;
    out.data = &scratch;
    out.len = 1;
    break;
  case ss::ArgKind::Integer:
    std::memcpy(&scratch, &v.integer, sizeof scratch);
    out.kind = store::kKindInteger;
    out.data = &scratch;
    out.len = sizeof scratch;
    break;
  case ss::ArgKind::Float:
    std::memcpy(&scratch, &v.number, sizeof scratch);
    out.kind = store::kKindNumber;
    out.data = &scratch;
    out.len = sizeof scratch;
    break;
  case ss::ArgKind::String:
    out.kind = store::kKindText;
    out.data = v.text.data();
    out.len = v.text.size();
    break;
  default:
    break;
  }
  return out;
}

// A box as a value (lStorage_GetValue: a text up to its first NUL).
ss::Value box_value(const store::Box &box)
{
  switch (box.kind)
  {
  case store::kKindBool:
    return bool_value(box.value()[0] != 0);
  case store::kKindText:
    return text_value(reinterpret_cast<const char *>(box.value()));
  case store::kKindNumber:
  {
    double d = 0;
    std::memcpy(&d, box.value(), sizeof d);
    return float_value(d);
  }
  case store::kKindInteger:
  {
    std::int64_t i = 0;
    std::memcpy(&i, box.value(), sizeof i);
    return int_value(i);
  }
  default:
    return nil_value();
  }
}

// toboolean of om.lua (795-812): booleans as they are, a number ~= 0, a string through tonumber (~= 0), "false"
// false, any other text true, nil false.
bool to_boolean(const ss::Value &v)
{
  switch (v.kind)
  {
  case ss::ArgKind::Boolean:
    return v.integer != 0;
  case ss::ArgKind::Integer:
    return v.integer != 0;
  case ss::ArgKind::Float:
    return v.number != 0;
  case ss::ArgKind::String:
  {
    const ss::Value n = to_number(v);
    if (n.kind == ss::ArgKind::Integer)
    {
      return n.integer != 0;
    }
    if (n.kind == ss::ArgKind::Float)
    {
      return n.number != 0;
    }
    return v.text != "false";
  }
  default:
    return false;
  }
}

// TextSink of the key list into a bounded buffer that counts past its end.
struct KeyText
{
  char *buf;
  std::size_t cap;
  std::size_t len = 0;
};

// Appends what fits; the length goes on counting.
void add_key_text(void *ud, const char *text, std::size_t n)
{
  auto *t = static_cast<KeyText *>(ud);
  for (std::size_t i = 0; i < n; ++i, ++t->len)
  {
    if (t->len < t->cap)
    {
      t->buf[t->len] = text[i];
    }
  }
}

// ValueOf of the Storage poll over the engine's variables (ud: the engine and the number scratch).
struct PollRead
{
  const Engine *engine = nullptr;
  const ss::Program *program = nullptr;
  std::uint64_t scratch = 0;
  ss::Value v;
};

// The variable called `key` in the store's bytes; none for a name that is no variable or holds nil.
void variable_of(void *ud, const char *key, store::FeatureValue &out)
{
  auto *r = static_cast<PollRead *>(ud);
  out = store::FeatureValue{};
  const std::uint16_t var = r->engine->find_global(key);
  if (var != ss::kNone && r->engine->var_value(var, r->v))
  {
    out = store_value(r->v, r->scratch);
  }
}

} // namespace

// A text copied into the long text buffer of the engine (kReqAnswerCap bytes, taken on the first use and kept, shared
// with the Log read): valid until the next call; nil without memory.
ss::Value Engine::long_text(std::string_view text)
{
  if (log_buf_ == nullptr)
  {
    log_buf_ = static_cast<char *>(pf_.allocate(pf_.ctx, ss::kReqAnswerCap, "static long text"));
  }
  if (log_buf_ == nullptr)
  {
    return nil_value();
  }
  const std::size_t n = text.size() < ss::kReqAnswerCap ? text.size() : ss::kReqAnswerCap;
  std::memmove(log_buf_, text.data(), n);
  return text_value(std::string_view(log_buf_, n));
}

// Declared variables first, then the globals setVar created; one lookup for both overloads of variable() (the
// pointers it reads are members, so a const engine still yields them without a cast).
ss::Variable *Engine::find_variable(std::uint16_t var) const
{
  if (var < p_.vars)
  {
    return &p_.t.vars[var];
  }
  const std::uint32_t k = static_cast<std::uint32_t>(var) - p_.vars;
  return k < global_count_ ? &globals_[k]->v : nullptr;
}

// The variable `var` (nullptr: none).
ss::Variable *Engine::variable(std::uint16_t var)
{
  return find_variable(var);
}

// The same, read only.
const ss::Variable *Engine::variable(std::uint16_t var) const
{
  return find_variable(var);
}

// The buffer of a variable's text: its grown block, else its place in the pool (nullptr: none); one body for both
// overloads of var_text().
char *Engine::text_buffer(const ss::Variable &v) const
{
  if (v.heap != nullptr)
  {
    return v.heap;
  }
  return v.text != ss::kNone && p_.t.var_text != nullptr ? p_.t.var_text + v.text : nullptr;
}

// The text buffer of `v`, read only.
const char *Engine::var_text(const ss::Variable &v) const
{
  return text_buffer(v);
}

// The text buffer of `v` for a write.
char *Engine::var_text(ss::Variable &v)
{
  return text_buffer(v);
}

// Room for `need` bytes and a NUL in the variable's buffer (operator 2026-10-19, P-45): a smaller buffer grows to
// `need` + 1 rounded up to the text step, at most static_text_max, into a block of the platform (the old text copied,
// the old block freed, never shrunk).  false when the buffer stays smaller than `need` + 1 (the bound, or no
// memory: the old buffer stays); the caller cuts the text to text_cap - 1 and counts it.
bool Engine::fit_var_text(ss::Variable &v, std::size_t need)
{
  if (need + 1u <= v.text_cap)
  {
    return true;
  }
  const std::uint16_t cap = ss::text_buffer_bytes(need + 1u, sizes_.text_step, sizes_.text_max);
  if (cap <= v.text_cap)
  {
    return false;
  }
  auto *block = static_cast<char *>(pf_.allocate(pf_.ctx, cap, "static var text"));
  if (block == nullptr)
  {
    return false;
  }
  const char *old = var_text(v);
  if (old != nullptr && v.text_len > 0)
  {
    std::memcpy(block, old, v.text_len);
  }
  if (v.heap != nullptr)
  {
    pf_.release(pf_.ctx, v.heap);
    text_bytes_ -= v.text_cap;
  }
  v.heap = block;
  v.text_cap = cap;
  text_bytes_ += cap;
  return need + 1u <= cap;
}

// The current value of a variable (a String views its buffer).
bool Engine::var_value(std::uint16_t var, ss::Value &out) const
{
  const ss::Variable *v = variable(var);
  if (v == nullptr)
  {
    return false;
  }
  out = ss::Value{};
  out.kind = v->kind;
  out.integer = v->integer;
  out.number = v->number;
  const char *text = var_text(*v);
  if (v->kind == ss::ArgKind::String && text != nullptr)
  {
    out.text = std::string_view(text, v->text_len);
  }
  return true;
}

// The raw assignment `_G[name] = value` (a declaration, a restored box, setVar after its conversion): a String into
// the variable's buffer, grown for it (fit_var_text) or cut to it and counted (P-45); a reference never reaches here.
void Engine::assign_var(std::uint16_t var, const ss::Value &value)
{
  ss::Variable *v = variable(var);
  if (v == nullptr)
  {
    return;
  }
  v->kind = value.kind;
  v->integer = value.integer;
  v->number = value.number;
  if (value.kind != ss::ArgKind::String)
  {
    v->text_len = 0;
    return;
  }
  // The value may view the buffer it goes into (a variable set to itself): memmove, and the grown copy keeps it.
  const char *src = value.text.data();
  const char *old = var_text(*v);
  const bool own = old != nullptr && src >= old && src < old + v->text_cap;
  const std::size_t own_at = own ? static_cast<std::size_t>(src - old) : 0u;
  const bool fits = fit_var_text(*v, value.text.size());
  const char *from = own ? var_text(*v) + own_at : src;
  const std::size_t cap = v->text_cap > 0 ? v->text_cap - 1u : 0u;
  const std::size_t n = fits ? value.text.size() : (value.text.size() < cap ? value.text.size() : cap);
  if (n > 0)
  {
    std::memmove(var_text(*v), from, n);
  }
  counters_.text_cut += n < value.text.size() ? 1u : 0u;
  v->text_len = static_cast<std::uint16_t>(n);
}

// A declared variable, or a global setVar created, by name.
std::uint16_t Engine::find_global(std::string_view name) const
{
  const std::uint16_t var = ss::find_variable(p_, name);
  if (var != ss::kNone)
  {
    return var;
  }
  for (std::uint16_t k = 0; k < global_count_; ++k)
  {
    if (name == globals_[k]->name)
    {
      return static_cast<std::uint16_t>(p_.vars + k);
    }
  }
  return ss::kNone;
}

// A new global `name` with the value nil (P-46): its block, and the table of globals grown in steps of 8 when full;
// kNone without memory (a Lua memory error) or past the variable indexes.
std::uint16_t Engine::create_global(std::string_view name)
{
  if (name.size() > ss::kVariableNameMax || static_cast<std::uint32_t>(p_.vars) + global_count_ + 1u >= ss::kNone)
  {
    return ss::kNone;
  }
  if (global_count_ == global_cap_)
  {
    constexpr std::uint16_t kGrow = 8;
    const std::uint16_t cap = static_cast<std::uint16_t>(global_cap_ + kGrow);
    auto **table = static_cast<DynGlobal **>(pf_.allocate(pf_.ctx, sizeof(DynGlobal *) * cap, "static globals"));
    if (table == nullptr)
    {
      return ss::kNone;
    }
    for (std::uint16_t k = 0; k < global_count_; ++k)
    {
      table[k] = globals_[k];
    }
    if (globals_ != nullptr)
    {
      pf_.release(pf_.ctx, globals_);
      text_bytes_ -= sizeof(DynGlobal *) * global_cap_;
    }
    globals_ = table;
    global_cap_ = cap;
    text_bytes_ += sizeof(DynGlobal *) * cap;
  }
  void *block = pf_.allocate(pf_.ctx, sizeof(DynGlobal), "static global");
  if (block == nullptr)
  {
    return ss::kNone;
  }
  auto *g = new (block) DynGlobal{};
  std::memcpy(g->name, name.data(), name.size());
  g->v.name_len = static_cast<std::uint8_t>(name.size());
  g->v.text = ss::kNone;
  globals_[global_count_++] = g;
  text_bytes_ += sizeof(DynGlobal);
  return static_cast<std::uint16_t>(p_.vars + global_count_ - 1u);
}

// `t = _type[name]` of the setVar helper: the global `t` gets the type text, nil without a type (no global is
// created for nil); false without memory for it.
bool Engine::set_type_global(ss::VarType type)
{
  const std::string_view text = ss::var_type_name(type);
  std::uint16_t t = find_global("t");
  if (t == ss::kNone && !text.empty())
  {
    t = create_global("t");
    if (t == ss::kNone)
    {
      return false;
    }
  }
  if (t != ss::kNone)
  {
    assign_var(t, text.empty() ? nil_value() : text_value(text));
  }
  return true;
}

// setVar of a name: a known variable through set_var(), else a new global (none for nil: `_G[name] = nil` creates
// nothing, only `t` is set).
bool Engine::set_global(std::string_view name, const ss::Value &value)
{
  std::uint16_t var = find_global(name);
  if (var == ss::kNone && value.kind == ss::ArgKind::Nil)
  {
    return p_.set_var && set_type_global(ss::VarType::None);
  }
  if (var == ss::kNone)
  {
    var = create_global(name);
  }
  return var != ss::kNone && set_var(var, value);
}

// Frees the grown buffers of the declared variables, the created globals and their table.
void Engine::release_texts()
{
  for (std::uint16_t i = 0; i < p_.vars && p_.t.vars != nullptr; ++i)
  {
    if (p_.t.vars[i].heap != nullptr)
    {
      pf_.release(pf_.ctx, p_.t.vars[i].heap);
      p_.t.vars[i].heap = nullptr;
    }
  }
  for (std::uint16_t k = 0; k < global_count_; ++k)
  {
    if (globals_[k]->v.heap != nullptr)
    {
      pf_.release(pf_.ctx, globals_[k]->v.heap);
    }
    pf_.release(pf_.ctx, globals_[k]);
  }
  if (globals_ != nullptr)
  {
    pf_.release(pf_.ctx, globals_);
  }
  globals_ = nullptr;
  global_count_ = 0;
  global_cap_ = 0;
  text_bytes_ = 0;
}

// The conversion of setVar for `type` (om.lua 815-826): "string" tostring (into `buf` for a non-text value),
// "number" tonumber, "boolean" toboolean, any other unchanged.  false: toboolean is not defined in om.lua (a call of
// a nil global, a Lua error).
bool Engine::convert_for(ss::VarType type, const ss::Value &value, ss::Value &out,
                         char (&buf)[kNumberTextMax]) const
{
  switch (type)
  {
  case ss::VarType::String:
  {
    std::string_view text;
    if (value.kind == ss::ArgKind::Nil || value.kind == ss::ArgKind::Boolean)
    {
      text = value.kind == ss::ArgKind::Nil ? "nil" : (value.integer != 0 ? "true" : "false");
    }
    else if (!check_string(value, buf, text))
    {
      return false;
    }
    out = text_value(text);
    return true;
  }
  case ss::VarType::Number:
    out = to_number(value);
    return true;
  case ss::VarType::Boolean:
    out = bool_value(to_boolean(value));
    return p_.to_boolean;
  default:
    out = value;
    return true;
  }
}

// setVar(name, value) through the OM helper (om.lua 813-826): `t = _type[name]` (a global), the conversion of the
// variable's _type, then the assignment.  No event (docs/clu-firmware/reference/overview.md 4.5: writing a user
// feature raises no change event).  A string value that views the text of `t` is copied first (Lua strings are
// values; here the value would change with `t`).
bool Engine::set_var(std::uint16_t var, const ss::Value &value)
{
  const ss::Variable *v = variable(var);
  if (v == nullptr || !p_.set_var)
  {
    return false;
  }
  const ss::VarType type = v->type;
  ss::Value arg = value;
  const ss::Variable *t = variable(find_global("t"));
  const char *t_text = t != nullptr ? var_text(*t) : nullptr;
  if (arg.kind == ss::ArgKind::String && t_text != nullptr && arg.text.data() >= t_text &&
      arg.text.data() < t_text + t->text_cap)
  {
    arg = long_text(arg.text);
    if (arg.kind != ss::ArgKind::String)
    {
      return false; // no memory for the copy: a Lua memory error
    }
  }
  if (!set_type_global(type))
  {
    return false;
  }
  char buf[kNumberTextMax];
  ss::Value converted;
  if (!convert_for(type, arg, converted, buf))
  {
    return false; // toboolean is not defined: the helper fails after `t` was set
  }
  assign_var(var, converted);
  return true;
}

// Keys "{...}" of the boxes (cut to the long text buffer: a text of 2048 bytes or more answers a req: empty, F-32) and
// UsedSpace as the float percent of the GFS bytes over the store's budget (the Lua engine's lua_pushnumber); nil for
// other indexes.
bool Engine::get_storage(std::uint8_t feature, ss::Value &out)
{
  if (feature == space::kPropKeys)
  {
    out = long_text(std::string_view());
    if (log_buf_ == nullptr)
    {
      return false; // no memory for the text: a Lua memory error
    }
    KeyText t{log_buf_, ss::kReqAnswerCap};
    store::key_list(&add_key_text, &t);
    out = text_value(std::string_view(log_buf_, t.len < t.cap ? t.len : t.cap));
  }
  else if (feature == space::kPropUsedSpace)
  {
    out = float_value(static_cast<double>(space::used_space_percent(store::gfs_used_bytes(), store::budget())));
  }
  return true;
}

// Set(key, value) (lStorage_SetValue): a key that is no string or a value of no plain type answers nil without an
// event; else Storage_AddKey raises OnChange (>= 0) or OnNotStored (-1); a key too long raises nothing.
bool Engine::storage_set(int slot, const ss::Value *args, std::uint8_t argc)
{
  const ss::Value &key = arg_at(args, argc, 0);
  std::uint64_t scratch = 0;
  const store::FeatureValue v = store_value(arg_at(args, argc, 1), scratch);
  if (key.kind != ss::ArgKind::String || v.kind == store::kKindNone)
  {
    return true;
  }
  char text[store::kKeyMax + 2];
  const std::size_t n = key.text.size() < sizeof text - 1 ? key.text.size() : sizeof text - 1;
  std::memcpy(text, key.text.data(), n);
  text[n] = '\0';
  // A text value up to its first NUL (strlen in lStorage_SetValue).
  const std::size_t len = v.kind == store::kKindText ? ::strnlen(static_cast<const char *>(v.data), v.len) : v.len;
  const int added = store::add_key(text, v.kind, v.data, len);
  if (added >= 0)
  {
    queue(slot, kStorageOnChange, false);
  }
  else if (added == store::kAddFailed)
  {
    queue(slot, kStorageNotStored, false);
  }
  return true;
}

// Get(key) (lStorage_GetValue): luaL_checklstring of the key, the stored value or nil.
bool Engine::storage_get(const ss::Value *args, std::uint8_t argc, ss::Value &out)
{
  char buf[kNumberTextMax];
  std::string_view key;
  if (!check_string(arg_at(args, argc, 0), buf, key))
  {
    return false;
  }
  const store::Box *box = store::find_box(key.data(), key.size());
  out = box != nullptr ? box_value(*box) : nil_value();
  if (out.kind == ss::ArgKind::String)
  {
    out = long_text(out.text);
  }
  return out.kind != ss::ArgKind::Nil || box == nullptr || box->kind != store::kKindText; // no memory: an error
}

// Delete(key) (lStorage_DeleteValue): luaL_checklstring; a removed box raises OnChange.
bool Engine::storage_delete(int slot, const ss::Value *args, std::uint8_t argc)
{
  char buf[kNumberTextMax];
  std::string_view key;
  if (!check_string(arg_at(args, argc, 0), buf, key))
  {
    return false;
  }
  if (store::remove_box(key.data(), key.size()))
  {
    queue(slot, kStorageOnChange, false);
  }
  return true;
}

// RegisterFeature(name) (lStorage_RegisterFeature, FUN_000c8d10): a string names a global; a variable with a plain
// value is registered and gets its stored value back (lStorage_SetLuaValue: the box of type bool, number, text or
// integer replaces the value).  Any other global (no variable, nil) registers nothing.
void Engine::storage_register(const ss::Value *args, std::uint8_t argc)
{
  const ss::Value &name = arg_at(args, argc, 0);
  if (name.kind != ss::ArgKind::String)
  {
    return;
  }
  const std::uint16_t var = find_global(name.text);
  ss::Value now;
  if (var == ss::kNone || !var_value(var, now) || now.kind == ss::ArgKind::Nil)
  {
    return;
  }
  char key[ss::kVariableNameMax + 1];
  std::memcpy(key, name.text.data(), name.text.size());
  key[name.text.size()] = '\0';
  const store::Box *box = store::register_key(key);
  if (box != nullptr && box->kind <= store::kKindInteger)
  {
    assign_var(var, box_value(*box));
  }
}

// lStorage_handlePollingTickEvent: one poll round over the variables and its telnet lines (storage_store).
void Engine::storage_poll()
{
  if (store::feature_count() == 0)
  {
    return;
  }
  PollRead r;
  r.engine = this;
  r.program = &p_;
  const bool overflow = store::poll_round(&variable_of, &r);
  const bool logging = pf_.telnet_on != nullptr && pf_.telnet_on(pf_.ctx);
  const store::OverflowLines lines = store::overflow_step(overflow, logging);
  if (pf_.telnet_line == nullptr)
  {
    return;
  }
  if (lines.clu)
  {
    pf_.telnet_line(pf_.ctx, false, -1, store::kOverflowLine);
  }
  if (lines.gone)
  {
    pf_.telnet_line(pf_.ctx, true, 4, store::kOverflowGoneLine);
  }
}

// Storage methods; every one replies nil.  Erase (luaL_checknumber) with a non-zero flag formats the store, raises
// OnChange and runs one poll round.  RegisterObjectFeature registers "<name>:<c>", a global no project has: nothing.
bool Engine::execute_storage(int slot, std::uint8_t method, const ss::Value *args, std::uint8_t argc, ss::Value &out)
{
  out = nil_value();
  double number = 0;
  switch (method)
  {
  case kStorageSet:
    return storage_set(slot, args, argc);
  case kStorageGet:
    return storage_get(args, argc, out);
  case kStorageDelete:
    return storage_delete(slot, args, argc);
  case kStorageErase:
    if (!check_number(arg_at(args, argc, 0), number))
    {
      return false;
    }
    if (number != 0)
    {
      store::erase_boxes();
      queue(slot, kStorageOnChange, false);
      storage_poll();
    }
    return true;
  case kStorageRegister:
    storage_register(args, argc);
    return true;
  default:
    return true;
  }
}

} // namespace grenton::static_engine

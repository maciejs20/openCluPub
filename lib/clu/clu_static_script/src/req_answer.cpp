// Answer text of a parsed req: body (req_answer.h): one value, checkAlive, the client calls and fetchValues, built
// in the caller's answer buffer.

#include "req_answer.h"

#include "client_table.h"
#include "lua_arith.h"
#include "req_templates.h"

#include <cinttypes>
#include <cstdio>
#include <cstring>

namespace grenton::static_script
{
namespace
{

// Stack buffer of one non-text value: the report reserve of both engines (readable_value.h).
constexpr std::size_t kValueTextMax = grenton::runtime::kReadableReserve;

// Text written into the answer buffer; the length goes on counting past the buffer, so a text of kReqAnswerCap
// bytes or more is seen whole and answered as an empty value.
struct TextOut
{
  char *out;
  std::size_t cap;
  std::size_t len = 0;

  // Appends `s` (the bytes past the buffer are only counted).
  void add(std::string_view s)
  {
    for (const char c : s)
    {
      if (len < cap)
      {
        out[len] = c;
      }
      ++len;
    }
  }
  // Overwrites the last character, as the CLU strBuilder does with the closing brace (P-10b).
  void set_last(char c)
  {
    if (len > 0 && len - 1 < cap)
    {
      out[len - 1] = c;
    }
  }
};

// Ends the answer: the text when it is shorter than the buffer, else an empty value (F-32).
ReqAnswer finish(TextOut &t)
{
  ReqAnswer a;
  if (t.len >= t.cap)
  {
    t.out[0] = '\0';
    return a;
  }
  t.out[t.len] = '\0';
  a.len = static_cast<std::uint16_t>(t.len);
  return a;
}

// No answer for `why`.
ReqAnswer none(NoAnswer why, char *out)
{
  out[0] = '\0';
  ReqAnswer a;
  a.why = why;
  return a;
}

// Answers one value: its F-32 text, an empty value for a text of kReqAnswerCap bytes or more.
ReqAnswer one(const Value &v, char *out)
{
  TextOut t{out, kReqAnswerCap};
  if (v.kind == ArgKind::String)
  {
    t.add(v.text);
    return finish(t);
  }
  char text[kValueTextMax];
  const int n = format_value(v, text, sizeof text);
  t.add(n > 0 ? std::string_view(text, static_cast<std::size_t>(n)) : std::string_view());
  return finish(t);
}

// Resolves one operand: a Get or a Var through the host, any other value as it is; false when the host call fails.
bool resolve_operand(const ReqHost &host, const Value &arg, Value &out)
{
  if (arg.kind == ArgKind::Var)
  {
    return host.get_var != nullptr && host.get_var(host.ctx, arg.object, out);
  }
  if (arg.kind == ArgKind::Global)
  {
    out = Value{};
    const std::uint16_t var = host.find_global != nullptr ? host.find_global(host.ctx, arg.text) : kNone;
    return var == kNone || (host.get_var != nullptr && host.get_var(host.ctx, var, out));
  }
  if (arg.kind != ArgKind::Get)
  {
    out = arg;
    return true;
  }
  return host.get != nullptr && host.get(host.ctx, arg.object, arg.feature, out);
}

// Resolves an argument: an Expr by its items in Lua order (each operand read, each operator applied, P-47), any
// other through resolve_operand(); false when a host call fails or an operator raises a Lua error.
bool resolve(const ReqCall &call, const ReqHost &host, const Value &arg, Value &out)
{
  if (arg.kind != ArgKind::Expr)
  {
    return resolve_operand(host, arg, out);
  }
  ExprStack stack;
  for (std::uint8_t k = 0; k < arg.feature && arg.object + k < call.items.count; ++k)
  {
    const Value &item = call.items.item[arg.object + k];
    Value v;
    const bool ok = item.kind == ArgKind::Op ? stack.apply(static_cast<ExprOp>(item.feature))
                                              : resolve_operand(host, item, v) && stack.push(v);
    if (!ok)
    {
      return false;
    }
  }
  out = stack.result();
  return true;
}

// The value of one list entry: the object feature, the variable or nil; false when the host call fails.
bool entry_value(const ReqHost &host, const ReqEntry &e, Value &v)
{
  v = Value{};
  if (e.object != kNone)
  {
    return host.get != nullptr && host.get(host.ctx, e.object, e.feature, v);
  }
  return e.var == kNone || (host.get_var != nullptr && host.get_var(host.ctx, e.var, v));
}

// Appends "<value>," for every entry `next` hands out (a text in quotes without escaping, any other value rendered
// into `piece_cap` bytes, an empty piece when it does not fit); false when a host get fails.
template <typename Next> bool add_values(Next next, const ReqHost &host, TextOut &t, std::size_t piece_cap)
{
  ReqEntry e;
  while (next(e))
  {
    Value v;
    if (!entry_value(host, e, v))
    {
      return false;
    }
    if (v.kind == ArgKind::String)
    {
      t.add("\"");
      t.add(v.text);
      t.add("\"");
    }
    else
    {
      char text[kValueTextMax];
      const int n = format_value(v, text, piece_cap < sizeof text ? piece_cap : sizeof text);
      t.add(n > 0 ? std::string_view(text, static_cast<std::size_t>(n)) : std::string_view());
    }
    t.add(",");
  }
  return true;
}

// The entries of a list in the body, read with list_entry(); a `"name"` of a global om.lua does not declare is the
// executor's variable of that name (none: nil, P-46).
auto list_source(const Program &p, const ReqList &list, const ReqHost &host)
{
  return [&p, &list, &host, cursor = std::uint16_t{0}](ReqEntry &e) mutable
  {
    std::string_view name;
    const bool more = list_entry(p, list, cursor, e, &name);
    if (more && !name.empty() && host.find_global != nullptr)
    {
      e.var = host.find_global(host.ctx, name);
    }
    return more;
  };
}

// "clientReport:<id>:{v1,...}" of the entries of `next` into `t`, the last character replaced by '}' (P-10b).
template <typename Next> bool report_text(std::uint32_t id, Next next, const ReqHost &host, TextOut &t)
{
  char head[32];
  const int printed = grenton::runtime::client_report_head(id, head, sizeof head);
  t.add(std::string_view(head, static_cast<std::size_t>(printed)));
  if (!add_values(next, host, t, kValueTextMax))
  {
    return false;
  }
  t.set_last('}');
  return true;
}

// clientRegister: drop, error:8 without a table, else the first report (F-34) within report_max and the client kept.
ReqAnswer client_register(const Program &p, const ReqCall &call, const ReqHost &host, std::size_t report_max,
                          char *out)
{
  const ClientKey key{call.ip, call.port, call.id};
  if (host.client_drop != nullptr)
  {
    host.client_drop(host.ctx, key); // before the table check, as on the CLU (F-34)
  }
  TextOut t{out, kReqAnswerCap};
  if (!call.has_list)
  {
    t.add("error:8");
    return finish(t);
  }
  if (!report_text(call.id, list_source(p, call.list, host), host, t))
  {
    return none(NoAnswer::CallError, out);
  }
  // The Lua engine grows the report under the bound with room for its NUL (TextBuilder::reserve).
  if (t.len + 1 > report_max)
  {
    return none(NoAnswer::ReportTooLong, out);
  }
  if (host.client_keep == nullptr || !host.client_keep(host.ctx, key, p, call.list))
  {
    return none(NoAnswer::ClientMemory, out);
  }
  return finish(t);
}

// fetchValues: error:8 without a table, else "values:{...}" (F-34).
ReqAnswer fetch_values(const Program &p, const ReqCall &call, const ReqHost &host, char *out)
{
  TextOut t{out, kReqAnswerCap};
  if (!call.has_list)
  {
    t.add("error:8");
    return finish(t);
  }
  t.add("values:{");
  if (!add_values(list_source(p, call.list, host), host, t, kFetchPieceCap))
  {
    return none(NoAnswer::CallError, out);
  }
  t.set_last('}');
  return finish(t);
}

// get / set / execute: the Get arguments first (left to right, as Lua evaluates them), then the call.
ReqAnswer object_call(const ReqCall &call, const ReqHost &host, char *out)
{
  Value args[kMaxArgs];
  for (std::uint8_t i = 0; i < call.argc; ++i)
  {
    if (!resolve(call, host, call.args[i], args[i]))
    {
      return none(NoAnswer::CallError, out);
    }
  }
  Value result;
  bool ok = false;
  switch (call.form)
  {
  case ReqForm::Get:
    ok = host.get != nullptr && host.get(host.ctx, call.object, call.index, result);
    break;
  case ReqForm::Set:
    ok = host.set != nullptr && host.set(host.ctx, call.object, call.index, args[0], result);
    break;
  default:
    ok = host.execute != nullptr && host.execute(host.ctx, call.object, call.index, args, call.argc, result);
    break;
  }
  return ok ? one(result, out) : none(NoAnswer::CallError, out);
}

// getVar / the bare name: _G[name], the variable or nil for a name without a value (Z-700); setVar: the host sets
// the variable and the answer is nil (setVar returns nothing: the req: answer of no result, script_jobs.cpp
// collect_chunk).
ReqAnswer variable_call(const ReqCall &call, const ReqHost &host, char *out)
{
  Value v;
  if (call.form == ReqForm::SetVar)
  {
    if (!resolve(call, host, call.args[0], v))
    {
      return none(NoAnswer::CallError, out);
    }
    const bool set = call.var != kNone
                         ? host.set_var != nullptr && host.set_var(host.ctx, call.var, v)
                         : host.set_global != nullptr && host.set_global(host.ctx, call.name, v);
    return set ? one(Value{}, out) : none(NoAnswer::CallError, out);
  }
  const Value global{ArgKind::Global, 0, kNone, 0, 0.0, call.name};
  const Value var{ArgKind::Var, 0, call.var, 0, 0.0, {}};
  if (!resolve_operand(host, call.var != kNone ? var : global, v))
  {
    return none(NoAnswer::CallError, out);
  }
  return one(v, out);
}

// Appends `s` with every '|' replaced by '/' (`string.gsub(v, "|", "/")` of the health template).
void add_bar_free(TextOut &t, std::string_view s)
{
  for (const char c : s)
  {
    t.add(std::string_view(c == '|' ? "/" : &c, 1));
  }
}

// Leading run of 'A'..'Z' of a name (`name:match("^[A-Z]+") or ""`).
std::string_view upper_prefix(std::string_view name)
{
  std::size_t n = 0;
  while (n < name.size() && name[n] >= 'A' && name[n] <= 'Z')
  {
    ++n;
  }
  return name.substr(0, n);
}

// `s` is one of the strings of a template span.
bool in_span(const ReqList &span, std::string_view s)
{
  std::uint16_t cursor = 0;
  std::string_view item;
  while (template_string(span, cursor, item))
  {
    if (item == s)
    {
      return true;
    }
  }
  return false;
}

// The Names filter: the prefix is one of the wanted literals and, when the allow-list filters that prefix, the name
// is one of its strings (`pan_allowed[name]`, nil otherwise).
bool names_wanted(const ReqCall &call, std::string_view name)
{
  const std::string_view prefix = upper_prefix(name);
  if (!in_span(call.prefixes, prefix))
  {
    return false;
  }
  return !call.allow_filter || prefix != call.allow_prefix || in_span(call.allow, name);
}

// The smallest wanted object name greater than `after` (any name when `first`); false when there is none.  Object
// names are unique, so repeated scans give the `table.sort` order (strcmp, C locale) without a copy.
bool next_name(const Program &p, const ReqCall &call, bool first, std::string_view after, std::string_view &best)
{
  bool found = false;
  for (std::uint16_t i = 0; i < p.objects; ++i)
  {
    const std::string_view name(p.t.objects[i].name);
    if ((first || name > after) && (!found || name < best) && names_wanted(call, name))
    {
      best = name;
      found = true;
    }
  }
  return found;
}

// Names: "names:" and the first `limit` wanted objects in byte order, joined by ',' (every object om.lua declares
// is a userdata global on the CLU, the virtual ones too); the scans stop once the text reaches the cap.
ReqAnswer names_answer(const Program &p, const ReqCall &call, char *out)
{
  TextOut t{out, kReqAnswerCap};
  t.add("names:");
  std::string_view name;
  for (std::int64_t n = 0; n < call.limit && t.len < t.cap; ++n)
  {
    const std::string_view after = name;
    if (!next_name(p, call, n == 0, after, name))
    {
      break;
    }
    t.add(n == 0 ? std::string_view() : std::string_view(","));
    t.add(name);
  }
  return finish(t);
}

// The value of a global the health template reads that is no object: the declared variable or the setVar global
// (none: nil).  false when the host call fails.
bool global_of(const Program &p, const ReqHost &host, std::string_view name, Value &v)
{
  v = Value{};
  std::uint16_t var = find_variable(p, name);
  if (var == kNone && host.find_global != nullptr)
  {
    var = host.find_global(host.ctx, name);
  }
  return var == kNone || (host.get_var != nullptr && host.get_var(host.ctx, var, v));
}

// One health field: an object's `tostring(o:get(n))` ("!" when the get fails, pcall), "?" for nil, "!" for a string
// (`string.get` is nil, pcall(nil) fails); false (no answer) for a number or boolean global (indexing it raises
// outside the pcall) or a failing host call.
bool health_field(const Program &p, const ReqHost &host, std::string_view name, std::uint8_t feature, TextOut &t)
{
  const std::uint16_t object = find_object(p, name);
  Value v;
  if (object != kNone)
  {
    if (host.get == nullptr || !host.get(host.ctx, object, feature, v))
    {
      t.add("!");
      return true;
    }
    char text[kValueTextMax];
    const int n = v.kind == ArgKind::String ? 0 : format_tostring(v, text, sizeof text);
    // A host String is valid only until the next host call: copied into the answer at once.
    const std::size_t len = n > 0 ? static_cast<std::size_t>(n) : 0u;
    add_bar_free(t, v.kind == ArgKind::String ? v.text : std::string_view(text, len));
    return true;
  }
  if (!global_of(p, host, name, v))
  {
    return false;
  }
  if (v.kind == ArgKind::Nil || v.kind == ArgKind::String)
  {
    t.add(v.kind == ArgKind::Nil ? "?" : "!");
    return true;
  }
  return false;
}

// Health: "health:", the alive text ("-" without a checkAlive of main.lua) and the fields, each with '|' as '/',
// joined by '|' as the return line of the body has them.
ReqAnswer health_answer(const Program &p, const ReqCall &call, const ReqHost &host, char *out)
{
  TextOut t{out, kReqAnswerCap};
  t.add("health:");
  if (call.health_return != HealthReturn::Fields)
  {
    add_bar_free(t, p.check_alive[0] == '\0' ? std::string_view("-") : std::string_view(p.check_alive));
    if (call.health_return == HealthReturn::Alive)
    {
      return finish(t);
    }
    t.add("|");
  }
  std::uint16_t cursor = 0;
  std::string_view name;
  std::uint8_t feature = 0;
  for (bool first = true; t.len < t.cap && template_query(call.query, cursor, name, feature); first = false)
  {
    t.add(first ? std::string_view() : std::string_view("|"));
    if (!health_field(p, host, name, feature, t))
    {
      return none(NoAnswer::CallError, out);
    }
  }
  return finish(t);
}

// Adds one to a saturating counter.
void bump(std::uint32_t &c)
{
  if (c != 0xFFFFFFFFu)
  {
    ++c;
  }
}

} // namespace

// A stored list (the static engine's poll): the same text as the first report of clientRegister.
ReqAnswer client_report(std::uint32_t id, const ReqEntry *entries, std::uint16_t count, const ReqHost &host,
                        char *out, std::size_t cap)
{
  TextOut t{out, cap};
  std::uint16_t i = 0;
  const auto next = [entries, count, &i](ReqEntry &e)
  {
    if (i >= count)
    {
      return false;
    }
    e = entries[i++];
    return true;
  };
  if (!report_text(id, next, host, t))
  {
    return none(NoAnswer::CallError, out);
  }
  if (t.len + 1 > cap)
  {
    out[0] = '\0';
    ReqAnswer a;
    a.why = NoAnswer::ReportTooLong;
    return a;
  }
  return finish(t);
}

// One value as luaHlp_ReadableResult (F-32): the parsed value mapped to the formatter of clu_engine_core (an Integer
// through the double like the CLU; a Get, which the callers resolve first, and Nil as nil).
int format_value(const Value &v, char *out, std::size_t cap)
{
  using namespace grenton::runtime;
  switch (v.kind)
  {
  case ArgKind::Boolean:
    return format_readable_value(readable_boolean(v.integer != 0), out, cap);
  case ArgKind::Integer:
    return format_readable_value(readable_number(static_cast<double>(v.integer)), out, cap);
  case ArgKind::Float:
    return format_readable_value(readable_number(v.number), out, cap);
  case ArgKind::String:
    return format_readable_value(readable_string(v.text.data(), v.text.size()), out, cap);
  default:
    return format_readable_value(readable_nil(), out, cap);
  }
}

// tostring() of Lua 5.3.6 (lobject.c luaO_tostring): an integer "%lld", a float "%.14g" with ".0" appended when the
// text looks like an integer (LUA_COMPAT_FLOATSTRING off, as in the CLU 5.15.24 image), true/false, nil, a text
// unchanged.  Returns the length, or -1 when it does not fit (then out is "").
int format_tostring(const Value &v, char *out, std::size_t cap)
{
  int n = 0;
  switch (v.kind)
  {
  case ArgKind::Integer:
    n = std::snprintf(out, cap, "%" PRId64, v.integer);
    break;
  case ArgKind::Float:
    n = std::snprintf(out, cap, "%.14g", v.number);
    if (n > 0 && static_cast<std::size_t>(n) < cap && std::strspn(out, "-0123456789") == static_cast<std::size_t>(n))
    {
      n = std::snprintf(out + n, cap - static_cast<std::size_t>(n), ".0") + n;
    }
    break;
  case ArgKind::Boolean:
    n = std::snprintf(out, cap, "%s", v.integer != 0 ? "true" : "false");
    break;
  case ArgKind::String:
    n = std::snprintf(out, cap, "%.*s", static_cast<int>(v.text.size()), v.text.data());
    break;
  default:
    n = std::snprintf(out, cap, "nil");
    break;
  }
  if (n < 0 || static_cast<std::size_t>(n) >= cap)
  {
    if (cap > 0)
    {
      out[0] = '\0';
    }
    return -1;
  }
  return n;
}

// Dispatches by form.
ReqAnswer answer_req(const Program &p, const ReqCall &call, const ReqHost &host, std::size_t report_max, char *out)
{
  switch (call.form)
  {
  case ReqForm::Value:
  {
    // A literal, or the value of an expression body (P-47; a Lua error gives no answer, F-31).
    Value v;
    if (call.argc > 0 && !resolve(call, host, call.args[0], v))
    {
      return none(NoAnswer::CallError, out);
    }
    return one(v, out);
  }
  case ReqForm::CheckAlive:
    if (p.check_alive[0] == '\0')
    {
      return none(NoAnswer::NoCheckAlive, out); // undefined global: a runtime error, no answer (F-31)
    }
    return one(Value{ArgKind::String, 0, kNone, 0, 0.0, p.check_alive}, out);
  case ReqForm::ClientRegister:
    return client_register(p, call, host, report_max, out);
  case ReqForm::ClientDestroy:
  {
    if (host.client_drop != nullptr)
    {
      host.client_drop(host.ctx, ClientKey{call.ip, call.port, call.id});
    }
    return one(Value{ArgKind::Integer, 0, kNone, call.id_value, 0.0, {}}, out);
  }
  case ReqForm::FetchValues:
    return fetch_values(p, call, host, out);
  case ReqForm::GetVar:
  case ReqForm::SetVar:
    return variable_call(call, host, out);
  case ReqForm::Names:
    return names_answer(p, call, out);
  case ReqForm::Health:
    return health_answer(p, call, host, out);
  default:
    return object_call(call, host, out);
  }
}

// A refused body counts under its anomaly kind.
void count_parse(ReqStats &s, const ReqParse &r)
{
  if (!r.ok)
  {
    bump(s.refused[static_cast<std::size_t>(r.kind)]);
  }
}

// An accepted body counts as answered or under its NoAnswer reason.
void count_answer(ReqStats &s, const ReqAnswer &a)
{
  if (a.answered())
  {
    bump(s.answered);
    return;
  }
  bump(s.unanswered[static_cast<std::size_t>(a.why)]);
}

} // namespace grenton::static_script

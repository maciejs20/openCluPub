// Grammar of req: bodies for the static engine (req_grammar.h): the call forms on one token array, the SYSTEM client
// calls on a token stream (their lists have more tokens than one array holds).

#include "req_grammar.h"

#include "lua_lexer.h"
#include "om_grammar.h"
#include "req_cursor.h"
#include "req_templates.h"

namespace grenton::static_script
{
namespace
{

// Accepted.
ReqParse accept()
{
  return ReqParse{true, AnomalyKind::Unsupported};
}

// Refused with `kind`.
ReqParse refuse(AnomalyKind kind)
{
  return ReqParse{false, kind};
}

// Object `object` may be the target of a call or a `get` source: declared (UnknownObject), not virtual
// (VirtualObject, A-103) and not a remote CLU (Unsupported: its execute waits for the other CLU, F-33).
Problem check_req_object(const Program &p, std::uint16_t object)
{
  if (object == kNone)
  {
    return AnomalyKind::UnknownObject;
  }
  switch (p.t.objects[object].kind)
  {
  case ObjectKind::Virtual:
    return AnomalyKind::VirtualObject;
  case ObjectKind::RemoteClu:
    return AnomalyKind::Unsupported;
  default:
    return Problem();
  }
}

// Reads one argument at token i into `v` and advances i to its last token: the om.lua argument forms without a
// value of another CLU (F-33: a req: body answers at once), and a `get` of a remote CLU refused like a call of it.
// The items of an expression go to `items`.
Problem one_value(const Program &p, const LineCtx &l, std::uint8_t &i, Value &v, ExprItems &items)
{
  const Problem problem = one_arg(p, l, i, v, ArgRules{false, &items});
  if (problem)
  {
    return problem;
  }
  if (v.kind == ArgKind::Expr)
  {
    // Every Get item names an object a req: body may read.
    for (std::uint8_t k = 0; k < v.feature; ++k)
    {
      const Value &item = items.item[v.object + k];
      const Problem object = item.kind == ArgKind::Get ? check_req_object(p, item.object) : Problem();
      if (object)
      {
        return object;
      }
    }
    return Problem();
  }
  return v.kind == ArgKind::Get ? check_req_object(p, v.object) : Problem();
}

// Reads the arguments of `OBJ:method(` (the '(' at token 3) up to the ')' that ends the body: the index into
// `out.index`, the rest into out.args.  At most kMaxArgs after the index.
Problem call_args(const Program &p, const LineCtx &l, ReqCall &out)
{
  std::uint8_t i = 4;
  std::uint8_t n = 0;
  while (i < l.tk.count)
  {
    if (n == kMaxArgs + 1)
    {
      return AnomalyKind::Unsupported;
    }
    if (n == 0)
    {
      if (!small_integer_at(l, i, out.index))
      {
        return AnomalyKind::Unsupported;
      }
    }
    else
    {
      const Problem problem = one_value(p, l, i, out.args[n - 1], out.items);
      if (problem)
      {
        return problem;
      }
    }
    ++n;
    ++i;
    if (punct_is(l, i, ')'))
    {
      out.argc = static_cast<std::uint8_t>(n - 1);
      return i + 1 == l.tk.count ? Problem() : Problem(AnomalyKind::Unsupported);
    }
    if (!punct_is(l, i, ','))
    {
      return AnomalyKind::Unsupported;
    }
    ++i;
  }
  return AnomalyKind::Unsupported;
}

// `OBJ:get(f)`, `OBJ:set(f, v)` or `OBJ:execute(m, ...)` (tokens 0..2 are `OBJ : method`).
Problem method_call(const Program &p, const LineCtx &l, ReqCall &out)
{
  const std::uint16_t object = find_object(p, text_at(l, 0));
  const Problem target = check_req_object(p, object);
  if (target)
  {
    return target;
  }
  const std::string_view method = text_at(l, 2);
  if (!punct_is(l, 3, '('))
  {
    return AnomalyKind::Unsupported;
  }
  const Problem problem = call_args(p, l, out);
  if (problem)
  {
    return problem;
  }
  out.object = object;
  if (method == "get" && out.argc == 0)
  {
    out.form = ReqForm::Get;
    return Problem();
  }
  if (method == "set" && out.argc == 1)
  {
    out.form = ReqForm::Set;
    return Problem();
  }
  if (method == "execute")
  {
    out.form = ReqForm::Execute;
    return Problem();
  }
  return AnomalyKind::Unsupported;
}

// The value a global name reads in a req: body (`getVar("<name>")` or the bare name): a declared variable, nil for a
// name the CLU has no plain value of (an undefined global, Z-700), refused for an object or a CLU global (its value
// is no plain value).
Problem global_value(const Program &p, std::string_view name, ReqCall &out)
{
  if (find_object(p, name) != kNone || known_global(name))
  {
    return AnomalyKind::UserVariable;
  }
  out.form = ReqForm::GetVar;
  out.var = find_variable(p, name);
  out.name = out.var == kNone ? name : std::string_view();
  return Problem();
}

// `getVar("<name>")` (tokens getVar ( "<name>" )): through the OM helper, refused without it (an undefined global,
// F-31).
Problem get_var(const Program &p, const LineCtx &l, ReqCall &out)
{
  if (!p.get_var)
  {
    return AnomalyKind::UserCall;
  }
  Literal lit;
  if (!literal_token(l.text, l.tk.tok[2], lit) || lit.bad)
  {
    return AnomalyKind::Unsupported;
  }
  return global_value(p, lit.text, out);
}

// `setVar("<name>", arg)` through the OM helper: a declared variable, or another plain global, which the helper
// creates (P-46); an object or a CLU global is refused (UserVariable), a name above kVariableNameMax NameTooLong.
Problem set_var(const Program &p, const LineCtx &l, ReqCall &out)
{
  std::uint8_t i = 4;
  if (l.tk.count < 6 || l.tk.tok[2].kind != Tok::String || !punct_is(l, 3, ','))
  {
    return AnomalyKind::Unsupported;
  }
  const Problem value = one_value(p, l, i, out.args[0], out.items);
  if (value)
  {
    return value;
  }
  if (!punct_is(l, static_cast<std::uint8_t>(i + 1), ')') || i + 2 != l.tk.count)
  {
    return AnomalyKind::Unsupported;
  }
  if (!p.set_var)
  {
    return AnomalyKind::UserCall;
  }
  const std::string_view name = text_at(l, 2);
  out.var = find_variable(p, name);
  if (out.var == kNone && (find_object(p, name) != kNone || known_global(name)))
  {
    return AnomalyKind::UserVariable;
  }
  if (out.var == kNone && name.size() > kVariableNameMax)
  {
    return AnomalyKind::NameTooLong;
  }
  out.name = out.var == kNone ? name : std::string_view();
  out.form = ReqForm::SetVar;
  out.argc = 1;
  return Problem();
}

// The body is exactly `getVar("<text>")`.
bool is_get_var_call(const LineCtx &l)
{
  return name_is(l, 0, "getVar") && l.tk.count == 4 && punct_is(l, 1, '(') && l.tk.tok[2].kind == Tok::String &&
         punct_is(l, 3, ')');
}

// A bare name (a bare object is no plain value, `userdata: 0x...` on the CLU; any other name reads the global), or a
// call of any other global that ends the body (a cut call such as `checkAlive(` is a syntax error).
Problem other_name(const Program &p, const LineCtx &l, ReqCall &out)
{
  if (l.tk.count == 1)
  {
    return find_object(p, text_at(l, 0)) != kNone ? Problem(AnomalyKind::Unsupported)
                                                   : global_value(p, text_at(l, 0), out);
  }
  if (punct_is(l, 1, '(') && punct_is(l, static_cast<std::uint8_t>(l.tk.count - 1), ')'))
  {
    return is_variable_helper(text_at(l, 0)) ? AnomalyKind::UserVariable : AnomalyKind::UserCall;
  }
  return AnomalyKind::Unsupported;
}

// A body of a name: checkAlive(), a method call `OBJ:m(...)`, getVar / setVar, or other_name().
Problem name_expression(const Program &p, const LineCtx &l, ReqCall &out)
{
  if (name_is(l, 0, "checkAlive") && l.tk.count == 3 && punct_is(l, 1, '(') && punct_is(l, 2, ')'))
  {
    out.form = ReqForm::CheckAlive;
    return Problem();
  }
  if (punct_is(l, 1, ':') && l.tk.count > 3 && l.tk.tok[2].kind == Tok::Name)
  {
    return method_call(p, l, out);
  }
  if (is_get_var_call(l))
  {
    return get_var(p, l, out);
  }
  if (name_is(l, 0, "setVar") && punct_is(l, 1, '('))
  {
    return set_var(p, l, out);
  }
  return other_name(p, l, out);
}

// Token k is a + - * / operator, or a negative numeral (after an operand: the binary minus).
bool arithmetic_token(const LineCtx &l, std::uint8_t k)
{
  const Token &t = l.tk.tok[k];
  if (t.kind == Tok::Number)
  {
    return l.text[t.pos] == '-';
  }
  return t.kind == Tok::Op && (t.ch == '+' || t.ch == '-' || t.ch == '*' || t.ch == '/');
}

// The body is an arithmetic expression (P-47): it opens with '(' or a unary minus, or holds a + - * / operator (or a
// negative numeral after the first token: the binary minus) outside the parentheses of a call; a body of the call
// forms has none there.
bool arithmetic_body(const LineCtx &l)
{
  if (punct_is(l, 0, '(') || (l.tk.tok[0].kind == Tok::Op && l.tk.tok[0].ch == '-'))
  {
    return true;
  }
  int depth = 0;
  for (std::uint8_t k = 1; k < l.tk.count; ++k)
  {
    depth += punct_is(l, k, '(') ? 1 : (punct_is(l, k, ')') ? -1 : 0);
    if (depth == 0 && arithmetic_token(l, k))
    {
      return true;
    }
  }
  return false;
}

// A body of the call forms (no SYSTEM call), already tokenized without its trailing ';'.
Problem expression(const Program &p, const LineCtx &l, ReqCall &out)
{
  if (l.tk.count == 0)
  {
    return Problem(); // `return` alone: nil
  }
  Literal lit;
  if (l.tk.count == 1 && literal_token(l.text, l.tk.tok[0], lit))
  {
    out.args[0] = literal_value(lit);
    out.argc = 1;
    return lit.bad ? Problem(AnomalyKind::Unsupported) : Problem();
  }
  if (arithmetic_body(l))
  {
    // The whole body is one expression (P-47): its value is the answer.
    std::uint8_t i = 0;
    const Problem problem = one_value(p, l, i, out.args[0], out.items);
    if (problem)
    {
      return problem;
    }
    out.argc = 1;
    return i + 1 == l.tk.count ? Problem() : Problem(AnomalyKind::Unsupported);
  }
  return l.tk.tok[0].kind == Tok::Name ? name_expression(p, l, out) : Problem(AnomalyKind::Unsupported);
}

// One `{OBJ, f}` entry whose '{' is the current token; leaves the cursor on its '}'.
Problem list_item(const Program &p, Cursor &c)
{
  if (!c.next() || c.t.kind != Tok::Name)
  {
    return AnomalyKind::Unsupported;
  }
  const Problem target = check_req_object(p, find_object(p, c.view()));
  if (target)
  {
    return target;
  }
  std::uint8_t feature = 0;
  if (!c.next() || !c.separator() || !next_index(c, feature) || !c.next())
  {
    return AnomalyKind::Unsupported;
  }
  if (c.separator() && !c.next())
  {
    return AnomalyKind::Unsupported;
  }
  return c.punct('}') ? Problem() : Problem(AnomalyKind::Unsupported);
}

// A `"<name>"` entry, the current token: the global of that name (overview.md 7.7, confirmed on a CLU): a declared
// variable or nil, refused for an object or a CLU global; a name written with an escape is refused, so reading the
// list again (list_entry) sees the same text.
Problem list_name(const Program &p, Cursor &c)
{
  if (c.r != c.t.pos + c.t.len + 1u)
  {
    return AnomalyKind::Unsupported;
  }
  const std::string_view name = c.view();
  return find_object(p, name) != kNone || known_global(name) ? Problem(AnomalyKind::UserVariable) : Problem();
}

// The `{{OBJ,f},...}` list whose outer '{' is the current token; leaves the cursor on its '}' and fills `list`.
Problem list(const Program &p, Cursor &c, ReqList &list)
{
  const std::uint16_t from = c.t.pos;
  list.count = 0;
  bool need_entry = false; // after a separator only an entry or the closing '}' may follow
  for (;;)
  {
    if (!c.next())
    {
      return AnomalyKind::Unsupported;
    }
    if (c.punct('}'))
    {
      break;
    }
    if (list.count > 0 && !need_entry)
    {
      if (!c.separator())
      {
        return AnomalyKind::Unsupported;
      }
      need_entry = true;
      continue;
    }
    if (list.count == 0xFFFFu || (!c.punct('{') && c.t.kind != Tok::String))
    {
      return AnomalyKind::Unsupported;
    }
    const Problem item = c.t.kind == Tok::String ? list_name(p, c) : list_item(p, c);
    if (item)
    {
      return item;
    }
    ++list.count;
    need_entry = false;
  }
  list.text = c.text + from;
  list.len = static_cast<std::uint16_t>(c.r - from);
  return Problem();
}

// The last argument of clientRegister / fetchValues: a list, or a literal (error:8 on the CLU, F-34).
Problem last_argument(const Program &p, Cursor &c, ReqCall &out)
{
  if (!c.next())
  {
    return AnomalyKind::Unsupported;
  }
  if (c.punct('{'))
  {
    out.has_list = true;
    return list(p, c, out.list);
  }
  Literal lit;
  if (literal_token(c.text, c.t, lit))
  {
    return lit.bad ? Problem(AnomalyKind::Unsupported) : Problem();
  }
  if (c.t.kind == Tok::Name)
  {
    return find_object(p, c.view()) != kNone ? AnomalyKind::Unsupported : AnomalyKind::UserVariable;
  }
  return AnomalyKind::Unsupported;
}

// `"ip", port, id` of clientRegister / clientDestroy; port and id cast as the Lua engine casts luaL_checkinteger
// (script_load.cpp system_client_register / system_client_destroy).
Problem client_key(Cursor &c, ReqCall &out)
{
  std::int64_t port = 0;
  if (!c.next() || c.t.kind != Tok::String)
  {
    return AnomalyKind::Unsupported;
  }
  out.ip = c.view();
  if (!c.next_punct(',') || !next_integer(c, port) || !c.next_punct(',') || !next_integer(c, out.id_value))
  {
    return AnomalyKind::Unsupported;
  }
  out.port = static_cast<std::uint16_t>(port);
  out.id = static_cast<std::uint32_t>(out.id_value);
  return Problem();
}

// Arguments of SYSTEM:<fn>( after the '(' up to the closing ')'.
Problem system_args(const Program &p, Cursor &c, std::string_view fn, ReqCall &out)
{
  Problem problem;
  if (fn == "fetchValues")
  {
    out.form = ReqForm::FetchValues;
    problem = last_argument(p, c, out);
  }
  else if (fn == "clientRegister")
  {
    out.form = ReqForm::ClientRegister;
    problem = client_key(c, out);
    if (!problem)
    {
      problem = c.next_punct(',') ? last_argument(p, c, out) : Problem(AnomalyKind::Unsupported);
    }
  }
  else if (fn == "clientDestroy")
  {
    out.form = ReqForm::ClientDestroy;
    problem = client_key(c, out);
  }
  else
  {
    return AnomalyKind::Unsupported; // mqttRegister, Wait, ... (Z-700)
  }
  if (problem)
  {
    return problem;
  }
  return c.next_punct(')') ? Problem() : Problem(AnomalyKind::Unsupported);
}

// `SYSTEM:<fn>(...)` or `SYSTEM.<fn>(...)`, the cursor after the name SYSTEM; an optional ';' may end it.
Problem system_call(const Program &p, Cursor &c, ReqCall &out)
{
  if (!c.next() || !(c.punct(':') || c.punct('.')) || !c.next() || c.t.kind != Tok::Name)
  {
    return AnomalyKind::Unsupported;
  }
  const std::string_view fn = c.view();
  if (!c.next_punct('('))
  {
    return AnomalyKind::Unsupported;
  }
  const Problem args = system_args(p, c, fn, out);
  if (args)
  {
    return args;
  }
  if (c.next() && (!c.punct(';') || c.next()))
  {
    return AnomalyKind::Unsupported;
  }
  return c.bad ? Problem(AnomalyKind::Unsupported) : Problem();
}

// Appends the tokens of a call-form body from the current token on to `tk` (at most kMaxTokens in all) and drops one
// trailing ';'.
Problem collect(Cursor &c, Tokens &tk)
{
  tk.tok[tk.count++] = c.t;
  while (c.next())
  {
    if (tk.count == kMaxTokens)
    {
      return AnomalyKind::Unsupported;
    }
    tk.tok[tk.count++] = c.t;
  }
  if (c.bad)
  {
    return AnomalyKind::Unsupported;
  }
  const Token &last = tk.tok[tk.count - 1];
  if (last.kind == Tok::Punct && last.ch == ';')
  {
    --tk.count;
  }
  return Problem();
}

} // namespace

// A body that opens with '(': the template forms when the next token is the name `function` (req_templates.h), else
// the tokens of the call forms (the '(' and the token after it, already scanned on `peek`, kept as they are).
Problem parenthesised(const Program &p, char *body, Cursor &c, ReqCall &out)
{
  Cursor peek = c;
  Tokens tk;
  tk.tok[0] = c.t;
  tk.count = 1;
  if (peek.next())
  {
    if (peek.t.kind == Tok::Name && peek.view() == "function")
    {
      return parse_template(p, peek, out);
    }
    const Problem problem = collect(peek, tk);
    return problem ? problem : expression(p, LineCtx{body, tk, 0}, out);
  }
  if (peek.bad)
  {
    return AnomalyKind::Unsupported;
  }
  return expression(p, LineCtx{body, tk, 0}, out);
}

// Parses one body: the length cap, then SYSTEM calls and the template forms on the token stream and every other form
// on one token array.
ReqParse parse_req(const Program &p, char *body, std::size_t len, ReqCall &out)
{
  out = ReqCall{};
  if (len > kReqBodyMax)
  {
    return refuse(AnomalyKind::LineTooLong);
  }
  Cursor c{body, static_cast<std::uint16_t>(len)};
  if (!c.next())
  {
    return c.bad ? refuse(AnomalyKind::Unsupported) : accept(); // only blanks and comments: nil
  }
  Problem problem;
  if (c.t.kind == Tok::Name && c.view() == "SYSTEM")
  {
    problem = system_call(p, c, out);
  }
  else if (c.punct('('))
  {
    problem = parenthesised(p, body, c, out);
  }
  else
  {
    Tokens tk;
    problem = collect(c, tk);
    if (!problem)
    {
      problem = expression(p, LineCtx{body, tk, 0}, out);
    }
  }
  if (problem)
  {
    out = ReqCall{};
    return refuse(*problem);
  }
  return accept();
}

// Next entry of an accepted list: a `"<name>"` (its variable, kNone without one) or the name token of `{OBJ, f}` and
// the numeral after its separator.
bool list_entry(const Program &p, const ReqList &list, std::uint16_t &cursor, ReqEntry &e, std::string_view *name)
{
  if (list.text == nullptr)
  {
    return false;
  }
  // Its strings have no escape (list_name), so scanning it again decodes nothing.
  Cursor c{list.text, list.len, cursor};
  while (c.next())
  {
    e = ReqEntry{};
    if (name != nullptr)
    {
      *name = std::string_view();
    }
    if (c.t.kind == Tok::String)
    {
      e.var = find_variable(p, c.view());
      if (name != nullptr && e.var == kNone)
      {
        *name = c.view();
      }
      cursor = c.r;
      return true;
    }
    if (c.t.kind != Tok::Name)
    {
      continue;
    }
    e.object = find_object(p, c.view());
    c.next(); // the separator
    std::uint8_t feature = 0;
    next_index(c, feature);
    e.feature = feature;
    cursor = c.r;
    return true;
  }
  cursor = c.r;
  return false;
}

} // namespace grenton::static_script

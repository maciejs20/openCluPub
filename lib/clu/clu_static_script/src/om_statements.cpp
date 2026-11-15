// Statement grammar of om.lua (om_grammar.h): object and user variable declarations, actions with their arguments,
// and the anomaly kind of every other statement.  Forms from docs/grenton.md F-36, docs/zaleglosci.md Z-740 (OM 1.13.1
// OMLtoLUA / FilesGeneratorFacade) and the production om.lua (of a real OM project).

#include "om_grammar.h"

#include <cstring>

namespace grenton::static_script
{
namespace
{

// The index and the arguments of one call, collected before anything is written to the program.
struct ArgList
{
  Value arg[kMaxArgs + 1];
  std::uint8_t count = 0;
  ExprItems *items = nullptr; // the items of the expression arguments
};

// Globals of the CLU Lua environment whose value getVar would return: the base library and the libraries of
// loadedlibs (F-90: _G, package, coroutine, table, string, math, utf8, SYSTEM, OBJECT, log, global and its
// getMeasurementKey, the constant ff), the functions OM writes into om.lua and main.lua (toboolean, setVar, getVar,
// checkAlive, OnInit) and the `_type` table.
constexpr std::string_view kKnownGlobals[] = {
    "_G",       "_VERSION",  "assert",   "collectgarbage", "dofile",       "error",        "getmetatable",
    "ipairs",   "load",      "loadfile", "next",           "pairs",        "pcall",        "print",
    "rawequal", "rawget",    "rawlen",   "rawset",         "require",      "select",       "setmetatable",
    "tonumber", "tostring",  "type",     "xpcall",         "package",      "coroutine",    "table",
    "string",   "math",      "utf8",     "SYSTEM",         "OBJECT",       "log",          "global",
    "getMeasurementKey",     "ff",       "toboolean",      "setVar",       "getVar",       "checkAlive",
    "OnInit",   "_type",
};

// Token i is a numeral with an integer value 0..0xFFFFFFFF (an IP address or a module serial number); writes it.
bool address_at(const LineCtx &l, std::uint8_t i, std::uint32_t &out)
{
  if (i >= l.tk.count || l.tk.tok[i].kind != Tok::Number)
  {
    return false;
  }
  const Number n = parse_number(text_at(l, i));
  if (n.kind != NumKind::Integer || n.integer < 0 || n.integer > 0xFFFFFFFFLL)
  {
    return false;
  }
  out = static_cast<std::uint32_t>(n.integer);
  return true;
}

// Token i is a numeral with an integer value; writes its 64 bits (a module hardware type).
bool integer_at(const LineCtx &l, std::uint8_t i, std::uint64_t &out)
{
  if (i >= l.tk.count || l.tk.tok[i].kind != Tok::Number)
  {
    return false;
  }
  const Number n = parse_number(text_at(l, i));
  if (n.kind != NumKind::Integer)
  {
    return false;
  }
  out = static_cast<std::uint64_t>(n.integer);
  return true;
}

// Token i is a String equal to `name`.
bool string_is(const LineCtx &l, std::uint8_t i, std::string_view name)
{
  return i < l.tk.count && l.tk.tok[i].kind == Tok::String && text_at(l, i) == name;
}

// Token i is a String; writes its text.
bool string_at(const LineCtx &l, std::uint8_t i, std::string_view &out)
{
  if (i >= l.tk.count || l.tk.tok[i].kind != Tok::String)
  {
    return false;
  }
  out = text_at(l, i);
  return true;
}

// `CLUr:execute(m, "<lua>")` at token i (CLUr a RemoteClu): the value of another CLU (Z-740 (3)); advances i to the
// ')'.
Problem remote_arg(const LineCtx &l, std::uint16_t object, std::uint8_t &i, Value &v)
{
  std::uint8_t method = 0;
  std::string_view body;
  if (!name_is(l, static_cast<std::uint8_t>(i + 2), "execute") || !punct_is(l, static_cast<std::uint8_t>(i + 3), '(') ||
      !small_integer_at(l, static_cast<std::uint8_t>(i + 4), method) ||
      !punct_is(l, static_cast<std::uint8_t>(i + 5), ',') || !string_at(l, static_cast<std::uint8_t>(i + 6), body) ||
      !punct_is(l, static_cast<std::uint8_t>(i + 7), ')'))
  {
    return AnomalyKind::Unsupported;
  }
  v = Value{};
  v.kind = ArgKind::Remote;
  v.object = object;
  v.feature = method;
  v.text = body;
  i = static_cast<std::uint8_t>(i + 7);
  return Problem();
}

// Reads `OBJ:get(feature)` (or a remote value, see remote_arg) at token i (OBJ a name followed by ':'); advances i
// past it.
Problem object_arg(const Program &p, const LineCtx &l, std::uint8_t &i, Value &v, const ArgRules &rules)
{
  const std::uint16_t object = find_object(p, text_at(l, i));
  if (rules.remote && object != kNone && p.t.objects[object].kind == ObjectKind::RemoteClu)
  {
    return remote_arg(l, object, i, v);
  }
  if (!name_is(l, static_cast<std::uint8_t>(i + 2), "get") || !punct_is(l, static_cast<std::uint8_t>(i + 3), '(') ||
      !small_integer_at(l, static_cast<std::uint8_t>(i + 4), v.feature) ||
      !punct_is(l, static_cast<std::uint8_t>(i + 5), ')'))
  {
    return object == kNone ? Problem(AnomalyKind::UnknownObject) : Problem(AnomalyKind::Unsupported);
  }
  const Problem target = check_target(p, object);
  if (target)
  {
    return target;
  }
  v.kind = ArgKind::Get;
  v.object = object;
  i = static_cast<std::uint8_t>(i + 5);
  return Problem();
}

// The variable a getVar / setVar name or a bare name refers to: a declared variable (var), or kNone for a plain
// global om.lua does not declare (P-46: `_G[name]`, nil until a setVar creates it); an object or a CLU global is
// UserVariable (its value is no plain value), a name longer than kVariableNameMax NameTooLong.
Problem variable_of(const Program &p, std::string_view name, std::uint16_t &var)
{
  var = find_variable(p, name);
  if (var != kNone)
  {
    return Problem();
  }
  if (find_object(p, name) != kNone || known_global(name))
  {
    return AnomalyKind::UserVariable;
  }
  return name.size() > kVariableNameMax ? Problem(AnomalyKind::NameTooLong) : Problem();
}

// The value of global `name`: the Var of a declared variable, else a Global read by name at run time.
Value global_arg(std::uint16_t var, std::string_view name)
{
  Value v;
  v.kind = var != kNone ? ArgKind::Var : ArgKind::Global;
  v.object = var;
  v.text = var != kNone ? std::string_view() : name;
  return v;
}

// `getVar("x")` at token i: a Var argument (the helper of om.lua returns _G[name], Z-700); advances i to its ')'.
Problem get_var_arg(const Program &p, const LineCtx &l, std::uint8_t &i, Value &v)
{
  std::string_view name;
  if (!punct_is(l, static_cast<std::uint8_t>(i + 1), '(') || !string_at(l, static_cast<std::uint8_t>(i + 2), name) ||
      !punct_is(l, static_cast<std::uint8_t>(i + 3), ')'))
  {
    return AnomalyKind::Unsupported;
  }
  if (!p.get_var)
  {
    return AnomalyKind::UserCall; // getVar is an undefined global: a runtime error (F-31)
  }
  std::uint16_t var = kNone;
  const Problem problem = variable_of(p, name, var);
  if (problem)
  {
    return problem;
  }
  v = global_arg(var, name);
  i = static_cast<std::uint8_t>(i + 3);
  return Problem();
}

// A name at token i that is no literal: `OBJ:` (a get or a remote value), getVar(...), another call (UserCall), the
// bare name of a declared variable (Var) or of another plain global (Global, P-46); an object is Unsupported, a CLU
// global UserVariable.
Problem name_arg(const Program &p, const LineCtx &l, std::uint8_t &i, Value &v, const ArgRules &rules)
{
  const std::uint8_t next = static_cast<std::uint8_t>(i + 1);
  if (punct_is(l, next, ':'))
  {
    return object_arg(p, l, i, v, rules);
  }
  const std::string_view name = text_at(l, i);
  if (name == "getVar")
  {
    return get_var_arg(p, l, i, v);
  }
  if (punct_is(l, next, '('))
  {
    return is_variable_helper(name) ? AnomalyKind::UserVariable : AnomalyKind::UserCall;
  }
  if (find_object(p, name) != kNone)
  {
    return AnomalyKind::Unsupported;
  }
  std::uint16_t var = kNone;
  const Problem problem = variable_of(p, name, var);
  if (problem)
  {
    return problem;
  }
  v = global_arg(var, name);
  return Problem();
}

// Reads the argument list that opens at token `open` ('(') up to its ')', which must end the line.
Problem arg_list(const Program &p, const LineCtx &l, std::uint8_t open, ArgList &out)
{
  std::uint8_t i = static_cast<std::uint8_t>(open + 1);
  if (punct_is(l, i, ')'))
  {
    return i + 1 == l.tk.count ? Problem() : Problem(AnomalyKind::Unsupported);
  }
  while (i < l.tk.count)
  {
    if (out.count == kMaxArgs + 1)
    {
      return AnomalyKind::Unsupported;
    }
    const Problem problem = one_arg(p, l, i, out.arg[out.count], ArgRules{true, out.items});
    if (problem)
    {
      return problem;
    }
    ++out.count;
    ++i;
    if (punct_is(l, i, ')'))
    {
      return i + 1 == l.tk.count ? Problem() : Problem(AnomalyKind::Unsupported);
    }
    if (!punct_is(l, i, ','))
    {
      return AnomalyKind::Unsupported; // an operator outside + - * / (`..`, `%`, a comparison), a table, ...
    }
    ++i;
  }
  return AnomalyKind::Unsupported;
}

// Builds the action of `OBJ:method(args)` from the collected index and arguments.
Problem build_action(const Program &p, std::uint16_t object, std::string_view method, const ArgList &args, Action &a)
{
  if (args.count == 0 || args.arg[0].kind != ArgKind::Integer || args.arg[0].integer < 0 ||
      args.arg[0].integer > 255)
  {
    return AnomalyKind::Unsupported;
  }
  a = Action{};
  a.target = object;
  a.index = static_cast<std::uint8_t>(args.arg[0].integer);
  a.argc = static_cast<std::uint8_t>(args.count - 1);
  for (std::uint8_t k = 0; k < a.argc; ++k)
  {
    a.args[k] = args.arg[k + 1];
  }
  if (method == "set")
  {
    a.kind = ActionKind::Set;
    return args.count == 2 ? Problem() : Problem(AnomalyKind::Unsupported);
  }
  if (method != "execute")
  {
    return AnomalyKind::Unsupported;
  }
  if (p.t.objects[object].kind == ObjectKind::RemoteClu)
  {
    // The text goes to the other CLU verbatim; any other argument shape is not a remote call OM writes.
    a.kind = ActionKind::RemoteExecute;
    return args.count == 2 && args.arg[1].kind == ArgKind::String ? Problem() : Problem(AnomalyKind::Unsupported);
  }
  a.kind = ActionKind::Execute;
  return Problem();
}

// Counting parse: a string literal stored into variable `var` widens its buffer to the literal and its NUL.
void note_text(Program &p, std::uint16_t var, const Value &v)
{
  if (p.fill || var >= p.vars || v.kind != ArgKind::String)
  {
    return;
  }
  Variable &x = p.t.vars[var];
  const std::size_t need = v.text.size() + 1;
  if (need > x.text_cap)
  {
    x.text_cap = static_cast<std::uint16_t>(need < 0xFFFFu ? need : 0xFFFFu);
  }
}

// `setVar("x", arg)` (tokens setVar ( "x" , ... )): the SetVar action of a declared variable (Z-740: OM's setter of
// a user feature), the SetGlobal action of another plain global (P-46: the helper creates it); needs the setVar
// helper of om.lua (else an undefined global, UserCall).
Problem set_var_statement(Program &p, const LineCtx &l, Action &a, ExprItems &items)
{
  ArgList args;
  args.items = &items;
  const Problem list = arg_list(p, l, 1, args);
  if (list)
  {
    return list;
  }
  if (args.count != 2 || args.arg[0].kind != ArgKind::String)
  {
    return AnomalyKind::Unsupported;
  }
  if (!p.set_var)
  {
    return AnomalyKind::UserCall;
  }
  std::uint16_t var = kNone;
  const Problem problem = variable_of(p, args.arg[0].text, var);
  if (problem)
  {
    return problem;
  }
  a = Action{};
  if (var == kNone)
  {
    a.kind = ActionKind::SetGlobal;
    a.argc = 2;
    a.args[0] = args.arg[0];
    a.args[1] = args.arg[1];
    return Problem();
  }
  a.kind = ActionKind::SetVar;
  a.target = var;
  a.argc = 1;
  a.args[0] = args.arg[1];
  note_text(p, var, a.args[0]);
  return Problem();
}

// Object of a 2-argument declaration: (class, "NAME"); Storage for class 44, else a virtual object.
Problem declare_local(const LineCtx &l, std::uint8_t at, Object &o)
{
  if (!small_integer_at(l, at, o.cls) || !string_is(l, static_cast<std::uint8_t>(at + 2), o.name))
  {
    return AnomalyKind::Unsupported;
  }
  o.kind = o.cls == kStorageClass ? ObjectKind::Storage : ObjectKind::Virtual;
  return Problem();
}

// Object of a 3-argument declaration: (0 | 1, ip, "NAME"); only one own CLU.
Problem declare_clu(const Program &p, const LineCtx &l, std::uint8_t at, Object &o)
{
  if (!small_integer_at(l, at, o.cls) || o.cls > kRemoteCluClass ||
      !address_at(l, static_cast<std::uint8_t>(at + 2), o.address) ||
      !string_is(l, static_cast<std::uint8_t>(at + 4), o.name))
  {
    return AnomalyKind::Unsupported;
  }
  o.kind = o.cls == kCluClass ? ObjectKind::Clu : ObjectKind::RemoteClu;
  for (std::uint16_t i = 0; i < p.objects; ++i)
  {
    if (o.kind == ObjectKind::Clu && p.t.objects[i].kind == ObjectKind::Clu)
    {
      return AnomalyKind::Unsupported;
    }
  }
  return Problem();
}

// Object of a 4-argument declaration: a module (2, sn, hw, "<sn hex>") or an element (class, mm_x, index, "NAME").
Problem declare_four(const Program &p, const LineCtx &l, std::uint8_t at, Object &o)
{
  if (!small_integer_at(l, at, o.cls))
  {
    return AnomalyKind::Unsupported;
  }
  const std::uint8_t a2 = static_cast<std::uint8_t>(at + 2);
  const std::uint8_t a3 = static_cast<std::uint8_t>(at + 4);
  const std::uint8_t a4 = static_cast<std::uint8_t>(at + 6);
  if (o.cls == kModuleClass && address_at(l, a2, o.address))
  {
    o.kind = ObjectKind::Module;
    return integer_at(l, a3, o.hw_type) && l.tk.tok[a4].kind == Tok::String ? Problem()
                                                                             : Problem(AnomalyKind::Unsupported);
  }
  if (l.tk.tok[a2].kind != Tok::Name || !small_integer_at(l, a3, o.index) || !string_is(l, a4, o.name))
  {
    return AnomalyKind::Unsupported;
  }
  o.module = find_object(p, text_at(l, a2));
  if (o.module == kNone || p.t.objects[o.module].kind != ObjectKind::Module)
  {
    return AnomalyKind::UnknownObject;
  }
  o.kind = ObjectKind::Element;
  return Problem();
}

// Number of comma-separated single-token arguments of `OBJECT:new(` opening at token `open`, or 0 when the list is
// not of that shape or does not end the line.
std::uint8_t declaration_args(const LineCtx &l, std::uint8_t open)
{
  std::uint8_t n = 0;
  for (std::uint8_t i = static_cast<std::uint8_t>(open + 1); i + 1 < l.tk.count; i = static_cast<std::uint8_t>(i + 2))
  {
    ++n;
    if (punct_is(l, static_cast<std::uint8_t>(i + 1), ')'))
    {
      return i + 2 == l.tk.count ? n : 0;
    }
    if (!punct_is(l, static_cast<std::uint8_t>(i + 1), ','))
    {
      return 0;
    }
  }
  return 0;
}

// Fills the object of a declaration with `n` arguments starting at token `at`.
Problem declare_by_count(const Program &p, const LineCtx &l, std::uint8_t at, std::uint8_t n, Object &o)
{
  switch (n)
  {
  case 2:
    return declare_local(l, at, o);
  case 3:
    return declare_clu(p, l, at, o);
  case 4:
    return declare_four(p, l, at, o);
  default:
    return AnomalyKind::Unsupported;
  }
}

// A new variable `name` at the next index (fill parse: the entry of the counting parse keeps its buffer).
Problem add_variable(Program &p, std::string_view name, std::uint32_t line, std::uint16_t &var)
{
  const std::size_t room = static_cast<std::size_t>(p.t.names_cap - p.names);
  if (p.vars >= p.t.var_cap || p.t.names == nullptr || name.size() + 1 > room)
  {
    return AnomalyKind::TableFull;
  }
  var = p.vars;
  Variable &v = p.t.vars[var];
  const std::uint16_t text = v.text;
  const std::uint16_t cap = v.text_cap;
  v = Variable{};
  if (p.fill)
  {
    v.text = text;
    v.text_cap = cap;
  }
  v.name = p.names;
  v.name_len = static_cast<std::uint8_t>(name.size());
  v.line = line16(line);
  std::memcpy(p.t.names + p.names, name.data(), name.size());
  p.t.names[p.names + name.size()] = '\0';
  p.names = static_cast<std::uint16_t>(p.names + name.size() + 1);
  p.vars = static_cast<std::uint16_t>(p.vars + 1);
  return Problem();
}

} // namespace

// Names that are calls of the OM helpers of user variables, not of user.lua functions.
bool is_variable_helper(std::string_view name)
{
  return name == "setVar" || name == "getVar";
}

// True when `name` is a global of kKnownGlobals or an event function of om.lua (`EventsFor_...`).
bool known_global(std::string_view name)
{
  for (const std::string_view g : kKnownGlobals)
  {
    if (g == name)
    {
      return true;
    }
  }
  return name.starts_with("EventsFor_");
}

// Token t is a literal: a numeral (Integer or Float, `bad` for one the grammar does not read), a string, nil, true or
// false.
bool literal_token(const char *text, const Token &t, Literal &out)
{
  out = Literal{};
  const std::string_view word = token_text(text, t);
  if (t.kind == Tok::Number)
  {
    const Number n = parse_number(word);
    out.kind = n.kind == NumKind::Float ? ArgKind::Float : ArgKind::Integer;
    out.integer = n.integer;
    out.number = n.number;
    out.bad = n.kind == NumKind::Bad;
    return true;
  }
  if (t.kind == Tok::String)
  {
    out.kind = ArgKind::String;
    out.text = word;
    return true;
  }
  if (t.kind == Tok::Name && (word == "nil" || word == "true" || word == "false"))
  {
    out.kind = word == "nil" ? ArgKind::Nil : ArgKind::Boolean;
    out.integer = word == "true" ? 1 : 0;
    return true;
  }
  return false;
}

// The value of a literal token.
Value literal_value(const Literal &lit)
{
  Value v;
  v.kind = lit.kind;
  v.integer = lit.integer;
  v.number = lit.number;
  v.text = lit.text;
  return v;
}

namespace
{

// One operand at token i: a literal, else a name form (name_arg); any other token (a table, an operator) is
// Unsupported.  Advances i to its last token.
Problem operand_arg(const Program &p, const LineCtx &l, std::uint8_t &i, Value &v, const ArgRules &rules)
{
  Literal lit;
  if (literal_token(l.text, l.tk.tok[i], lit))
  {
    v = literal_value(lit);
    return lit.bad ? Problem(AnomalyKind::Unsupported) : Problem();
  }
  if (l.tk.tok[i].kind != Tok::Name)
  {
    return AnomalyKind::Unsupported; // a table `{OBJ,n}` (Z-740 (6)), an operator, ...
  }
  return name_arg(p, l, i, v, rules);
}

// Lua binary priorities (lparser.c priority[]): + - 10, * / 11; the unary minus 12 binds tighter than both.
constexpr std::uint8_t kAddPriority = 10;
constexpr std::uint8_t kMulPriority = 11;
// Deepest parenthesis nesting read: a bound of the recursive reader (the token line holds kMaxTokens tokens).
constexpr std::uint8_t kNestMax = 8;

// Reader of one arithmetic expression into reverse Polish items (P-47): precedence climbing over the tokens of the
// line, the operands read by operand_arg().  The lexer joins a '-' written right before a digit to the numeral
// (lua_lexer.h), so such a numeral where an operator is due is the binary minus and the numeral after it, as Lua
// reads `x -5`.
struct ExprReader
{
  const Program &p;
  const LineCtx &l;
  const ArgRules &rules;
  std::uint8_t i;           // next token
  Value item[kExprItemsMax]; // the items of this expression
  std::uint8_t count = 0;
  std::uint8_t depth = 0;   // operand stack depth after the items so far
  std::uint8_t nest = 0;
  bool numeral_minus = false; // token i is a negative numeral whose '-' was read as the binary minus
  bool has_operator = false;

  // A reader from token `at` of line `line` against `program`.
  ExprReader(const Program &program, const LineCtx &line, const ArgRules &arg_rules, std::uint8_t at)
      : p(program), l(line), rules(arg_rules), i(at)
  {
  }

  // Appends one item and follows the stack depth (an operand pushes, a binary operator pops one); false when the
  // items or the depth pass their limits.
  Problem emit(const Value &v)
  {
    const std::uint8_t room = static_cast<std::uint8_t>(kExprItemsMax - rules.expr->count);
    if (count >= room)
    {
      return AnomalyKind::Unsupported;
    }
    if (v.kind != ArgKind::Op)
    {
      ++depth;
    }
    else if (v.feature != static_cast<std::uint8_t>(ExprOp::Neg))
    {
      --depth;
    }
    item[count++] = v;
    return depth > kExprDepthMax ? Problem(AnomalyKind::Unsupported) : Problem();
  }

  // An operator item.
  Problem emit_op(ExprOp op)
  {
    Value v;
    v.kind = ArgKind::Op;
    v.feature = static_cast<std::uint8_t>(op);
    has_operator = true;
    return emit(v);
  }

  // The binary operator at token i, if any, and its priority (0: none).
  std::uint8_t binary_at(ExprOp &op) const
  {
    if (i >= l.tk.count)
    {
      return 0;
    }
    const Token &t = l.tk.tok[i];
    if (t.kind == Tok::Number && l.text[t.pos] == '-')
    {
      op = ExprOp::Sub;
      return kAddPriority;
    }
    if (t.kind != Tok::Op)
    {
      return 0;
    }
    switch (t.ch)
    {
    case '+':
      op = ExprOp::Add;
      return kAddPriority;
    case '-':
      op = ExprOp::Sub;
      return kAddPriority;
    case '*':
      op = ExprOp::Mul;
      return kMulPriority;
    case '/':
      op = ExprOp::Div;
      return kMulPriority;
    default:
      return 0;
    }
  }

  // A negative numeral read without its '-' (the binary minus took it).
  Problem numeral_after_minus()
  {
    numeral_minus = false;
    const Token &t = l.tk.tok[i];
    const Number n = parse_number(std::string_view(l.text + t.pos + 1, t.len - 1u));
    if (n.kind == NumKind::Bad)
    {
      return AnomalyKind::Unsupported;
    }
    Value v;
    v.kind = n.kind == NumKind::Float ? ArgKind::Float : ArgKind::Integer;
    v.integer = n.integer;
    v.number = n.number;
    ++i;
    return emit(v);
  }

  // A primary: a parenthesised expression or one operand.
  Problem primary()
  {
    if (i >= l.tk.count)
    {
      return AnomalyKind::Unsupported;
    }
    if (numeral_minus)
    {
      return numeral_after_minus();
    }
    if (punct_is(l, i, '('))
    {
      if (++nest > kNestMax)
      {
        return AnomalyKind::Unsupported;
      }
      ++i;
      const Problem inner = expression(1);
      if (inner || !punct_is(l, i, ')'))
      {
        return inner ? inner : Problem(AnomalyKind::Unsupported);
      }
      ++i;
      --nest;
      return Problem();
    }
    Value v;
    const Problem problem = operand_arg(p, l, i, v, rules);
    if (problem)
    {
      return problem;
    }
    ++i;
    return emit(v);
  }

  // A unary minus chain, then its primary.
  Problem unary()
  {
    if (i < l.tk.count && l.tk.tok[i].kind == Tok::Op && l.tk.tok[i].ch == '-')
    {
      ++i;
      const Problem operand = unary();
      return operand ? operand : emit_op(ExprOp::Neg);
    }
    return primary();
  }

  // Operators of priority `min` or more after a unary operand, left-associative (lparser.c subexpr).
  Problem expression(std::uint8_t min)
  {
    const Problem left = unary();
    if (left)
    {
      return left;
    }
    ExprOp op = ExprOp::Add;
    for (std::uint8_t prio = binary_at(op); prio != 0 && prio >= min; prio = binary_at(op))
    {
      if (l.tk.tok[i].kind == Tok::Number)
      {
        numeral_minus = true; // the token stays: its digits are the right operand
      }
      else
      {
        ++i;
      }
      const ExprOp taken = op;
      const Problem right = expression(static_cast<std::uint8_t>(prio + 1));
      if (right)
      {
        return right;
      }
      const Problem emitted = emit_op(taken);
      if (emitted)
      {
        return emitted;
      }
    }
    return Problem();
  }
};

} // namespace

// One argument: an operand, or with rules.expr an expression (ExprReader); a single operand stays itself.
Problem one_arg(const Program &p, const LineCtx &l, std::uint8_t &i, Value &v, const ArgRules &rules)
{
  if (rules.expr == nullptr)
  {
    return operand_arg(p, l, i, v, rules);
  }
  ExprReader r(p, l, rules, i);
  const Problem problem = r.expression(1);
  if (problem)
  {
    return problem;
  }
  i = static_cast<std::uint8_t>(r.i - 1);
  if (!r.has_operator)
  {
    v = r.item[0];
    return Problem();
  }
  ExprItems &out = *rules.expr;
  v = Value{};
  v.kind = ArgKind::Expr;
  v.object = out.count;
  v.feature = r.count;
  for (std::uint8_t k = 0; k < r.count; ++k)
  {
    out.item[out.count++] = r.item[k];
  }
  return Problem();
}

// Token i is a Number with an integer value 0..255; writes it.
bool small_integer_at(const LineCtx &l, std::uint8_t i, std::uint8_t &out)
{
  if (i >= l.tk.count || l.tk.tok[i].kind != Tok::Number)
  {
    return false;
  }
  const Number n = parse_number(text_at(l, i));
  if (n.kind != NumKind::Integer || n.integer < 0 || n.integer > 255)
  {
    return false;
  }
  out = static_cast<std::uint8_t>(n.integer);
  return true;
}

// Token i is the name `name`.
bool name_is(const LineCtx &l, std::uint8_t i, std::string_view name)
{
  return i < l.tk.count && l.tk.tok[i].kind == Tok::Name && text_at(l, i) == name;
}

// Token i is the punctuation `c`.
bool punct_is(const LineCtx &l, std::uint8_t i, char c)
{
  return i < l.tk.count && l.tk.tok[i].kind == Tok::Punct && l.tk.tok[i].ch == c;
}

// Text of token i ("" past the end).
std::string_view text_at(const LineCtx &l, std::uint8_t i)
{
  return i < l.tk.count ? token_text(l.text, l.tk.tok[i]) : std::string_view();
}

// `NAME = OBJECT:new(` opens the line.
bool is_declaration(const LineCtx &l)
{
  return l.tk.count > 0 && l.tk.tok[0].kind == Tok::Name && punct_is(l, 1, '=') && name_is(l, 2, "OBJECT") &&
         punct_is(l, 3, ':') && name_is(l, 4, "new") && punct_is(l, 5, '(');
}

// Adds the object of a declaration line (is_declaration() true); the fill parse keeps the slots of the entry.
Problem parse_declaration(Program &p, const LineCtx &l)
{
  const std::string_view name = text_at(l, 0);
  if (name.size() > kObjectNameMax)
  {
    return AnomalyKind::NameTooLong;
  }
  if (find_object(p, name) != kNone || find_variable(p, name) != kNone)
  {
    return AnomalyKind::Unsupported; // OM declares every object once
  }
  Object o;
  std::memcpy(o.name, name.data(), name.size());
  const Problem shape = declare_by_count(p, l, 6, declaration_args(l, 5), o);
  if (shape)
  {
    return shape;
  }
  if (p.objects >= p.t.object_cap)
  {
    return AnomalyKind::TableFull;
  }
  o.line = line16(l.number);
  Object &entry = p.t.objects[p.objects++];
  if (p.fill)
  {
    o.events = entry.events;
    o.slots = entry.slots;
  }
  entry = o;
  return o.kind == ObjectKind::Virtual ? Problem(AnomalyKind::VirtualObject) : Problem();
}

// `NAME = <literal>` with three tokens.
bool is_variable_declaration(const LineCtx &l)
{
  Literal lit;
  return l.tk.count == 3 && l.tk.tok[0].kind == Tok::Name && punct_is(l, 1, '=') &&
         literal_token(l.text, l.tk.tok[2], lit) && text_at(l, 0) != "_type";
}

// The variable of a declaration (a second declaration of the same name only assigns again, as in Lua) and the
// Assign action of the value.
Problem declare_variable(Program &p, const LineCtx &l, Action &assign)
{
  const std::string_view name = text_at(l, 0);
  Literal lit;
  literal_token(l.text, l.tk.tok[2], lit);
  if (lit.bad)
  {
    return AnomalyKind::Unsupported;
  }
  if (name.size() > kVariableNameMax)
  {
    return AnomalyKind::NameTooLong;
  }
  if (find_object(p, name) != kNone || known_global(name))
  {
    return AnomalyKind::Unsupported; // an object or a CLU global overwritten: not a user variable OM writes
  }
  std::uint16_t var = find_variable(p, name);
  if (var == kNone)
  {
    const Problem added = add_variable(p, name, l.number, var);
    if (added)
    {
      return added;
    }
  }
  assign = Action{};
  assign.kind = ActionKind::Assign;
  assign.target = var;
  assign.argc = 1;
  assign.args[0] = literal_value(lit);
  note_text(p, var, assign.args[0]);
  return Problem();
}

// `_type [ "NAME" ] = "<type>"`.
bool is_type_entry(const LineCtx &l)
{
  return l.tk.count == 6 && name_is(l, 0, "_type") && punct_is(l, 1, '[') && l.tk.tok[2].kind == Tok::String &&
         punct_is(l, 3, ']') && punct_is(l, 4, '=') && l.tk.tok[5].kind == Tok::String;
}

// The type of a declared variable (OM writes the entry right after the declaration, Z-740); a name om.lua does not
// declare is UserVariable, a text that is no OM type Unsupported (setVar would put it into `t`, P-46).
Problem parse_type_entry(Program &p, const LineCtx &l)
{
  const std::uint16_t var = find_variable(p, text_at(l, 2));
  if (var == kNone)
  {
    return AnomalyKind::UserVariable;
  }
  VarType type = VarType::None;
  if (!var_type_of(text_at(l, 5), type))
  {
    return AnomalyKind::Unsupported;
  }
  p.t.vars[var].type = type;
  return Problem();
}

// `NAME:NAME(` opens the line.
bool is_method_call(const LineCtx &l)
{
  return l.tk.count > 3 && l.tk.tok[0].kind == Tok::Name && punct_is(l, 1, ':') && l.tk.tok[2].kind == Tok::Name &&
         punct_is(l, 3, '(');
}

// `setVar(` opens the line.
bool is_set_var_call(const LineCtx &l)
{
  return name_is(l, 0, "setVar") && punct_is(l, 1, '(');
}

// Object checks of an action target or a `get` source.
Problem check_target(const Program &p, std::uint16_t object)
{
  if (object == kNone)
  {
    return AnomalyKind::UnknownObject;
  }
  return p.t.objects[object].kind == ObjectKind::Virtual ? Problem(AnomalyKind::VirtualObject) : Problem();
}

// One statement line: setVar or a method call of an object.
Problem parse_statement(Program &p, const LineCtx &l, Action &a, ExprItems &items)
{
  items.count = 0;
  if (is_set_var_call(l))
  {
    return set_var_statement(p, l, a, items);
  }
  const std::uint16_t object = find_object(p, text_at(l, 0));
  const Problem target = check_target(p, object);
  if (target)
  {
    return target;
  }
  ArgList args;
  args.items = &items;
  const Problem problem = arg_list(p, l, 3, args);
  return problem ? problem : build_action(p, object, text_at(l, 2), args, a);
}

// Kind of anomaly of any other statement.
AnomalyKind classify_other(const Program &p, const LineCtx &l)
{
  if (l.tk.count < 2 || l.tk.tok[0].kind != Tok::Name)
  {
    return AnomalyKind::Unsupported;
  }
  const std::string_view first = text_at(l, 0);
  if (punct_is(l, 1, '('))
  {
    if (is_variable_helper(first))
    {
      return AnomalyKind::UserVariable;
    }
    return find_object(p, first) != kNone ? AnomalyKind::Unsupported : AnomalyKind::UserCall;
  }
  // `X = <no literal>` and `_type[...]` of no declared variable: a global the static engine keeps no value of.
  const bool assignment = punct_is(l, 1, '=') && find_object(p, first) == kNone;
  const bool type_entry = first == "_type" && punct_is(l, 1, '[');
  return assignment || type_entry ? AnomalyKind::UserVariable : AnomalyKind::Unsupported;
}

} // namespace grenton::static_script

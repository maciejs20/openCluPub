#pragma once

// Statement grammar of om.lua for the static engine (internal to clu_static_script; used by om_parser.cpp and
// name_scan.cpp, the literals, arguments and helper names also by req_grammar.cpp): one tokenized line is matched
// against the forms Object Manager writes (docs/grenton.md F-36, docs/zaleglosci.md Z-740): object declarations
// `X = OBJECT:new(...)`, user variable declarations `x = <literal>` with their `_type["x"] = "<type>"` entry,
// actions `OBJ:execute(i, args)`, `OBJ:set(f, arg)`, remote `CLUn:execute(0, "<lua>")`, `setVar("x", arg)`,
// arguments (literals, `OBJ:get(f)`, `getVar("x")` or the bare name of a declared variable, `CLUn:execute(m,
// "<lua>")` as a value of another CLU), and the kind of anomaly of any other line.  The fixed OM helper functions
// (toboolean, setVar, getVar) are matched by their exact text (om_boilerplate.cpp).
// Pure logic on the caller's Program; callable from any task, one Program per caller.

#include <cstdint>
#include <optional>
#include <string_view>

#include "lua_lexer.h"
#include "static_program.h"

namespace grenton::static_script
{

// One tokenized line: `text` holds the decoded strings the tokens point into.
struct LineCtx
{
  const char *text;
  const Tokens &tk;
  std::uint32_t number;
};

// Why a statement is not run; no value = accepted.
using Problem = std::optional<AnomalyKind>;

// Token i is the name `name`.
bool name_is(const LineCtx &l, std::uint8_t i, std::string_view name);
// Token i is the punctuation `c`.
bool punct_is(const LineCtx &l, std::uint8_t i, char c);
// Text of token i ("" past the end).
std::string_view text_at(const LineCtx &l, std::uint8_t i);
// Token i is a numeral with an integer value 0..255 (an index of a method, feature or event); writes it.
bool small_integer_at(const LineCtx &l, std::uint8_t i, std::uint8_t &out);

// One literal token (literal_token()): its kind (Nil, Boolean, Integer, Float or String) and value; a String's
// decoded text points into the tokenized buffer.
struct Literal
{
  ArgKind kind = ArgKind::Nil;
  std::int64_t integer = 0; // Boolean (0 or 1), Integer
  double number = 0.0;      // Float
  std::string_view text;    // String
  bool bad = false;         // a numeral the static grammar does not read (Unsupported)
};
// Token `t` of `text` is a literal (numeral, string, nil, true, false); fills `out`.  Shared by the om.lua
// arguments and the req: bodies (req_grammar.h).
bool literal_token(const char *text, const Token &t, Literal &out);
// The value of a literal.
Value literal_value(const Literal &lit);
// `name` is setVar or getVar, the OM helpers of user variables, not a user.lua function.
bool is_variable_helper(std::string_view name);

// Globals of the CLU Lua environment whose value is no plain value (F-90 loadedlibs, the OM helpers, checkAlive,
// OnInit, `_type`, an event function `EventsFor_...`): a getVar of such a name is refused.
bool known_global(std::string_view name);

// How to read one argument: the program it refers to, whether it may be a value of another CLU (an action of
// om.lua: yes; a req: body: no, the CLU's execute(0, ...) only waits inside an event coroutine, F-33) and where the
// items of an arithmetic expression go (nullptr: no expression, P-47).
struct ArgRules
{
  bool remote = true;
  ExprItems *expr = nullptr;
};

// Reads one argument at token i into `v` and advances i to its last token: a literal, `OBJ:get(f)` of a local
// object, `getVar("x")` or the bare name of a declared variable (Var, needs the getVar helper for getVar),
// `CLUr:execute(m, "<lua>")` (Remote, when `rules.remote`), or with `rules.expr` an arithmetic expression of these
// operands with + - * /, unary minus and parentheses in Lua precedence (Expr, its items appended to `rules.expr`;
// P-47, Z-740 (5)).  A parenthesised single operand is that operand.
Problem one_arg(const Program &p, const LineCtx &l, std::uint8_t &i, Value &v, const ArgRules &rules);
// `NAME = OBJECT:new(` opens the line.
bool is_declaration(const LineCtx &l);
// Adds the object of a declaration line (in the fill parse the object at the same index keeps its slots).  A
// virtual object is added and reported (VirtualObject), so later lines that use it are recognised.
Problem parse_declaration(Program &p, const LineCtx &l);

// `NAME = <literal>` (three tokens): the OM declaration of a user variable.
bool is_variable_declaration(const LineCtx &l);
// Adds the variable of a declaration line (in the fill parse the variable at the same index keeps its buffer) and
// writes the Assign action of its start value into `assign`.
Problem declare_variable(Program &p, const LineCtx &l, Action &assign);
// `_type["NAME"] = "<type>"`.
bool is_type_entry(const LineCtx &l);
// Sets the type of a declared variable from its _type entry.
Problem parse_type_entry(Program &p, const LineCtx &l);

// `NAME:NAME(` opens the line.
bool is_method_call(const LineCtx &l);
// `setVar(` opens the line.
bool is_set_var_call(const LineCtx &l);
// Builds the action of a statement line `OBJ:execute(...)`, `OBJ:set(...)` or `setVar("x", arg)` with its
// arguments into `a` and the items of its expressions into `items` (nothing is written to the program; the counting
// parse widens the string buffer of a variable that gets a string literal).
Problem parse_statement(Program &p, const LineCtx &l, Action &a, ExprItems &items);
// Checks the object of a method call (`OBJ:` at token 0) for an action: unknown or virtual give the anomaly kind.
Problem check_target(const Program &p, std::uint16_t object);

// Kind of anomaly of a line that is neither a declaration nor an action in its place (user call, user variable,
// unsupported construct).
AnomalyKind classify_other(const Program &p, const LineCtx &l);

// Change of the Lua block depth by a line, over all its words: +1 per `function`, `if`, `do`, `repeat` (also an
// anonymous `function` later in the line), -1 per `end` / `until`.  Used only to find where an unsupported block
// ends; every line inside it is an anomaly all the same.
int block_delta(const LineCtx &l);
// From the first word of a line that could not be tokenized (too long, bad string): +1 for a line opening a block
// (if, for, while, function, repeat, do, local function), -1 for `end` / `until`.
int block_delta_raw(std::string_view line);

// Expected text of one OM helper function (toboolean, setVar, getVar), line by line without indentation.
struct Boilerplate
{
  const std::string_view *lines;
  std::uint8_t count;
};
// Which OM helper a Boilerplate is.
enum class Helper : std::uint8_t
{
  None,
  ToBoolean,
  SetVar,
  GetVar,
};
// The helper whose first line is `line`, or nullptr.
const Boilerplate *boilerplate_for(std::string_view line);
// Which helper `helper` is.
Helper helper_kind(const Boilerplate *helper);
// `_type = {}`: the OM line that opens the setVar type table (no user variable by itself).
bool is_type_table_line(std::string_view line);

} // namespace grenton::static_script

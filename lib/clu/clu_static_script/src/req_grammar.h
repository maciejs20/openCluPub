#pragma once

// Grammar of req: bodies for the static engine (LITE, A-104): the Lua expression another CLU, Object Manager or a
// client sends in `req:<ip>:<session>:<body>` (the CLU runs `return <body>`, docs/grenton.md F-31), read into plain
// data after the body rewrites of lib/proto/grenton_proto client_source.h (F-34).  The forms, each with an optional
// trailing `;` (`return x;` is valid Lua):
//
//   (empty)                                  -> nil (`return` without a value)
//   <literal>                                -> the literal (number, string, nil, true, false; P-10 table of
//                                               docs/grenton-pomiary.md)
//   checkAlive()                             -> the checkAlive() answer of main.lua (F-39, F-44)
//   OBJ:get(f)                               -> feature f of OBJ (OM firmware view CLU<SN>:get(17), P-20; remote
//                                               `ROL5534:get(0)` texts of the production om.lua 1029-1079)
//   OBJ:set(f, arg)                          -> set (cluBridge translator `OBJ:set(idx,...)`)
//   OBJ:execute(m[, arg, ...])               -> execute, at most kMaxArgs arguments (production om.lua 983
//                                               `DOU4914:execute(0)`; OM `STO99999:execute(3,1)`)
//   SYSTEM:clientRegister("ip", port, id, {{OBJ,f},...})   (OM property view, docs/grenton-pomiary.md run 3, F-34)
//   SYSTEM:clientDestroy("ip", port, id)                   (OM, run 3; F-34)
//   SYSTEM:fetchValues({{OBJ,f},...})                      (OM `{{STO99999,1}}`, run 4; F-34)
//   getVar("<name>")                         -> the value of the global through the OM helper `return _G[name]`
//                                               (production om.lua 828-830): a declared user variable, or a global a
//                                               setVar created (nil before, F-90; Z-700, P-46); refused for an object
//                                               or a global of the CLU environment and without the helper
//   <name>                                   -> the same global (the bare name)
//   setVar("<name>", arg)                    -> nil (setVar returns nothing): the global set through the OM helper
//                                               with the conversion of its _type (Z-740), created when om.lua does not
//                                               declare it (P-46); refused for an object or a CLU global and without
//                                               the helper
//   <expression>                             -> an arithmetic expression of arguments (P-47, below)
//   (function() local pan_allowed ... end)() -> Names: the discovery body of cluBridge (src/grenton/expressions.js),
//                                               read by its parameters (allow-list, prefixes, PAN filter, limit)
//   (function() local alive|q ... end)()     -> Health: the health body of cluBridge (src/health/expression.js),
//                                               read by its parameters (alive block, `q` entries, return line);
//                                               a `q` entry naming a virtual object (VirtualObject) or a remote CLU
//                                               (Unsupported) refuses the whole body (A-104, op. 2026-10-26);
//                                               every other `(function() ...` shape is refused (req_templates.h)
//
// An argument is a literal, `OBJ:get(f)`, `getVar("x")`, the bare name of a declared variable, or an arithmetic
// expression of these with + - * /, unary minus and parentheses (lua_arith.h, Lua precedence); an index (f, m) an
// integer numeral 0..255.  SYSTEM functions may also be called with '.' (the CLU and the Lua engine read their
// arguments from the top of the stack, F-34); a list may use ',' or ';' and a trailing separator (Lua table
// constructors), its entries `{OBJ,f}` or the text name of a global (`"x"`: a declared variable, else nil;
// docs/clu-firmware/reference/overview.md 7.7); its last argument may be a non-table literal (the CLU answers
// error:8, F-34).  OBJ is a declared object of the program other than a remote CLU (its execute waits for the other
// CLU, F-33) or a virtual object (A-103).  Every other body is refused with the anomaly kind of the static engine
// (A-104: no answer, counted); the forms not confirmed or not run are in docs/zaleglosci.md Z-700 and Z-740.
// Pure logic; the body buffer is the caller's (strings are decoded in place); any task, one call at a time per body.

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "static_program.h"

namespace grenton::static_script
{

// Longest body run: the CLU reads a datagram of up to 2047 bytes (docs/grenton.md F-32, UDPS_MAX_MESSAGE_SIZE) and
// the Lua engine refuses a longer body (Vm::kMaxBody, lib/clu/grenton_runtime/src/req_eval.h): LineTooLong.
constexpr std::size_t kReqBodyMax = 2047;

// What a body does.
enum class ReqForm : std::uint8_t
{
  Value,          // a literal (args[0]); an empty body is Nil
  CheckAlive,     // checkAlive()
  Get,            // OBJ:get(index)
  Set,            // OBJ:set(index, args[0])
  Execute,        // OBJ:execute(index, args[0 .. argc))
  ClientRegister, // SYSTEM:clientRegister(ip, port, id, list)
  ClientDestroy,  // SYSTEM:clientDestroy(ip, port, id)
  FetchValues,    // SYSTEM:fetchValues(list)
  GetVar,         // getVar("<name>") or the bare name: the variable `var` (kNone: a name without a value, nil)
  SetVar,         // setVar("<name>", args[0]) of the variable `var`
  Names,          // the cluBridge discovery template (req_templates.h): `names:` and the matching objects
  Health,         // the cluBridge health template (req_templates.h): `health:` and the queried features
};

// Return line of the health template: the alive text and the fields, the alive text only, or the fields only.
enum class HealthReturn : std::uint8_t
{
  AliveFields,
  Alive,
  Fields,
};

// The `{{OBJ,f},...}` list of a client call: its text in the body (from '{' to the matching '}') and the entry count;
// read the entries with list_entry().
struct ReqList
{
  char *text = nullptr; // in the caller's body buffer
  std::uint16_t len = 0;
  std::uint16_t count = 0;
};

// One list entry: an object feature (object, feature), a user variable (object kNone, var; the executor's index of
// a global om.lua does not declare once it resolved the name, P-46) or a global without a value (both kNone: nil).
struct ReqEntry
{
  std::uint16_t object = kNone;
  std::uint8_t feature = 0;
  std::uint16_t var = kNone;
};

// A parsed body.
struct ReqCall
{
  ReqForm form = ReqForm::Value;
  std::uint16_t object = kNone; // Get, Set, Execute
  std::uint8_t index = 0;       // feature of Get/Set, method of Execute
  std::uint8_t argc = 0;        // arguments in args
  std::uint16_t var = kNone;    // GetVar, SetVar: the variable
  std::string_view name;        // GetVar, SetVar of a global om.lua does not declare (var kNone): its name (P-46)
  Value args[kMaxArgs];
  // The items of the Expr arguments (an Expr value's `object` indexes them; P-47).
  ExprItems items;
  // Client calls: the address text, the port and id as the Lua engine casts them ((uint16_t) and (uint32_t) of
  // luaL_checkinteger, script_load.cpp system_client_register) and the id as written (clientDestroy answers it).
  std::string_view ip;
  std::uint16_t port = 0;
  std::uint32_t id = 0;
  std::int64_t id_value = 0;
  // clientRegister / fetchValues: the last argument is a table (else the answer is error:8).
  bool has_list = false;
  ReqList list;
  // Names: the strings of the `ipairs({...})` allow-list (count entries), the span holding the `prefix == "P"`
  // literals (count literals), the allow-list prefix A, whether the allow-list filters (F), the limit N.
  ReqList allow;
  ReqList prefixes;
  std::string_view allow_prefix;
  bool allow_filter = false;
  std::int64_t limit = 0;
  // Health: the alive block is present, the `q` list (count entries `{"NAME",n}`), the return line.
  bool alive = false;
  ReqList query;
  HealthReturn health_return = HealthReturn::Fields;
};

// Result of parse_req(): accepted, or the anomaly kind of a refused body.
struct ReqParse
{
  bool ok = false;
  AnomalyKind kind = AnomalyKind::Unsupported;
};

// Parses `body` (len bytes, without the frame head; strings are decoded in place) against the objects of `p`.
// Refused: LineTooLong above kReqBodyMax; UnknownObject (a name that is no object); VirtualObject; UserCall (a call
// of any other global function, getVar/setVar without their helper); UserVariable (getVar/a list entry of an object
// or a CLU global, setVar or a bare name of no declared variable); Unsupported (any other shape).
ReqParse parse_req(const Program &p, char *body, std::size_t len, ReqCall &out);

// Reads the next entry of `list` from `cursor` (0 for the first) and advances it; false after the last.  Only for a
// list parse_req() accepted against the same program.  A `"name"` entry of a global om.lua does not declare leaves
// var kNone and its text in `*name` (when given; "" for every other entry).
bool list_entry(const Program &p, const ReqList &list, std::uint16_t &cursor, ReqEntry &e,
                std::string_view *name = nullptr);

} // namespace grenton::static_script

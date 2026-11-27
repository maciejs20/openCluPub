#pragma once

// Answer text of a parsed req: body (req_grammar.h) for the static engine (LITE, A-104), equal to the answer of the
// Lua engine for the same body and object state (shared vectors test/native/support/req_vectors.txt, run against
// both engines by test_req_vectors and test_static_req):
//
//   - one value as luaHlp_ReadableResult writes it (docs/grenton.md F-32; the formatter of lib/clu/clu_engine_core
//     readable_value.h, which the Lua engine uses too):
//     an integral number (integer or float) "%lld" saturated, any other "%.2f" (Z-588), "true"/"false", "nil",
//     text unchanged;
//   - a text of 2048 bytes or more is answered as an empty value (F-32, answer buffer of the CLU);
//   - checkAlive() answers the id of main.lua (F-39); without one no answer (undefined global = runtime error, F-31);
//   - clientRegister drops a client with the same address and id first, then answers error:8 without a table, else
//     "clientReport:<id>:{v1,v2,...}" (text values in quotes without escaping, the last ',' or the '{' of an empty
//     list overwritten by '}'; F-34, P-10b); a report whose length + 1 exceeds `report_max` (openClu's bound
//     `client_report_bytes`) or a client that cannot be kept gets no answer (a Lua error in the Lua engine);
//   - clientDestroy drops the client and answers its id argument (F-34: `return 1` without a push);
//   - getVar("<name>") and the bare name answer the user variable, nil for a name without a value (the OM helper
//     returns _G[name], Z-700); setVar answers nil (no result) after the host set the variable;
//   - fetchValues answers error:8 without a table, else "values:{v1,...}" built like the report, a non-text value
//     rendered into kFetchPieceCap bytes, which every non-text value fits (Z-721); a `"name"` entry is the user
//     variable (nil without one), like an entry `{OBJ,f}` is the object feature;
//   - the Names template (cluBridge discovery) answers "names:" and the declared objects (any kind: each is a userdata
//     global on the CLU) whose leading A..Z run is a wanted prefix, filtered by the allow-list for its prefix when
//     on, in byte order (table.sort, strcmp), the first N joined by ',';
//   - the Health template answers "health:", the checkAlive id ("-" without one) and/or the fields joined by '|',
//     each field tostring() of the object feature (format_tostring; "!" when the get fails), "?" for a nil global,
//     "!" for a text global, no answer (CallError) for a number or boolean global; '|' in a field becomes '/'.
//
// Object values come from the host (ReqHost, the executor of src/grenton/lite/); a host call that fails is a Lua
// error: no answer (F-31).  The executor counts every refused body and every body without an answer (ReqStats).
// Pure logic; the answer buffer is the caller's (kReqAnswerCap bytes); any task, one call at a time per buffer.

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "readable_value.h"
#include "req_grammar.h"
#include "static_program.h"

namespace grenton::static_script
{

// Answer buffer of a req: on the CLU (docs/grenton.md F-32, STRING_BUFFER_SIZE of luaHlp_ReadableResult; the Lua
// engine's kReqResultCap): a text of strlen < 2048 is answered whole, a longer one as an empty value.
constexpr std::size_t kReqAnswerCap = 2048;
// Bytes a non-text value of fetchValues is rendered into: kFetchPieceCap of clu_engine_core (readable_value.h), the
// one definition of both engines; every non-text value fits, so no piece is ever empty (Z-721).
using grenton::runtime::kFetchPieceCap;

// Address, port and id of a client (clientRegister / clientDestroy), as the Lua engine keeps them.
struct ClientKey
{
  std::string_view ip;
  std::uint16_t port = 0;
  std::uint32_t id = 0;
};

// Object calls and client table of the executor.  Every function returns false for a call that raises a Lua error
// in the Lua engine (then the body gets no answer).  `out` of get/set/execute is the call result (never Get; a
// String must stay valid until the next host call).  Any function may be nullptr: such a call is an error.
struct ReqHost
{
  void *ctx = nullptr;
  bool (*get)(void *ctx, std::uint16_t object, std::uint8_t feature, Value &out) = nullptr;
  bool (*set)(void *ctx, std::uint16_t object, std::uint8_t feature, const Value &value, Value &out) = nullptr;
  bool (*execute)(void *ctx, std::uint16_t object, std::uint8_t method, const Value *args, std::uint8_t argc,
                  Value &out) = nullptr;
  // The value of user variable `var` (a String valid until the next host call); setVar of it with the conversion of
  // its _type.  false = a Lua error (setVar of a "boolean" variable without the toboolean helper).
  bool (*get_var)(void *ctx, std::uint16_t var, Value &out) = nullptr;
  bool (*set_var)(void *ctx, std::uint16_t var, const Value &value) = nullptr;
  // A global om.lua does not declare (P-46): the variable index the executor keeps it under (read it with get_var;
  // kNone while no setVar created it: nil), and setVar of it by name (the OM helper creates it; false = a Lua error,
  // no memory).  nullptr: every such global reads nil and a setVar of one fails.
  std::uint16_t (*find_global)(void *ctx, std::string_view name) = nullptr;
  bool (*set_global)(void *ctx, std::string_view name, const Value &value) = nullptr;
  // Removes the client with this key when there is one (nullptr: there is none).
  void (*client_drop)(void *ctx, const ClientKey &key) = nullptr;
  // Keeps a new client with its list (read it with list_entry() during the call); false = no memory for it.
  bool (*client_keep)(void *ctx, const ClientKey &key, const Program &p, const ReqList &list) = nullptr;
};

// Why a body was accepted but gets no answer.
enum class NoAnswer : std::uint8_t
{
  None,          // answered
  CallError,     // a host call failed (a Lua error)
  NoCheckAlive,  // main.lua gave no checkAlive() id
  ReportTooLong, // the first client report exceeds report_max
  ClientMemory,  // the client could not be kept
};
constexpr std::size_t kNoAnswerKinds = 5;

// Result of answer_req(): the answer text is out[0 .. len) (NUL-terminated) when `why` is None.
struct ReqAnswer
{
  NoAnswer why = NoAnswer::None;
  std::uint16_t len = 0;
  bool answered() const { return why == NoAnswer::None; }
};

// Runs `call` (parsed against `p`) through `host` and writes the answer into `out` (kReqAnswerCap bytes).
ReqAnswer answer_req(const Program &p, const ReqCall &call, const ReqHost &host, std::size_t report_max, char *out);

// Writes the client report "clientReport:<id>:{v1,...}" of the stored entries `entries[0 .. count)` (the poll of a
// registered client) into `out` (`cap` bytes: the report bound with its NUL) in the text of the first report of
// clientRegister; NoAnswer::CallError when a host get fails, ReportTooLong when the text and its NUL exceed `cap`.
ReqAnswer client_report(std::uint32_t id, const ReqEntry *entries, std::uint16_t count, const ReqHost &host,
                        char *out, std::size_t cap);

// Writes one value as luaHlp_ReadableResult does (F-32) into `out` (cap bytes, always terminated when cap > 0):
// the value mapped to the formatter of clu_engine_core (a Get, which never reaches it, as nil).  Returns the length,
// or -1 when it does not fit (then out is "").
int format_value(const Value &v, char *out, std::size_t cap);

// Writes one value as Lua 5.3 tostring() does (the health template, req_templates.h): an integer "%lld", a float
// "%.14g" with ".0" when it looks like an integer, true/false, nil, a text unchanged.  Returns the length, or -1
// when it does not fit in `cap` (then out is "").
int format_tostring(const Value &v, char *out, std::size_t cap);

// Counters of the req: path of the static engine for the dashboard (stage 10): refused bodies per anomaly kind
// (A-104), accepted bodies without an answer per NoAnswer, and answered bodies; each saturates.
struct ReqStats
{
  std::uint32_t refused[kAnomalyKinds] = {};
  std::uint32_t unanswered[kNoAnswerKinds] = {}; // [NoAnswer::None] stays 0
  std::uint32_t answered = 0;
};
// Counts a refused body (a parse result that is not ok); nothing for an accepted one.
void count_parse(ReqStats &s, const ReqParse &r);
// Counts the outcome of an accepted body.
void count_answer(ReqStats &s, const ReqAnswer &a);

} // namespace grenton::static_script

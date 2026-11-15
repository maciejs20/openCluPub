#pragma once

// Template forms of the req: grammar (req_grammar.h) for the static engine (LITE, A-104): the two bodies of the
// cluBridge integration, `(function() ... end)()`, read by their parameters on the token stream (blanks, line breaks
// and Lua comments are free; every fixed token, identifier and string and the statement order must be exactly the
// generator's, else Unsupported).
//
//   Names  (cluBridge src/grenton/expressions.js discoveryExpression): parameters the `ipairs({S,...})` allow-list
//          (strings, may be empty), the `prefix == "P" or ...` literals (one or more), the allow-list prefix A of
//          `if wanted and prefix == A then`, the switch F (`true`/`false`) of `if F then readable = ...`, and the
//          limit N of `while #objects > N do` (an integer numeral >= 0: a negative one never ends on the CLU).
//   Health (cluBridge src/health/expression.js buildHealthExpression): parameters the optional alive block, the `q`
//          entries `{"NAME",n}` (n 0..255, may be empty) and the return line (alive and fields, alive only, fields
//          only; the alive forms only with the alive block).  An entry naming a virtual object (VirtualObject,
//          A-103), a remote CLU (Unsupported) or a CLU environment global (UserVariable) refuses the whole body
//          (A-104, operator decision 2026-10-26).
//
// String parameters written with an escape are refused, so the readers below see the same bytes at answer time.
// Pure logic; the body buffer is the caller's; any task, one call at a time per body.

#include <cstdint>
#include <string_view>

#include "om_grammar.h"
#include "req_cursor.h"
#include "req_grammar.h"

namespace grenton::static_script
{

// The cursor `c` is on the name `function` right after the '(' that opens the body: parses the Names or Health
// template into `out` up to the end of the body (an optional trailing ';').
Problem parse_template(const Program &p, Cursor &c, ReqCall &out);

// Next string literal of a template span (the allow-list or the prefix literals) from `cursor` (0 for the first);
// false after the last.
bool template_string(const ReqList &span, std::uint16_t &cursor, std::string_view &s);

// Next `{"NAME",n}` entry of the health `q` list from `cursor` (0 for the first); false after the last.
bool template_query(const ReqList &q, std::uint16_t &cursor, std::string_view &name, std::uint8_t &feature);

} // namespace grenton::static_script

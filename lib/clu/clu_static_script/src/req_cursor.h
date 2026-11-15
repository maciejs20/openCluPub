#pragma once

// Token stream over a req: body for the req: grammar (req_grammar.cpp, req_templates.cpp): the SYSTEM calls, the
// template forms and the lists read again at answer time have more tokens than one Tokens array holds.  Strings are
// decoded in place as they are scanned, so a text already scanned must not be scanned again unless it has no escape.
// Pure logic, no allocation; any task, one cursor per body.

#include <cstdint>
#include <string_view>

#include "lua_lexer.h"

namespace grenton::static_script
{

// Token stream of a req: body (SYSTEM calls, the template forms, a list read again).
struct Cursor
{
  char *text;
  std::uint16_t len;
  std::uint16_t r = 0;
  Token t{};
  bool bad = false;

  // Next token; false at the end of the body or on a bad token (`bad`).
  bool next()
  {
    const LexStep step = next_token(text, len, r, t);
    bad = step == LexStep::Bad;
    return step == LexStep::Token;
  }
  // The current token is the punctuation `c`.
  bool punct(char c) const { return t.kind == Tok::Punct && t.ch == c; }
  // The next token is the punctuation `c`.
  bool next_punct(char c) { return next() && punct(c); }
  // The current token is ',' or ';' (a table field separator).
  bool separator() const { return punct(',') || punct(';'); }
  // Text of the current token.
  std::string_view view() const { return token_text(text, t); }
};

// The next token is an integer numeral; writes its value.
inline bool next_integer(Cursor &c, std::int64_t &out)
{
  if (!c.next() || c.t.kind != Tok::Number)
  {
    return false;
  }
  const Number n = parse_number(c.view());
  out = n.integer;
  return n.kind == NumKind::Integer;
}

// The next token is an integer numeral 0..255 (a feature index).
inline bool next_index(Cursor &c, std::uint8_t &out)
{
  std::int64_t v = 0;
  if (!next_integer(c, v) || v < 0 || v > 255)
  {
    return false;
  }
  out = static_cast<std::uint8_t>(v);
  return true;
}

} // namespace grenton::static_script

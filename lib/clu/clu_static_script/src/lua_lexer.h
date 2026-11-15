#pragma once

// Tokenizer of Lua text for the static engine parsers (om_parser.h, main_parser.h, req_grammar.h): names, numerals,
// strings (decoded in place in the caller's buffer), punctuation, and a single "operator" kind for every other
// character (such text is never in the static grammar).  Blanks are the Lua ones (space, tab, CR, LF, VT, FF); a `--`
// outside a string starts a comment up to the next LF; a raw line break inside a string is an error as in Lua.
// Numerals are read as the Lua 5.3 lexer of the CLU reads them: 64-bit lua_Integer and double floats
// (docs/grenton-pomiary.md P-10, math.maxinteger 9223372036854775807 on CLU220000001; docs/grenton.md D-02).
// Pure logic, no allocation; callable from any task.

#include <cstdint>
#include <string_view>

namespace grenton::static_script
{

// Most tokens of one line kept: `OBJ:execute(i, a, b, c, d)` with every argument an `OBJ:get(n)` takes 39.
constexpr std::uint8_t kMaxTokens = 40;

// Kind of one token.
enum class Tok : std::uint8_t
{
  Name,   // [A-Za-z_][A-Za-z0-9_]*
  Number, // a numeral, with a leading '-' when one is written right before a digit
  String, // the decoded content (without quotes) at pos/len
  Punct,  // one of = : ( ) , { } [ ] . ;  (ch)
  Op,     // any other character (ch)
};

// One token: its text is line[pos .. pos + len).
struct Token
{
  Tok kind = Tok::Op;
  char ch = 0;
  std::uint16_t pos = 0;
  std::uint16_t len = 0;
};

// Tokens of one line.
struct Tokens
{
  Token tok[kMaxTokens];
  std::uint8_t count = 0;
};

// Result of tokenize().
enum class LexResult : std::uint8_t
{
  Ok,
  BadString,   // unterminated string, unknown or unsupported escape, an embedded NUL, a long bracket [[ ]] or --[[
  TooManyTokens,
};

// Tokenizes `line` (len bytes, without the line end).  String contents are decoded in place, so `line` changes.
LexResult tokenize(char *line, std::uint16_t len, Tokens &out);

// Result of next_token().
enum class LexStep : std::uint8_t
{
  Token, // `t` holds the next token
  End,   // only blanks and comments were left
  Bad,   // a bad string or a long bracket (see LexResult::BadString)
};

// Scans the next token of text[r .. len) into `t` after the blanks and comments before it and advances r past it;
// strings are decoded in place, so text before r must not be scanned again.  Used by tokenize() and by the req: body
// parser, whose table arguments have more tokens than one Tokens array holds.
LexStep next_token(char *text, std::uint16_t len, std::uint16_t &r, Token &t);

// Text of token `t` of `line`.
inline std::string_view token_text(const char *line, const Token &t)
{
  return std::string_view(line + t.pos, t.len);
}

// Value of a numeral.
enum class NumKind : std::uint8_t
{
  Integer,
  Float,
  Bad, // not a numeral the static grammar reads (also hex floats such as 0x1p4)
};
struct Number
{
  NumKind kind = NumKind::Bad;
  std::int64_t integer = 0;
  double number = 0.0;
};

// Reads a numeral as the Lua 5.3 lexer does with a 64-bit lua_Integer (l_str2int, l_str2d): a hex integer wraps
// around modulo 2^64, a decimal integer above 9223372036854775807 is a float, anything with '.' or an exponent is a
// float (strtod rounding; beyond the double range +inf, below it 0; text with 'n'/'N' such as inf or nan is Bad).
// A leading '-' negates (wrapping for integers, as Lua's unary minus).
Number parse_number(std::string_view text);

// A numeric string as Lua 5.3 converts it (luaO_str2num through cvt2num): the numeral between optional Lua blanks
// (space, \t \n \v \f \r), with one optional sign; Bad for any other text (also a second sign).
Number string_number(std::string_view s);

} // namespace grenton::static_script

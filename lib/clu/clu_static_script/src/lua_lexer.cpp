// Tokenizer of Lua text for the static engine (lua_lexer.h): token scan, in-place string decoding and Lua 5.3
// numerals.

#include "lua_lexer.h"

#include <charconv>
#include <cstring>
#include <limits>

namespace grenton::static_script
{
namespace
{

// True for the blanks luaO_str2num skips around a numeral (lisspace: space, \t \n \v \f \r).
bool lua_space(char c)
{
  return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

// [A-Za-z_]
bool is_name_start(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

// [0-9]
bool is_digit(char c)
{
  return c >= '0' && c <= '9';
}

// [A-Za-z0-9_]
bool is_name_char(char c)
{
  return is_name_start(c) || is_digit(c);
}

// Value of a hex digit, or -1.
int hex_value(char c)
{
  if (is_digit(c))
  {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f')
  {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F')
  {
    return c - 'A' + 10;
  }
  return -1;
}

// The byte of a one-character escape (\a \b \f \n \r \t \v \\ \" \'), or -1.
int simple_escape(char c)
{
  constexpr std::string_view kFrom = "abfnrtv\\\"'";
  constexpr std::string_view kTo = "\a\b\f\n\r\t\v\\\"'";
  const std::size_t at = kFrom.find(c);
  return at == std::string_view::npos ? -1 : static_cast<unsigned char>(kTo[at]);
}

// Decodes one escape that starts after the backslash at line[r]; advances r and returns the byte, or -1 for an
// escape the static grammar does not read (\z, \u{...}, a line break) or a value above 255.
int decode_escape(const char *line, std::uint16_t len, std::uint16_t &r)
{
  const int simple = simple_escape(line[r]);
  if (simple >= 0)
  {
    ++r;
    return simple;
  }
  if (line[r] == 'x')
  {
    // \xXX: exactly two hex digits (Lua 5.3 manual 3.1).
    if (r + 2 >= len)
    {
      return -1;
    }
    const int hi = hex_value(line[r + 1]);
    const int lo = hex_value(line[r + 2]);
    r = static_cast<std::uint16_t>(r + 3);
    return hi < 0 || lo < 0 ? -1 : hi * 16 + lo;
  }
  // \ddd: up to three decimal digits, at most 255.
  int value = 0;
  int digits = 0;
  while (digits < 3 && r < len && is_digit(line[r]))
  {
    value = value * 10 + (line[r] - '0');
    ++r;
    ++digits;
  }
  return digits == 0 || value > 255 ? -1 : value;
}

// Reads the string that opens with the quote at line[r]; writes the decoded bytes over the source from `w` on (the
// decoded text is never longer) and sets the token.  False on an unterminated string, a raw line break, a bad escape
// or a NUL.
bool scan_string(char *line, std::uint16_t len, std::uint16_t &r, Token &t)
{
  const char quote = line[r++];
  std::uint16_t w = r;
  t.kind = Tok::String;
  t.pos = r;
  while (r < len && line[r] != quote)
  {
    int byte = static_cast<unsigned char>(line[r]);
    if (byte == '\n' || byte == '\r')
    {
      return false; // a raw line break ends a Lua string with an error ("unfinished string")
    }
    ++r;
    if (byte == '\\')
    {
      if (r >= len)
      {
        return false;
      }
      byte = decode_escape(line, len, r);
    }
    if (byte <= 0)
    {
      return false;
    }
    line[w++] = static_cast<char>(byte);
  }
  if (r >= len)
  {
    return false;
  }
  ++r;
  t.len = static_cast<std::uint16_t>(w - t.pos);
  return true;
}

// Length of the numeral at line[r] (digits, letters, '.', and a sign right after an exponent letter).
std::uint16_t numeral_length(const char *line, std::uint16_t len, std::uint16_t r)
{
  const std::uint16_t from = r;
  const bool hex = r + 1 < len && line[r] == '0' && (line[r + 1] == 'x' || line[r + 1] == 'X');
  while (r < len)
  {
    const char c = line[r];
    const char prev = r > from ? line[r - 1] : '\0';
    const bool exponent_sign = (c == '+' || c == '-') &&
                               (hex ? (prev == 'p' || prev == 'P') : (prev == 'e' || prev == 'E'));
    if (!is_name_char(c) && c != '.' && !exponent_sign)
    {
      break;
    }
    ++r;
  }
  return static_cast<std::uint16_t>(r - from);
}

// True when a numeral starts at line[r] (a digit, or '.' before a digit).
bool numeral_starts(const char *line, std::uint16_t len, std::uint16_t r)
{
  return is_digit(line[r]) || (line[r] == '.' && r + 1 < len && is_digit(line[r + 1]));
}

// One-character punctuation of the static grammar.
bool is_punct(char c)
{
  return std::strchr("=:(),{}[].;", c) != nullptr && c != '\0';
}

// A long bracket `[[` or `[=` (long string or, after `--`, long comment): not read by the static grammar.
bool long_bracket(const char *line, std::uint16_t len, std::uint16_t r)
{
  return line[r] == '[' && r + 1 < len && (line[r + 1] == '[' || line[r + 1] == '=');
}

// Scans the token at line[r] into `t` and advances r; false on a bad string or a long bracket.
bool scan_token(char *line, std::uint16_t len, std::uint16_t &r, Token &t)
{
  const char c = line[r];
  t = Token{};
  t.pos = r;
  if (c == '"' || c == '\'')
  {
    return scan_string(line, len, r, t);
  }
  const bool negative = c == '-' && r + 1 < len && numeral_starts(line, len, static_cast<std::uint16_t>(r + 1));
  if (negative || numeral_starts(line, len, r))
  {
    const std::uint16_t from = negative ? static_cast<std::uint16_t>(r + 1) : r;
    t.kind = Tok::Number;
    t.len = static_cast<std::uint16_t>(from - r + numeral_length(line, len, from));
    r = static_cast<std::uint16_t>(r + t.len);
    return true;
  }
  if (is_name_start(c))
  {
    while (r < len && is_name_char(line[r]))
    {
      ++r;
    }
    t.kind = Tok::Name;
    t.len = static_cast<std::uint16_t>(r - t.pos);
    return true;
  }
  if (long_bracket(line, len, r))
  {
    return false;
  }
  t.kind = is_punct(c) ? Tok::Punct : Tok::Op;
  t.ch = c;
  t.len = 1;
  ++r;
  return true;
}

// Magnitude of a hex integer numeral wrapped to 64 bits (Lua 5.3 l_str2int: hex integers wrap around); false on a
// non-hex digit (a hex float such as 0x1p4 is not read).
bool parse_hex(std::string_view digits, std::uint64_t &out)
{
  if (digits.empty())
  {
    return false;
  }
  std::uint64_t v = 0;
  for (const char c : digits)
  {
    const int d = hex_value(c);
    if (d < 0)
    {
      return false;
    }
    v = (v << 4) | static_cast<std::uint64_t>(d);
  }
  out = v;
  return true;
}

// Decimal power of the leading digit of a decimal float numeral `text` (digits, '.', exponent): p such that the value
// lies in [10^p, 10^(p+1)); a numeral without a non-zero digit gives a very small p.  The exponent is clamped to
// +-kExpClamp, far beyond the double range.  Used only to tell an overflow from an underflow.
long leading_power(std::string_view text)
{
  constexpr long kExpClamp = 100000;
  const std::size_t e_at = text.find_first_of("eE");
  const std::string_view mantissa = text.substr(0, e_at);
  long exp = 0;
  if (e_at != std::string_view::npos)
  {
    std::string_view et = text.substr(e_at + 1);
    const bool neg = !et.empty() && et.front() == '-';
    if (!et.empty() && (et.front() == '-' || et.front() == '+'))
    {
      et.remove_prefix(1);
    }
    for (const char c : et)
    {
      exp = exp < kExpClamp ? exp * 10 + (c - '0') : kExpClamp;
    }
    exp = neg ? -exp : exp;
  }
  const std::size_t dot = mantissa.find('.');
  const std::size_t int_digits = dot == std::string_view::npos ? mantissa.size() : dot;
  const std::size_t first = mantissa.find_first_of("123456789");
  if (first == std::string_view::npos)
  {
    return -kExpClamp * 2;
  }
  const long pos = first < int_digits ? static_cast<long>(int_digits - first) - 1
                                      : -static_cast<long>(first - int_digits);
  return pos + exp;
}

// Reads a decimal numeral without sign: an integer up to 9223372036854775807, else a float (strtod rounding).
// As l_str2d, text with 'n' or 'N' ("inf", "nan") is no number; a float beyond the double range is +inf and one
// below it 0 (strtod without an errno check, Z-865).
Number parse_decimal(std::string_view text)
{
  Number n;
  if (text.empty() || text.front() == '-' || text.find_first_of("nN") != std::string_view::npos)
  {
    return n;
  }
  std::int64_t v = 0;
  const auto [ip, iec] = std::from_chars(text.data(), text.data() + text.size(), v);
  if (iec == std::errc() && ip == text.data() + text.size())
  {
    n.kind = NumKind::Integer;
    n.integer = v;
    return n;
  }
  double f = 0.0;
  const auto [fp, fec] = std::from_chars(text.data(), text.data() + text.size(), f);
  if (fp != text.data() + text.size())
  {
    return n;
  }
  if (fec == std::errc())
  {
    n.kind = NumKind::Float;
    n.number = f;
  }
  else if (fec == std::errc::result_out_of_range)
  {
    n.kind = NumKind::Float;
    n.number = leading_power(text) >= 0 ? std::numeric_limits<double>::infinity() : 0.0;
  }
  return n;
}

// Lua blank (lisspace of the Lua 5.3 lexer): space, tab, CR, LF, VT, FF.
bool is_blank(char c)
{
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

} // namespace

// Skips blanks and `--` comments (a short comment ends at the next LF or CR, as currIsNewline of llex.c; Z-865),
// then scans one token.
LexStep next_token(char *text, std::uint16_t len, std::uint16_t &r, Token &t)
{
  while (r < len)
  {
    const char c = text[r];
    if (is_blank(c))
    {
      ++r;
      continue;
    }
    if (c == '-' && r + 1 < len && text[r + 1] == '-')
    {
      // A long comment `--[[` may span lines, which the static grammar does not read.
      if (r + 2 < len && long_bracket(text, len, static_cast<std::uint16_t>(r + 2)))
      {
        return LexStep::Bad;
      }
      while (r < len && text[r] != '\n' && text[r] != '\r')
      {
        ++r;
      }
      continue;
    }
    return scan_token(text, len, r, t) ? LexStep::Token : LexStep::Bad;
  }
  return LexStep::End;
}

// Tokenizes one line with next_token().
LexResult tokenize(char *line, std::uint16_t len, Tokens &out)
{
  out.count = 0;
  std::uint16_t r = 0;
  Token t;
  for (;;)
  {
    const LexStep step = next_token(line, len, r, t);
    if (step == LexStep::End)
    {
      return LexResult::Ok;
    }
    if (step == LexStep::Bad)
    {
      return LexResult::BadString;
    }
    if (out.count == kMaxTokens)
    {
      return LexResult::TooManyTokens;
    }
    out.tok[out.count++] = t;
  }
}

namespace
{

// Reads an unsigned numeral: hex or decimal (Bad for a leading sign).
Number parse_unsigned(std::string_view text)
{
  Number n;
  if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
  {
    std::uint64_t v = 0;
    if (parse_hex(text.substr(2), v))
    {
      n.kind = NumKind::Integer;
      n.integer = static_cast<std::int64_t>(v);
    }
  }
  else
  {
    n = parse_decimal(text);
  }
  return n;
}

} // namespace

// Reads a numeral (see the header): optional '-', then hex or decimal.
Number parse_number(std::string_view text)
{
  const bool negative = !text.empty() && text.front() == '-';
  if (negative)
  {
    text.remove_prefix(1);
  }
  Number n = parse_unsigned(text);
  if (negative && n.kind == NumKind::Integer)
  {
    // Lua's unary minus on an integer wraps (the smallest integer stays itself).
    n.integer = static_cast<std::int64_t>(0u - static_cast<std::uint64_t>(n.integer));
  }
  else if (negative && n.kind == NumKind::Float)
  {
    n.number = -n.number;
  }
  return n;
}

// A numeric string (see the header): the numeral between optional blanks, read like a Lua 5.3 numeral (cvt2num).
Number string_number(std::string_view s)
{
  std::size_t a = 0;
  std::size_t b = s.size();
  while (a < b && lua_space(s[a]))
  {
    ++a;
  }
  while (b > a && lua_space(s[b - 1]))
  {
    --b;
  }
  if (a == b)
  {
    return Number{};
  }
  // One sign is part of the numeral in luaO_str2num (l_str2int / l_str2d); a second sign is no number.
  const bool minus = s[a] == '-';
  if (minus || s[a] == '+')
  {
    ++a;
  }
  Number n = parse_unsigned(s.substr(a, b - a));
  if (minus && n.kind == NumKind::Integer)
  {
    // Wrap-around like l_str2int (unsigned negation).
    n.integer = static_cast<std::int64_t>(0u - static_cast<std::uint64_t>(n.integer));
  }
  else if (minus && n.kind == NumKind::Float)
  {
    n.number = -n.number;
  }
  return n;
}

} // namespace grenton::static_script

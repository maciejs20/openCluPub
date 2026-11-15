// First counting pass over om.lua (name_scan.h): object declarations and user variable declarations by their shape.

#include "name_scan.h"

#include "om_grammar.h"

namespace grenton::static_script
{

// Every complete line is counted at once.
void NameScan::feed(std::string_view chunk)
{
  while (reader_.next(chunk))
  {
    on_line();
  }
}

// The last line, then the counts.
NameCounts NameScan::finish()
{
  if (reader_.finish())
  {
    on_line();
  }
  return counts_;
}

// `NAME = OBJECT:new(` is an object; `NAME = <literal>` a variable (its name and NUL in the names text).
void NameScan::on_line()
{
  if (reader_.too_long() || reader_.size() == 0 ||
      tokenize(reader_.data(), reader_.size(), tokens_) != LexResult::Ok)
  {
    return;
  }
  const LineCtx l{reader_.data(), tokens_, reader_.number()};
  if (is_declaration(l))
  {
    ++counts_.objects;
    return;
  }
  Literal lit;
  if (l.tk.count == 3 && l.tk.tok[0].kind == Tok::Name && punct_is(l, 1, '=') &&
      literal_token(l.text, l.tk.tok[2], lit))
  {
    ++counts_.vars;
    counts_.name_bytes += static_cast<std::uint32_t>(text_at(l, 0).size() + 1);
  }
}

} // namespace grenton::static_script

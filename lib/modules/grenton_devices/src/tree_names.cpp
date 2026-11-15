// Parsing of the `-- NAME_IO` comments of om.lua and naming of module elements (see tree_names.h).

#include "tree_names.h"

#include <cstring>

namespace grenton::tree_names
{
namespace
{

constexpr std::string_view kPrefix = "-- NAME_IO ";

// True for a character that may not appear inside a name or symbol.
bool is_space(char c)
{
  return c == ' ' || c == '\t' || c == '\r';
}

// Copies `src` into `dst` of capacity `cap` (with the NUL).  The caller checked the length.
void copy_text(char *dst, std::size_t cap, std::string_view src)
{
  const std::size_t n = src.size() < cap ? src.size() : cap - 1;
  std::memcpy(dst, src.data(), n);
  dst[n] = '\0';
}

// Splits the text after the prefix into name and symbol.  Returns false for a malformed pair: no
// `=`, an empty side, a space inside a side or a side longer than its limit.
bool split_pair(std::string_view rest, std::string_view &name, std::string_view &symbol)
{
  while (!rest.empty() && is_space(rest.back()))
  {
    rest.remove_suffix(1);
  }
  const std::size_t eq = rest.find('=');
  if (eq == std::string_view::npos)
  {
    return false;
  }
  name = rest.substr(0, eq);
  symbol = rest.substr(eq + 1);
  if (name.empty() || symbol.empty() || name.size() > kNameMax || symbol.size() > kSymbolMax)
  {
    return false;
  }
  for (const char c : name)
  {
    if (is_space(c) || c == '=')
    {
      return false;
    }
  }
  for (const char c : symbol)
  {
    if (is_space(c) || c == '=')
    {
      return false;
    }
  }
  return true;
}

// Index of `symbol` in the first `count` entries, or -1.
long index_of(const Entry *table, std::size_t count, std::string_view symbol)
{
  for (std::size_t i = 0; i < count; ++i)
  {
    if (symbol == table[i].symbol)
    {
      return static_cast<long>(i);
    }
  }
  return -1;
}

// Parses one line (leading spaces already removed) into the table.
void parse_line(std::string_view line, Entry *out, std::size_t cap, ParseStats &st)
{
  if (line.substr(0, kPrefix.size()) != kPrefix)
  {
    return;
  }
  ++st.lines;
  std::string_view name;
  std::string_view symbol;
  if (!split_pair(line.substr(kPrefix.size()), name, symbol))
  {
    ++st.malformed;
    return;
  }
  const long known = index_of(out, st.count, symbol);
  if (known >= 0)
  {
    // The first name wins: a later different one is a conflict, the same one a repeated block.
    if (name == out[known].name)
    {
      ++st.duplicates;
    }
    else
    {
      ++st.conflicts;
    }
    return;
  }
  if (out == nullptr || st.count >= cap)
  {
    ++st.overflow;
    return;
  }
  copy_text(out[st.count].symbol, sizeof out[st.count].symbol, symbol);
  copy_text(out[st.count].name, sizeof out[st.count].name, name);
  ++st.count;
}

} // namespace

// Byte by byte: a LF ends the line, everything else goes to take().
void Collector::feed(std::string_view chunk)
{
  for (const char c : chunk)
  {
    if (c == '\n')
    {
      end_line();
    }
    else
    {
      take(c);
    }
  }
}

// A last line without LF is parsed like any other; an empty one adds nothing.
void Collector::finish()
{
  if (len_ > 0 || too_long_)
  {
    end_line();
  }
}

// Leading spaces and tabs are dropped like parse() does; a byte that does not fit marks the line too long.
void Collector::take(char c)
{
  if (!started_ && (c == ' ' || c == '\t'))
  {
    return;
  }
  started_ = true;
  if (len_ >= sizeof line_)
  {
    too_long_ = true;
    return;
  }
  line_[len_++] = c;
}

// A too long line with the prefix is malformed (no valid pair is that long); without the prefix it is ignored.
void Collector::end_line()
{
  const std::string_view line(line_, len_);
  if (too_long_)
  {
    if (line.substr(0, kPrefix.size()) == kPrefix)
    {
      ++st_.lines;
      ++st_.malformed;
    }
  }
  else
  {
    parse_line(line, out_, cap_, st_);
  }
  len_ = 0;
  started_ = false;
  too_long_ = false;
}

// The whole text through the collector.
ParseStats parse(std::string_view om, Entry *out, std::size_t cap)
{
  Collector c(out, cap);
  c.feed(om);
  c.finish();
  return c.stats();
}

// A parse without a table counts every valid pair as overflow (no table to find a repeated symbol in).
std::size_t entry_bound(std::string_view om, std::size_t cap)
{
  const std::size_t valid = parse(om, nullptr, 0).overflow;
  return valid < cap ? valid : cap;
}

// Linear search: the table has at most a few hundred entries and is searched once per load.
const char *find(const Entry *table, std::size_t count, std::string_view symbol)
{
  const long i = index_of(table, count, symbol);
  return i >= 0 ? table[i].name : nullptr;
}

// Asks the source for elements until it says there are no more; an element already named is skipped.
std::size_t name_elements(ElementSource source, void *ctx, const Entry *table, std::size_t count, Named *out,
                          std::size_t cap, std::size_t &skipped)
{
  std::size_t n = 0;
  skipped = 0;
  Element el;
  for (std::size_t i = 0; source != nullptr && source(ctx, i, el); ++i)
  {
    const char *name = find(table, count, el.symbol != nullptr ? el.symbol : "");
    // om.lua may repeat its object block, so one element can come several times: named once.
    if (name == nullptr || find_named(out, n, el.sn, el.class_id, el.number) != nullptr)
    {
      continue;
    }
    if (out == nullptr || n >= cap)
    {
      ++skipped;
      continue;
    }
    out[n].sn = el.sn;
    out[n].class_id = el.class_id;
    out[n].number = el.number;
    copy_text(out[n].name, sizeof out[n].name, name);
    ++n;
  }
  return n;
}

// Linear search over the named elements.
const char *find_named(const Named *named, std::size_t count, std::uint32_t sn, std::uint8_t class_id,
                       std::uint8_t number)
{
  for (std::size_t i = 0; named != nullptr && i < count; ++i)
  {
    if (named[i].sn == sn && named[i].class_id == class_id && named[i].number == number)
    {
      return named[i].name;
    }
  }
  return nullptr;
}

} // namespace grenton::tree_names

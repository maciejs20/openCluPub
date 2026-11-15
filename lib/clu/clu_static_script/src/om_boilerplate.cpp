// Fixed text of om.lua the static engine ignores (om_grammar.h): the OM helper functions toboolean, setVar and getVar
// and the `_type = {}` line, as OM writes them into every CLU om.lua (copied without indentation from
// an OM-generated om.lua, lines 11 and 795-831; the same text in the om.lua files of
// docs/non-free/grentonProjekt/test.omp).  Also the block depth of a line, used to find the end of an unsupported
// block.

#include "om_grammar.h"

#include <array>

namespace grenton::static_script
{
namespace
{

constexpr std::array<std::string_view, 19> kToBoolean = {
    "function toboolean(value)",
    "local valueType = type(value)",
    "if valueType == \"boolean\" then",
    "return value",
    "elseif valueType == \"number\" then",
    "return value ~= 0",
    "elseif valueType == \"string\" then",
    "local numeric = tonumber(value)",
    "if numeric ~= nil then",
    "return numeric ~= 0",
    "elseif value == \"false\" then",
    "return false",
    "end",
    "return value and true",
    "elseif valueType == \"nil\" then",
    "return false",
    "end",
    "return value and true",
    "end",
};

constexpr std::array<std::string_view, 12> kSetVar = {
    "function setVar(name, value)",
    "t = _type[name]",
    "if(t == \"string\") then",
    "_G[name] = tostring(value)",
    "elseif(t == \"number\") then",
    "_G[name] = tonumber(value)",
    "elseif(t == \"boolean\") then",
    "_G[name] = toboolean(value)",
    "else",
    "_G[name] = value",
    "end",
    "end",
};

constexpr std::array<std::string_view, 3> kGetVar = {
    "function getVar(name)",
    "return _G[name]",
    "end",
};

constexpr std::array<Boilerplate, 3> kHelpers = {
    Boilerplate{kToBoolean.data(), static_cast<std::uint8_t>(kToBoolean.size())},
    Boilerplate{kSetVar.data(), static_cast<std::uint8_t>(kSetVar.size())},
    Boilerplate{kGetVar.data(), static_cast<std::uint8_t>(kGetVar.size())},
};

// Depth change of an untokenized line from its first word and whether it ends with `end` (see block_delta_raw()).
int delta_of(std::string_view first, std::string_view second, bool ends_with_end)
{
  if (first == "end" || first == "until")
  {
    return -1;
  }
  const bool opens = first == "if" || first == "for" || first == "while" || first == "function" ||
                     first == "repeat" || first == "do" || (first == "local" && second == "function");
  return opens && !ends_with_end ? 1 : 0;
}

} // namespace

// The helper whose first line is `line`, or nullptr.
const Boilerplate *boilerplate_for(std::string_view line)
{
  for (const Boilerplate &b : kHelpers)
  {
    if (b.lines[0] == line)
    {
      return &b;
    }
  }
  return nullptr;
}

// The helpers of kHelpers in their order: toboolean, setVar, getVar.
Helper helper_kind(const Boilerplate *helper)
{
  if (helper == &kHelpers[0])
  {
    return Helper::ToBoolean;
  }
  if (helper == &kHelpers[1])
  {
    return Helper::SetVar;
  }
  return helper == &kHelpers[2] ? Helper::GetVar : Helper::None;
}

// `_type = {}` exactly.
bool is_type_table_line(std::string_view line)
{
  return line == "_type = {}";
}

// Depth change of a tokenized line, counted over all its words as the Lua parser opens and closes blocks: +1 for
// every `function`, `if`, `do`, `repeat` (`for` / `while` count through their `do`), -1 for every `end` / `until`.
// An anonymous `function` later in the line (`x = function()`, `DIN1:add_event(0, function()`) opens a block like a
// named one (Z-865); a one-line block such as `if x then y end` changes nothing.
int block_delta(const LineCtx &l)
{
  int delta = 0;
  for (std::uint8_t i = 0; i < l.tk.count; ++i)
  {
    if (l.tk.tok[i].kind != Tok::Name)
    {
      continue;
    }
    const std::string_view w = text_at(l, i);
    if (w == "function" || w == "if" || w == "do" || w == "repeat")
    {
      ++delta;
    }
    else if (w == "end" || w == "until")
    {
      --delta;
    }
  }
  return delta;
}

// Depth change of an untokenized line from its first word (its end is unknown: a too long line keeps only its start).
int block_delta_raw(std::string_view line)
{
  std::size_t n = 0;
  while (n < line.size() && ((line[n] >= 'a' && line[n] <= 'z') || line[n] == '_'))
  {
    ++n;
  }
  return delta_of(line.substr(0, n), std::string_view(), false);
}

} // namespace grenton::static_script

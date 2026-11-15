// Template forms of the req: grammar (req_templates.h): the cluBridge Names and Health bodies matched token by token
// against their fixed text, their parameters kept as spans into the body and read again at answer time.

#include "req_templates.h"

#include <cstring>
#include <initializer_list>

namespace grenton::static_script
{
namespace
{

// Longest fixed fragment matched in one call (each fragment below is shorter).
constexpr std::size_t kFragmentMax = 128;

// The current tokens of `a` and `b` are equal: same kind and text (a string by its decoded text).
bool same_token(const Cursor &a, const Cursor &b)
{
  return a.t.kind == b.t.kind && a.view() == b.view();
}

// The next tokens of `c` are exactly the tokens of the Lua text `fragment` (lexed with the same lexer, so `==`, `..`
// and `~=` split the same way); false on the first difference or at the end of the body.
bool fixed(Cursor &c, std::string_view fragment)
{
  char buf[kFragmentMax];
  if (fragment.size() > sizeof buf)
  {
    return false;
  }
  std::memcpy(buf, fragment.data(), fragment.size());
  Cursor f{buf, static_cast<std::uint16_t>(fragment.size())};
  while (f.next())
  {
    if (!c.next() || !same_token(c, f))
    {
      return false;
    }
  }
  return true;
}

// The current token is the name `name`.
bool name_at(const Cursor &c, std::string_view name)
{
  return c.t.kind == Tok::Name && c.view() == name;
}

// The current token is a string written without an escape (its decoded text is its source text).
bool plain_string(const Cursor &c)
{
  return c.t.kind == Tok::String && c.r == c.t.pos + c.t.len + 1u;
}

// The next token is a string written without an escape.
bool next_plain_string(Cursor &c)
{
  return c.next() && plain_string(c);
}

// The rest of the body after `end)()`: nothing, or one ';'.
bool body_end(Cursor &c)
{
  if (c.next() && (!c.punct(';') || c.next()))
  {
    return false;
  }
  return !c.bad;
}

// A Lua table constructor whose '{' is the current token: entries read by `entry` (called on the first token of
// each), ',' or ';' between them and an optional trailing separator, may be empty; leaves the cursor on its '}' and
// keeps the text from '{' to '}' and the entry count in `list`.
template <typename Entry> Problem table_of(Cursor &c, ReqList &list, Entry entry)
{
  const std::uint16_t from = c.t.pos;
  list.count = 0;
  bool need_entry = false; // after a separator only an entry or the closing '}' may follow
  for (;;)
  {
    if (!c.next())
    {
      return AnomalyKind::Unsupported;
    }
    if (c.punct('}'))
    {
      break;
    }
    if (list.count > 0 && !need_entry)
    {
      if (!c.separator())
      {
        return AnomalyKind::Unsupported;
      }
      need_entry = true;
      continue;
    }
    const Problem problem = list.count == 0xFFFFu ? Problem(AnomalyKind::Unsupported) : entry(c);
    if (problem)
    {
      return problem;
    }
    ++list.count;
    need_entry = false;
  }
  list.text = c.text + from;
  list.len = static_cast<std::uint16_t>(c.r - from);
  return Problem();
}

// One allow-list entry: a string without an escape.
Problem allow_entry(Cursor &c)
{
  return plain_string(c) ? Problem() : Problem(AnomalyKind::Unsupported);
}

// The `prefix == "P" or prefix == "Q" ...` literals after `local wanted =`: keeps the span from the first `prefix`
// to the last literal; leaves the cursor on the token after them (the `local` of the next statement).
Problem prefix_literals(Cursor &c, ReqList &span)
{
  std::uint16_t from = 0;
  span.count = 0;
  do
  {
    if (!c.next() || !name_at(c, "prefix") || span.count == 0xFFFFu)
    {
      return AnomalyKind::Unsupported;
    }
    from = span.count == 0 ? c.t.pos : from;
    if (!fixed(c, "==") || !next_plain_string(c))
    {
      return AnomalyKind::Unsupported;
    }
    ++span.count;
    span.len = static_cast<std::uint16_t>(c.r - from);
  } while (c.next() && name_at(c, "or"));
  span.text = c.text + from;
  return name_at(c, "local") ? Problem() : Problem(AnomalyKind::Unsupported);
}

// The PAN filter `readable = true if wanted and prefix == A then if F then` (the `local` before it already read):
// the prefix A and the switch F.
Problem pan_filter(Cursor &c, ReqCall &out)
{
  if (!fixed(c, "readable = true if wanted and prefix ==") || !next_plain_string(c))
  {
    return AnomalyKind::Unsupported;
  }
  out.allow_prefix = c.view();
  if (!fixed(c, "then if") || !c.next() || !(name_at(c, "true") || name_at(c, "false")))
  {
    return AnomalyKind::Unsupported;
  }
  out.allow_filter = name_at(c, "true");
  return Problem();
}

// The limit N of `while #objects > N do`: an integer numeral >= 0 (a negative one loops for ever on the CLU).
Problem names_limit(Cursor &c, ReqCall &out)
{
  if (!fixed(c, "table.sort(objects) while #objects >") || !next_integer(c, out.limit) || out.limit < 0)
  {
    return AnomalyKind::Unsupported;
  }
  return Problem();
}

// The fixed fragments `fragments` follow in order (Unsupported at the first difference).
Problem expect(Cursor &c, std::initializer_list<std::string_view> fragments)
{
  for (const std::string_view fragment : fragments)
  {
    if (!fixed(c, fragment))
    {
      return AnomalyKind::Unsupported;
    }
  }
  return Problem();
}

// The Names statements from the allow-list loop to `if F then` (the allow-list table already read).
Problem names_middle(Cursor &c, ReqCall &out)
{
  Problem problem = expect(c, {") do pan_allowed[name] = true end local objects = {} for name, value in pairs(_G) do",
                               "local prefix = type(name) == \"string\" and name:match(\"^[A-Z]+\") or \"\"",
                               "local wanted ="});
  problem = problem ? problem : prefix_literals(c, out.prefixes);
  return problem ? problem : pan_filter(c, out);
}

// The Names statements after `if F then` to the end of the body.
Problem names_tail(Cursor &c, ReqCall &out)
{
  Problem problem =
      expect(c, {"then readable = pan_allowed[name] end end",
                 "if type(name) == \"string\" and type(value) == \"userdata\" and wanted and readable then",
                 "objects[#objects + 1] = name end end"});
  problem = problem ? problem : names_limit(c, out);
  problem = problem ? problem
                    : expect(c, {"do objects[#objects] = nil end return \"names:\" .. table.concat(objects, \",\")",
                                 "end)()"});
  return problem || body_end(c) ? problem : Problem(AnomalyKind::Unsupported);
}

// The Names body after `( function ( ) local pan_allowed`.
Problem names_body(Cursor &c, ReqCall &out)
{
  out.form = ReqForm::Names;
  if (!fixed(c, "= {} for _, name in ipairs(") || !c.next() || !c.punct('{'))
  {
    return AnomalyKind::Unsupported;
  }
  Problem problem = table_of(c, out.allow, allow_entry);
  problem = problem ? problem : names_middle(c, out);
  return problem ? problem : names_tail(c, out);
}

// A `q` name may be read: a declared object other than a virtual one (A-103) or a remote CLU (Unsupported, as every
// req: body naming one), or no object and no global of the CLU environment (UserVariable).
Problem query_name(const Program &p, std::string_view name)
{
  const std::uint16_t object = find_object(p, name);
  if (object == kNone)
  {
    return known_global(name) ? Problem(AnomalyKind::UserVariable) : Problem();
  }
  switch (p.t.objects[object].kind)
  {
  case ObjectKind::Virtual:
    return AnomalyKind::VirtualObject;
  case ObjectKind::RemoteClu:
    return AnomalyKind::Unsupported;
  default:
    return Problem();
  }
}

// One `{"NAME", n}` entry of `q`, its '{' the current token; leaves the cursor on its '}'.
Problem query_entry(const Program &p, Cursor &c)
{
  if (!c.punct('{') || !next_plain_string(c))
  {
    return AnomalyKind::Unsupported;
  }
  const Problem name = query_name(p, c.view());
  if (name)
  {
    return name;
  }
  std::uint8_t feature = 0;
  if (!c.next() || !c.separator() || !next_index(c, feature) || !c.next())
  {
    return AnomalyKind::Unsupported;
  }
  if (c.separator() && !c.next())
  {
    return AnomalyKind::Unsupported;
  }
  return c.punct('}') ? Problem() : Problem(AnomalyKind::Unsupported);
}

// The return line after `return "health:" ..` up to its `end`: the alive text with the fields, the alive text only
// (both only with the alive block: else `alive` is an undefined global), or the fields only.
Problem health_return(Cursor &c, ReqCall &out)
{
  if (!c.next())
  {
    return AnomalyKind::Unsupported;
  }
  bool ok = false;
  if (c.punct('(') && out.alive && fixed(c, "string.gsub(alive, \"|\", \"/\"))") && c.next())
  {
    out.health_return = name_at(c, "end") ? HealthReturn::Alive : HealthReturn::AliveFields;
    ok = name_at(c, "end") || (c.punct('.') && fixed(c, ". \"|\" .. table.concat(out, \"|\") end"));
  }
  else if (name_at(c, "table"))
  {
    out.health_return = HealthReturn::Fields;
    ok = fixed(c, ".concat(out, \"|\") end");
  }
  return ok ? Problem() : Problem(AnomalyKind::Unsupported);
}

// The Health statements after the `q` table to the end of the body.
Problem health_tail(Cursor &c, ReqCall &out)
{
  Problem problem =
      expect(c, {"local out = {} for k = 1, #q do local o = rawget(_G, q[k][1]) local v = \"?\" if o ~= nil then",
                 "local ok, r = pcall(o.get, o, q[k][2]) if ok then v = tostring(r) else v = \"!\" end end",
                 "out[k] = (string.gsub(v, \"|\", \"/\")) end return \"health:\" .."});
  problem = problem ? problem : health_return(c, out);
  problem = problem ? problem : expect(c, {")()"});
  return problem || body_end(c) ? problem : Problem(AnomalyKind::Unsupported);
}

// The Health body after `( function ( ) local`, the current token `alive` or `q`.
Problem health_body(const Program &p, Cursor &c, ReqCall &out)
{
  out.form = ReqForm::Health;
  out.alive = name_at(c, "alive");
  Problem problem =
      out.alive ? expect(c, {"= \"-\" local ca = rawget(_G, \"checkAlive\") if type(ca) == \"function\" then",
                             "local ok, r = pcall(ca) if ok then alive = tostring(r) else alive = \"!\" end end",
                             "local q"})
                : Problem();
  if (!problem && (!fixed(c, "=") || !c.next() || !c.punct('{')))
  {
    problem = AnomalyKind::Unsupported;
  }
  problem = problem ? problem : table_of(c, out.query, [&p](Cursor &e) { return query_entry(p, e); });
  return problem ? problem : health_tail(c, out);
}

} // namespace

// `function ( ) local` then the first local names the template: pan_allowed (Names), alive or q (Health).
Problem parse_template(const Program &p, Cursor &c, ReqCall &out)
{
  if (!fixed(c, "() local") || !c.next())
  {
    return AnomalyKind::Unsupported;
  }
  if (name_at(c, "pan_allowed"))
  {
    return names_body(c, out);
  }
  if (name_at(c, "alive") || name_at(c, "q"))
  {
    return health_body(p, c, out);
  }
  return AnomalyKind::Unsupported;
}

// Scans the span for its next string token (the strings have no escape, so scanning again decodes nothing).
bool template_string(const ReqList &span, std::uint16_t &cursor, std::string_view &s)
{
  if (span.text == nullptr)
  {
    return false;
  }
  Cursor c{span.text, span.len, cursor};
  while (c.next())
  {
    if (c.t.kind == Tok::String)
    {
      s = c.view();
      cursor = c.r;
      return true;
    }
  }
  cursor = c.r;
  return false;
}

// Scans `q` for the next entry: its name string, the separator, its index numeral.
bool template_query(const ReqList &q, std::uint16_t &cursor, std::string_view &name, std::uint8_t &feature)
{
  if (q.text == nullptr)
  {
    return false;
  }
  Cursor c{q.text, q.len, cursor};
  while (c.next())
  {
    if (c.t.kind == Tok::String)
    {
      name = c.view();
      c.next(); // the separator
      feature = 0;
      next_index(c, feature);
      cursor = c.r;
      return true;
    }
  }
  cursor = c.r;
  return false;
}

} // namespace grenton::static_script

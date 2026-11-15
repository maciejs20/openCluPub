// Packed action records of the static program (static_program.h, operator 2026-10-19 RAM layout): one record per
// action, a few bytes for a set with a number up to the length of a remote call text.  Layout (little endian, no
// alignment):
//
//   head   kind (bits 0-2) | argc (bits 4-6) | more (bit 7: the next record belongs to the same slot)
//   index  method or feature index
//   target u16 object (or variable of SetVar / Assign)
//   argc arguments, each a tag: ArgKind (bits 0-3) and a sub field (bits 4-7), then its payload:
//     Nil      -
//     Boolean  - (sub = 0 or 1)
//     Integer  1, 2, 4 or 8 bytes, sign-extended (sub = 0..3, the shortest that holds the value)
//     Float    8 bytes (the double)
//     String   u16 length, the bytes, NUL (so a String value can view the pool as a C text)
//     Global   as String (the name of a global om.lua does not declare)
//     Get      u16 object, u8 feature
//     Var      u16 variable
//     Remote   u16 object, u8 method, u16 length, the bytes, NUL
//     Expr     u8 item count, then the items: each an argument of the kinds above (never Expr) or an operator
//     Op       - (sub = ExprOp)
//
// Pure logic on the caller's tables.

#include "static_program.h"

#include <cstring>

namespace grenton::static_script
{
namespace
{

constexpr std::uint8_t kKindMask = 0x07;
constexpr std::uint8_t kArgcShift = 4;
constexpr std::uint8_t kArgcMask = 0x07;
constexpr std::uint8_t kMoreBit = 0x80;
constexpr std::size_t kHeadBytes = 4;
constexpr std::uint8_t kTagKindMask = 0x0F;
constexpr std::uint8_t kTagSubShift = 4;

// Bytes of an integer payload by width code.
constexpr std::size_t kIntBytes[] = {1, 2, 4, 8};

// Shortest width code of `v`.
std::uint8_t int_width(std::int64_t v)
{
  if (v >= -128 && v <= 127)
  {
    return 0;
  }
  if (v >= -32768 && v <= 32767)
  {
    return 1;
  }
  if (v >= INT32_MIN && v <= INT32_MAX)
  {
    return 2;
  }
  return 3;
}

std::size_t arg_bytes(const Value &v, const ExprItems *items);

// Bytes of the items of an Expr argument (its count byte included): from `items` for a parsed action, the item bytes
// its `text` views for a decoded one.
std::size_t expr_bytes(const Value &v, const ExprItems *items)
{
  if (items == nullptr)
  {
    return 1 + v.text.size();
  }
  std::size_t n = 1;
  for (std::uint8_t k = 0; items != nullptr && k < v.feature && v.object + k < items->count; ++k)
  {
    n += arg_bytes(items->item[v.object + k], nullptr);
  }
  return n;
}

// Bytes one argument takes (tag included); an Expr argument with its items from `items`.
std::size_t arg_bytes(const Value &v, const ExprItems *items)
{
  switch (v.kind)
  {
  case ArgKind::Expr:
    return 1 + expr_bytes(v, items);
  case ArgKind::Integer:
    return 1 + kIntBytes[int_width(v.integer)];
  case ArgKind::Float:
    return 1 + sizeof(double);
  case ArgKind::String:
  case ArgKind::Global:
    return 1 + 2 + v.text.size() + 1;
  case ArgKind::Get:
    return 1 + 3;
  case ArgKind::Var:
    return 1 + 2;
  case ArgKind::Remote:
    return 1 + 3 + 2 + v.text.size() + 1;
  default:
    return 1; // Nil, Boolean
  }
}

// Writer of one record.
struct Out
{
  std::uint8_t *at;

  // One byte.
  void u8(std::uint8_t b) { *at++ = b; }
  // A little-endian u16.
  void u16(std::uint16_t v)
  {
    u8(static_cast<std::uint8_t>(v));
    u8(static_cast<std::uint8_t>(v >> 8));
  }
  // `n` low bytes of `v`, little endian.
  void bytes_of(std::uint64_t v, std::size_t n)
  {
    for (std::size_t i = 0; i < n; ++i)
    {
      u8(static_cast<std::uint8_t>(v >> (8 * i)));
    }
  }
  // A length-prefixed text with its NUL.
  void text(std::string_view s)
  {
    u16(static_cast<std::uint16_t>(s.size()));
    std::memcpy(at, s.data(), s.size());
    at += s.size();
    u8(0);
  }
};

void put_arg(Out &o, const Value &v, const ExprItems *items);

// Writes an Expr argument: its tag, the item count and the items from `items`.
void put_expr(Out &o, const Value &v, const ExprItems *items)
{
  std::uint8_t n = 0;
  while (items != nullptr && n < v.feature && v.object + n < items->count)
  {
    ++n;
  }
  o.u8(static_cast<std::uint8_t>(ArgKind::Expr));
  o.u8(n);
  for (std::uint8_t k = 0; k < n; ++k)
  {
    put_arg(o, items->item[v.object + k], nullptr);
  }
}

// Writes one argument (an Expr argument with its items from `items`).
void put_arg(Out &o, const Value &v, const ExprItems *items)
{
  const auto kind = static_cast<std::uint8_t>(v.kind);
  switch (v.kind)
  {
  case ArgKind::Expr:
    put_expr(o, v, items);
    return;
  case ArgKind::Op:
    o.u8(static_cast<std::uint8_t>(kind | (v.feature << kTagSubShift)));
    return;
  case ArgKind::Boolean:
    o.u8(static_cast<std::uint8_t>(kind | ((v.integer != 0 ? 1u : 0u) << kTagSubShift)));
    return;
  case ArgKind::Integer:
  {
    const std::uint8_t w = int_width(v.integer);
    o.u8(static_cast<std::uint8_t>(kind | (w << kTagSubShift)));
    o.bytes_of(static_cast<std::uint64_t>(v.integer), kIntBytes[w]);
    return;
  }
  case ArgKind::Float:
  {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &v.number, sizeof bits);
    o.u8(kind);
    o.bytes_of(bits, sizeof bits);
    return;
  }
  case ArgKind::String:
  case ArgKind::Global:
    o.u8(kind);
    o.text(v.text);
    return;
  case ArgKind::Get:
    o.u8(kind);
    o.u16(v.object);
    o.u8(v.feature);
    return;
  case ArgKind::Var:
    o.u8(kind);
    o.u16(v.object);
    return;
  case ArgKind::Remote:
    o.u8(kind);
    o.u16(v.object);
    o.u8(v.feature);
    o.text(v.text);
    return;
  default:
    o.u8(kind);
    return;
  }
}

// Reader of one record within the used records.
struct In
{
  const std::uint8_t *at;
  const std::uint8_t *end;
  const std::uint8_t *base; // the first record byte (offsets of Expr items)
  bool ok = true;

  // One byte (0 past the end, `ok` false).
  std::uint8_t u8()
  {
    if (at >= end)
    {
      ok = false;
      return 0;
    }
    return *at++;
  }
  // A little-endian u16.
  std::uint16_t u16()
  {
    const std::uint8_t lo = u8();
    return static_cast<std::uint16_t>(lo | (u8() << 8));
  }
  // `n` bytes little endian.
  std::uint64_t bytes_of(std::size_t n)
  {
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < n; ++i)
    {
      v |= static_cast<std::uint64_t>(u8()) << (8 * i);
    }
    return v;
  }
  // A length-prefixed text (the NUL after it is skipped).
  std::string_view text()
  {
    const std::uint16_t n = u16();
    if (static_cast<std::size_t>(end - at) < static_cast<std::size_t>(n) + 1u)
    {
      ok = false;
      return {};
    }
    const std::string_view s(reinterpret_cast<const char *>(at), n);
    at += n + 1;
    return s;
  }
};

// Sign-extends the `n` low bytes of `v`.
std::int64_t sign_extend(std::uint64_t v, std::size_t n)
{
  if (n >= 8)
  {
    return static_cast<std::int64_t>(v);
  }
  const std::uint64_t sign = std::uint64_t{1} << (8 * n - 1);
  return static_cast<std::int64_t>((v ^ sign) - sign);
}

void get_arg(In &in, Value &v, bool in_expr);

// The items of an Expr argument: its count, the record offset of its first item, the items skipped (an Expr inside
// an expression is a broken record) and their bytes viewed by `text` (action_bytes() of a decoded action).
void get_expr(In &in, Value &v)
{
  v.feature = in.u8();
  const std::uint8_t *first = in.at;
  v.object = static_cast<std::uint16_t>(first - in.base);
  for (std::uint8_t k = 0; k < v.feature && in.ok; ++k)
  {
    Value item;
    get_arg(in, item, true);
  }
  v.text = std::string_view(reinterpret_cast<const char *>(first), static_cast<std::size_t>(in.at - first));
}

// An Expr argument (never inside an expression) or an operator item (only inside one); else a broken record.
void get_expression_part(In &in, Value &v, bool in_expr, std::uint8_t sub)
{
  if (v.kind == ArgKind::Op)
  {
    v.feature = sub;
    in.ok = in.ok && in_expr && sub <= static_cast<std::uint8_t>(ExprOp::Neg);
    return;
  }
  if (in_expr)
  {
    in.ok = false;
    return;
  }
  get_expr(in, v);
}

// Reads one argument (`in_expr`: an item of an expression, never an Expr itself).
void get_arg(In &in, Value &v, bool in_expr)
{
  const std::uint8_t tag = in.u8();
  v = Value{};
  v.kind = static_cast<ArgKind>(tag & kTagKindMask);
  const std::uint8_t sub = static_cast<std::uint8_t>(tag >> kTagSubShift);
  if (v.kind == ArgKind::Expr || v.kind == ArgKind::Op)
  {
    get_expression_part(in, v, in_expr, sub);
    return;
  }
  switch (v.kind)
  {
  case ArgKind::Boolean:
    v.integer = sub != 0 ? 1 : 0;
    return;
  case ArgKind::Integer:
  {
    const std::size_t n = kIntBytes[sub & 3u];
    v.integer = sign_extend(in.bytes_of(n), n);
    return;
  }
  case ArgKind::Float:
  {
    const std::uint64_t bits = in.bytes_of(sizeof(double));
    std::memcpy(&v.number, &bits, sizeof bits);
    return;
  }
  case ArgKind::String:
  case ArgKind::Global:
    v.text = in.text();
    return;
  case ArgKind::Get:
    v.object = in.u16();
    v.feature = in.u8();
    return;
  case ArgKind::Var:
    v.object = in.u16();
    return;
  case ArgKind::Remote:
    v.object = in.u16();
    v.feature = in.u8();
    v.text = in.text();
    return;
  default:
    v.kind = ArgKind::Nil;
    return;
  }
}

} // namespace

// Head plus every argument.
std::size_t action_bytes(const Action &a, const ExprItems *items)
{
  std::size_t n = kHeadBytes;
  for (std::uint8_t i = 0; i < a.argc && i < kMaxArgs; ++i)
  {
    n += arg_bytes(a.args[i], items);
  }
  return n;
}

// Counting parse: the size only; fill parse: the bytes within record_cap.
std::uint16_t add_action(Program &p, const Action &a, const ExprItems *items)
{
  const std::size_t n = action_bytes(a, items);
  if (p.record_bytes + n > kRecordBytesMax)
  {
    return kNone;
  }
  const auto offset = static_cast<std::uint16_t>(p.record_bytes);
  if (p.fill)
  {
    if (p.t.records == nullptr || p.record_bytes + n > p.t.record_cap)
    {
      return kNone; // the file changed between the passes
    }
    Out o{p.t.records + p.record_bytes};
    o.u8(static_cast<std::uint8_t>((static_cast<std::uint8_t>(a.kind) & kKindMask) |
                                   ((a.argc & kArgcMask) << kArgcShift)));
    o.u8(a.index);
    o.u16(a.target);
    for (std::uint8_t i = 0; i < a.argc && i < kMaxArgs; ++i)
    {
      put_arg(o, a.args[i], items);
    }
  }
  p.record_bytes += static_cast<std::uint32_t>(n);
  p.record_peak = p.record_bytes > p.record_peak ? p.record_bytes : p.record_peak;
  p.actions = static_cast<std::uint16_t>(p.actions + 1);
  return offset;
}

// Decodes one record of the used records.
bool decode_action(const Program &p, std::uint16_t offset, Action &out, bool &more, std::uint16_t &next)
{
  if (p.t.records == nullptr || offset >= p.record_bytes || offset + kHeadBytes > p.record_bytes)
  {
    return false;
  }
  In in{p.t.records + offset, p.t.records + p.record_bytes, p.t.records};
  const std::uint8_t head = in.u8();
  out = Action{};
  out.kind = static_cast<ActionKind>(head & kKindMask);
  out.argc = static_cast<std::uint8_t>((head >> kArgcShift) & kArgcMask);
  more = (head & kMoreBit) != 0;
  out.index = in.u8();
  out.target = in.u16();
  for (std::uint8_t i = 0; i < out.argc && i < kMaxArgs; ++i)
  {
    get_arg(in, out.args[i], false);
  }
  next = static_cast<std::uint16_t>(in.at - p.t.records);
  return in.ok && out.argc <= kMaxArgs;
}

// One item of an expression of the used records.
bool expr_item(const Program &p, std::uint16_t &offset, Value &out)
{
  if (p.t.records == nullptr || offset >= p.record_bytes)
  {
    return false;
  }
  In in{p.t.records + offset, p.t.records + p.record_bytes, p.t.records};
  get_arg(in, out, true);
  offset = static_cast<std::uint16_t>(in.at - p.t.records);
  return in.ok;
}

// Sets or clears the `more` bit of a record.
void set_more(Program &p, std::uint16_t offset, bool more)
{
  if (p.t.records == nullptr || offset >= p.record_bytes)
  {
    return;
  }
  std::uint8_t &head = p.t.records[offset];
  head = static_cast<std::uint8_t>(more ? head | kMoreBit : head & ~kMoreBit);
}

} // namespace grenton::static_script

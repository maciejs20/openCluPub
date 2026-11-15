// Arithmetic of the static engine's expressions (lua_arith.h): Lua 5.3 lvm.c integer and float operators.

#include "lua_arith.h"

#include "lua_lexer.h"

namespace grenton::static_script
{
namespace
{

// A value of kind Integer.
Value integer_value(std::int64_t i)
{
  Value v;
  v.kind = ArgKind::Integer;
  v.integer = i;
  return v;
}

// A value of kind Float.
Value float_value(double d)
{
  Value v;
  v.kind = ArgKind::Float;
  v.number = d;
  return v;
}

// The float of a number operand (luai_num* take lua_Number); false for a non-number.
bool as_float(const Value &v, double &out)
{
  if (v.kind == ArgKind::Integer)
  {
    out = static_cast<double>(v.integer);
    return true;
  }
  if (v.kind == ArgKind::Float)
  {
    out = v.number;
    return true;
  }
  return false;
}

// Integer + - * with the wrap-around of intop (unsigned arithmetic, l_castU2S).
std::int64_t integer_op(ExprOp op, std::int64_t a, std::int64_t b)
{
  const auto ua = static_cast<std::uint64_t>(a);
  const auto ub = static_cast<std::uint64_t>(b);
  switch (op)
  {
  case ExprOp::Add:
    return static_cast<std::int64_t>(ua + ub);
  case ExprOp::Sub:
    return static_cast<std::int64_t>(ua - ub);
  default:
    return static_cast<std::int64_t>(ua * ub);
  }
}

// Float + - * / (luai_numadd, luai_numsub, luai_nummul, luai_numdiv).
double float_op(ExprOp op, double a, double b)
{
  switch (op)
  {
  case ExprOp::Add:
    return a + b;
  case ExprOp::Sub:
    return a - b;
  case ExprOp::Mul:
    return a * b;
  default:
    return a / b;
  }
}

} // namespace

// Numbers unchanged; a string through luaO_str2num, then as a float (luaV_tonumber_ answers a lua_Number).
Value arith_operand(const Value &v)
{
  if (v.kind == ArgKind::Integer || v.kind == ArgKind::Float)
  {
    return v;
  }
  if (v.kind != ArgKind::String)
  {
    return Value{};
  }
  const Number n = string_number(v.text);
  if (n.kind == NumKind::Integer)
  {
    return float_value(static_cast<double>(n.integer));
  }
  return n.kind == NumKind::Float ? float_value(n.number) : Value{};
}

// OP_ADD / OP_SUB / OP_MUL: two integers stay integer, else both as floats; OP_DIV: always floats.
bool arith_binary(ExprOp op, const Value &a, const Value &b, Value &out)
{
  if (op != ExprOp::Div && a.kind == ArgKind::Integer && b.kind == ArgKind::Integer)
  {
    out = integer_value(integer_op(op, a.integer, b.integer));
    return true;
  }
  double x = 0;
  double y = 0;
  if (!as_float(a, x) || !as_float(b, y))
  {
    return false; // luaT_trybinTM: no metamethod, "attempt to perform arithmetic on ..."
  }
  out = float_value(float_op(op, x, y));
  return true;
}

// OP_UNM: an integer negated with wrap-around (intop(-, 0, x)), a float negated.
bool arith_negate(const Value &a, Value &out)
{
  if (a.kind == ArgKind::Integer)
  {
    out = integer_value(integer_op(ExprOp::Sub, 0, a.integer));
    return true;
  }
  if (a.kind != ArgKind::Float)
  {
    return false;
  }
  out = float_value(-a.number);
  return true;
}

// Pushes the operand's arithmetic value.
bool ExprStack::push(const Value &operand)
{
  if (depth >= kExprDepthMax)
  {
    return false;
  }
  v[depth++] = arith_operand(operand);
  return true;
}

// The operator on the top value(s).
bool ExprStack::apply(ExprOp op)
{
  if (op == ExprOp::Neg)
  {
    return depth >= 1 && arith_negate(v[depth - 1], v[depth - 1]);
  }
  if (depth < 2)
  {
    return false;
  }
  Value r;
  if (!arith_binary(op, v[depth - 2], v[depth - 1], r))
  {
    return false;
  }
  depth = static_cast<std::uint8_t>(depth - 1);
  v[depth - 1] = r;
  return true;
}

// The single value left.
Value ExprStack::result() const
{
  return depth == 1 ? v[0] : Value{};
}

} // namespace grenton::static_script

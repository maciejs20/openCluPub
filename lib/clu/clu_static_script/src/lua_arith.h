#pragma once

// Arithmetic of the static engine's expressions (P-47, Z-740 (5)): the Lua 5.3 operators + - * / and the unary minus
// on the plain values of the static program (static_program.h), as lvm.c runs OP_ADD, OP_SUB, OP_MUL, OP_DIV and
// OP_UNM: two integers give an integer (wrapping modulo 2^64), any float or numeric string operand gives a float
// (luaV_tonumber_ converts a string to a float), `/` always gives a float, and any other operand (nil, a boolean, a
// string that is no numeral) raises the Lua error "attempt to perform arithmetic on ..." when the operator runs.
// The evaluation stack keeps the operands in the order Lua evaluates them (reverse Polish items, ExprItems).
// Pure logic; any task, one stack per evaluation.

#include <cstdint>

#include "static_program.h"

namespace grenton::static_script
{

// The value an operand of arithmetic stands for: an Integer or Float as it is, a numeric string as a Float (Lua
// 5.3 cvt2num), anything else Nil (not a number: the operator that takes it raises the Lua error).
Value arith_operand(const Value &v);

// Operand stack of one expression (kExprDepthMax values, each Integer, Float or the Nil of a non-number).
struct ExprStack
{
  Value v[kExprDepthMax];
  std::uint8_t depth = 0;

  // Pushes the arith_operand() of `operand`; false when the stack is full (a broken record).
  bool push(const Value &operand);
  // Applies `op` to the top value (Neg) or the top two values (in order: the lower one is the left operand) and
  // keeps the result in their place; false for a Lua error (an operand that is no number) or too few values.
  bool apply(ExprOp op);
  // The value of a finished expression: the single value left (nil for a broken record).
  Value result() const;
};

// One binary operator on two operands (arith_operand values); false for a Lua error.
bool arith_binary(ExprOp op, const Value &a, const Value &b, Value &out);
// The unary minus of one operand; false for a Lua error.
bool arith_negate(const Value &a, Value &out);

} // namespace grenton::static_script

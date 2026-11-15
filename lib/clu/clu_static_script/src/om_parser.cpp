// Streaming parser of om.lua (om_parser.h): the line modes (top level, event function body, block not run), event
// function bookkeeping, add_event bindings with their slots and the load list.  The statement forms are in
// om_statements.cpp, the record bytes in action_record.cpp.

#include "om_parser.h"

#include <cstring>

namespace grenton::static_script
{

// Takes the next bytes; every complete line is handled at once.
void OmParser::feed(std::string_view chunk)
{
  while (reader_.next(chunk))
  {
    on_line();
  }
}

// Ends the file: the last line, then anything left open.  An unclosed function or block is one anomaly at its first
// line (on a CLU the whole om.lua would fail to compile); the function's actions are dropped.
void OmParser::finish()
{
  if (reader_.finish())
  {
    on_line();
  }
  if (mode_ == Mode::Function)
  {
    anomaly(block_line_, AnomalyKind::Unsupported);
    drop_function();
  }
  else if (mode_ == Mode::Block)
  {
    anomaly(block_line_, AnomalyKind::Unsupported);
  }
  mode_ = Mode::Top;
  settle_function();
}

// Adds an anomaly of om.lua.
void OmParser::anomaly(std::uint32_t line, AnomalyKind kind)
{
  report(p_, File::Om, line, kind);
}

// Handles one ended line.  The fixed OM text (helper functions, `_type = {}`) is compared before tokenizing, because
// the lexer decodes strings in place.
void OmParser::on_line()
{
  const std::string_view raw = reader_.text();
  const bool too_long = reader_.too_long();
  if (mode_ == Mode::Top && !too_long && fixed_top_text(raw))
  {
    return;
  }
  const bool matched = mode_ == Mode::Block && !too_long && expected_ != nullptr &&
                       expected_pos_ < expected_->count && raw == expected_->lines[expected_pos_];
  if (too_long)
  {
    raw_line(AnomalyKind::LineTooLong);
    return;
  }
  if (raw.empty())
  {
    return;
  }
  if (tokenize(reader_.data(), reader_.size(), tokens_) != LexResult::Ok)
  {
    raw_line(AnomalyKind::Unsupported);
    return;
  }
  if (tokens_.count == 0)
  {
    return; // a comment
  }
  const LineCtx l{reader_.data(), tokens_, reader_.number()};
  if (mode_ == Mode::Top)
  {
    top_line(l);
  }
  else if (mode_ == Mode::Function)
  {
    function_line(l);
  }
  else
  {
    block_line(l, matched);
  }
}

// Top-level fixed OM text: the first line of an OM helper opens its block, `_type = {}` passes.  True = handled.
bool OmParser::fixed_top_text(std::string_view raw)
{
  const Boilerplate *helper = boilerplate_for(raw);
  if (helper != nullptr)
  {
    settle_function();
    enter_block(1, helper);
    return true;
  }
  return is_type_table_line(raw);
}

// A line that could not be tokenized: one anomaly; its first word still opens or closes a block, so the parser keeps
// its place.
void OmParser::raw_line(AnomalyKind kind)
{
  anomaly(reader_.number(), kind);
  const int delta = block_delta_raw(reader_.text());
  if (mode_ == Mode::Top)
  {
    if (delta > 0)
    {
      settle_function();
      enter_block(delta, nullptr);
    }
    return;
  }
  if (mode_ == Mode::Function && fn_.lines < 0xFFFFu)
  {
    ++fn_.lines;
  }
  expected_ = nullptr;
  const int depth = static_cast<int>(depth_) + delta;
  depth_ = static_cast<std::uint16_t>(depth < 1 ? 1 : depth); // only a plain `end` line closes the body or block
}

// Top-level line: function, declaration, method call or anything else.
void OmParser::top_line(const LineCtx &l)
{
  if (name_is(l, 0, "function"))
  {
    start_function(l);
    return;
  }
  const int delta = block_delta(l);
  if (delta > 0)
  {
    // A line that opens a block (also an anonymous function inside a call or an assignment, Z-865): the block is
    // not run, every line up to its end is an anomaly.
    anomaly(l.number, classify_other(p_, l));
    enter_block(delta, nullptr);
    return;
  }
  if (is_declaration(l))
  {
    const Problem problem = parse_declaration(p_, l);
    if (problem)
    {
      anomaly(l.number, *problem);
    }
    return;
  }
  if (is_method_call(l) || is_set_var_call(l))
  {
    top_method(l);
    return;
  }
  if (is_variable_declaration(l) || is_type_entry(l))
  {
    top_variable(l);
    return;
  }
  anomaly(l.number, classify_other(p_, l));
}

// Top-level `function ...`: `function <name>()` opens an event function; any other form (parameters, a dotted
// name, a one-line body) is an unsupported block.
void OmParser::start_function(const LineCtx &l)
{
  settle_function();
  const bool plain = l.tk.count == 4 && l.tk.tok[1].kind == Tok::Name && punct_is(l, 2, '(') && punct_is(l, 3, ')');
  const std::string_view name = text_at(l, 1);
  if (!plain || name.size() > kFunctionNameMax)
  {
    anomaly(l.number, plain ? AnomalyKind::NameTooLong : AnomalyKind::Unsupported);
    enter_block(block_delta(l), nullptr);
    return;
  }
  fn_ = Fn{};
  std::memcpy(fn_.name, name.data(), name.size());
  fn_.first = p_.record_bytes;
  fn_.actions_mark = p_.actions;
  fn_.line = l.number;
  fn_.state = FnState::Open;
  block_line_ = l.number;
  mode_ = Mode::Function;
  depth_ = 1;
}

// Line of an event function body: `end` closes it; at the body level an action or an anomaly; inside a nested
// block (not run) every line is an anomaly.
void OmParser::function_line(const LineCtx &l)
{
  if (depth_ == 1 && l.tk.count == 1 && name_is(l, 0, "end"))
  {
    fn_.count = static_cast<std::uint16_t>(p_.actions - fn_.actions_mark);
    fn_.end = p_.record_bytes;
    fn_.state = FnState::Closed;
    mode_ = Mode::Top;
    depth_ = 0;
    if (observer_ != nullptr)
    {
      observer_(observer_ctx_, FunctionInfo{fn_.name, fn_.line, fn_.lines, fn_.count});
    }
    return;
  }
  if (fn_.lines < 0xFFFFu)
  {
    ++fn_.lines;
  }
  const int delta = block_delta(l);
  if (depth_ == 1 && delta == 0 && (is_method_call(l) || is_set_var_call(l)))
  {
    Action a;
    ExprItems items;
    Problem problem = parse_statement(p_, l, a, items);
    if (!problem && add_action(p_, a, &items) == kNone)
    {
      problem = AnomalyKind::TableFull;
    }
    if (problem)
    {
      anomaly(l.number, *problem);
    }
    return;
  }
  anomaly(l.number, depth_ > 1 ? AnomalyKind::Unsupported : classify_other(p_, l));
  const int depth = static_cast<int>(depth_) + delta;
  depth_ = static_cast<std::uint16_t>(depth < 1 ? 1 : depth);
}

// Line of a block that is not run: a line of the OM helper text passes, any other line is an anomaly (and ends the
// helper match); the block's depth leads back to the top level.
void OmParser::block_line(const LineCtx &l, bool matched)
{
  if (matched)
  {
    ++expected_pos_;
  }
  else
  {
    anomaly(l.number, AnomalyKind::Unsupported);
    expected_ = nullptr;
  }
  const int depth = static_cast<int>(depth_) + block_delta(l);
  if (depth <= 0)
  {
    if (expected_ != nullptr && expected_pos_ == expected_->count)
    {
      note_helper(expected_);
    }
    mode_ = Mode::Top;
    depth_ = 0;
    expected_ = nullptr;
    return;
  }
  depth_ = static_cast<std::uint16_t>(depth);
}

// Top-level `OBJ:method(...)` / `setVar(...)`: add_event binds; any other statement runs while om.lua is required
// (the Lua chunk runs top to bottom): the load list, in file order (OM writes the Storage registrations
// `STO99999:execute(4|2, "x")` there, Z-740).
void OmParser::top_method(const LineCtx &l)
{
  if (name_is(l, 2, "add_event"))
  {
    bind(l);
    return;
  }
  Action a;
  ExprItems items;
  const Problem problem = parse_statement(p_, l, a, items);
  if (problem)
  {
    anomaly(l.number, *problem);
    return;
  }
  load_action(a, l.number, &items);
}

// Top-level user variable lines: the declaration (its start value on the load list) and the _type entry.
void OmParser::top_variable(const LineCtx &l)
{
  Action assign;
  const Problem problem = is_type_entry(l) ? parse_type_entry(p_, l) : declare_variable(p_, l, assign);
  if (problem)
  {
    anomaly(l.number, *problem);
    return;
  }
  if (!is_type_entry(l))
  {
    load_action(assign, l.number);
  }
}

// Appends the record of a top-level action (with the items of its expressions) and its load list entry (TableFull
// when the records are full).
void OmParser::load_action(const Action &a, std::uint32_t line, const ExprItems *items)
{
  if (fn_.state == FnState::Closed)
  {
    settle_function(); // a closed, unbound function is dropped before records go behind it
  }
  const std::uint16_t offset = add_action(p_, a, items);
  if (offset == kNone)
  {
    anomaly(line, AnomalyKind::TableFull);
    return;
  }
  if (p_.fill && p_.loads < p_.t.load_cap)
  {
    p_.t.load[p_.loads] = offset;
  }
  p_.loads = static_cast<std::uint16_t>(p_.loads + 1);
}

// `OBJ:add_event(n, fn)`: binds the last function to (OBJ, n).  The function must be the one just closed (OM writes
// each add_event right after its function).  An object not run (unknown, virtual), an event index of 16 or more (the
// CLU keeps none, F-90) or a second body for the same event (P-44) drops a function bound nowhere else.  The
// counting parse widens the object's event vectors; the fill parse links the slots.
void OmParser::bind(const LineCtx &l)
{
  std::uint8_t event = 0;
  const Problem call = binding_problem(l, event);
  if (call)
  {
    anomaly(l.number, *call); // the function keeps waiting for its add_event
    return;
  }
  const std::uint16_t object = find_object(p_, text_at(l, 0));
  Problem problem = check_target(p_, object);
  if (!problem && (event >= kEventVectors || (p_.t.objects[object].bound & (1u << event)) != 0))
  {
    problem = AnomalyKind::Unsupported;
  }
  if (!problem && p_.fill && event >= p_.t.objects[object].events)
  {
    problem = AnomalyKind::TableFull; // the file changed between the passes
  }
  if (problem)
  {
    anomaly(l.number, *problem);
    if (fn_.state == FnState::Closed)
    {
      drop_function();
    }
    return;
  }
  Object &o = p_.t.objects[object];
  o.bound = static_cast<std::uint16_t>(o.bound | (1u << event));
  p_.events = static_cast<std::uint16_t>(p_.events + 1);
  if (!p_.fill && event + 1 > o.events)
  {
    o.events = static_cast<std::uint8_t>(event + 1);
  }
  if (p_.fill)
  {
    link_slots(o, event);
  }
  fn_.state = FnState::Bound;
}

// The records of the last function into the slots of (o, event): one per slot for the first three, the fourth slot
// for the rest, each record of that run but the last marked `more`.
void OmParser::link_slots(const Object &o, std::uint8_t event)
{
  std::uint16_t offset = static_cast<std::uint16_t>(fn_.first);
  const std::uint32_t base = static_cast<std::uint32_t>(o.slots) + static_cast<std::uint32_t>(event) * kSlotsPerEvent;
  for (std::uint16_t k = 0; k < fn_.count; ++k)
  {
    Action a;
    bool more = false;
    std::uint16_t next = 0;
    if (!decode_action(p_, offset, a, more, next))
    {
      return;
    }
    if (k < kSlotsPerEvent && base + k < p_.t.ref_cap)
    {
      p_.t.refs[base + k] = offset;
    }
    set_more(p_, offset, k + 1 >= kSlotsPerEvent && k + 1 < fn_.count);
    offset = next;
  }
}

// Checks an add_event line: its shape (Unsupported) and that it names the last function (UnknownObject).  Writes
// the event index.
Problem OmParser::binding_problem(const LineCtx &l, std::uint8_t &event) const
{
  const bool shape = l.tk.count == 8 && small_integer_at(l, 4, event) && punct_is(l, 5, ',') &&
                     l.tk.tok[6].kind == Tok::Name && punct_is(l, 7, ')');
  if (!shape)
  {
    return AnomalyKind::Unsupported;
  }
  const bool last = (fn_.state == FnState::Closed || fn_.state == FnState::Bound) && text_at(l, 6) == fn_.name;
  return last ? Problem() : Problem(AnomalyKind::UnknownObject);
}

// Removes the last function's records, only while nothing was written after them (a rewind past later records
// would leave their offsets pointing at freed bytes); an open function is still the last writer.
void OmParser::drop_function()
{
  if (fn_.state == FnState::Open || p_.record_bytes == fn_.end)
  {
    p_.record_bytes = fn_.first;
    p_.actions = fn_.actions_mark;
  }
  fn_.state = FnState::None;
}

// A closed function that got no add_event is never run: one anomaly at its header, its records dropped.
void OmParser::settle_function()
{
  if (fn_.state == FnState::Closed)
  {
    anomaly(fn_.line, AnomalyKind::Unsupported);
    drop_function();
  }
  fn_.state = FnState::None;
}

// Enters a block that is not run; a depth of 0 or less (the line closed itself) stays at the top level.
void OmParser::enter_block(int depth, const Boilerplate *expected)
{
  block_line_ = reader_.number();
  if (depth <= 0)
  {
    mode_ = Mode::Top;
    return;
  }
  mode_ = Mode::Block;
  depth_ = static_cast<std::uint16_t>(depth);
  expected_ = expected;
  expected_pos_ = 1;
}

// The flags of a helper of om.lua whose whole text matched: getVar for the req: getVar("x") and the Var arguments
// (Z-700), setVar for the SetVar actions, toboolean for setVar of a "boolean" variable.
void OmParser::note_helper(const Boilerplate *helper)
{
  switch (helper_kind(helper))
  {
  case Helper::GetVar:
    p_.get_var = true;
    break;
  case Helper::SetVar:
    p_.set_var = true;
    break;
  case Helper::ToBoolean:
    p_.to_boolean = true;
    break;
  default:
    break;
  }
}

} // namespace grenton::static_script

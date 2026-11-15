#pragma once

// Streaming parser of om.lua for the static engine (LITE, A-100): reads the file in chunks split anywhere and fills a
// Program (static_program.h) with the declared objects and user variables, the event slots of every binding
// `OBJ:add_event(n, fn)` with the action records of fn's body, the load list (top-level statements: the start values
// of the user variables, the Storage registrations `STO99999:execute(4|2, "x")`, any other top-level call) and an
// anomaly for every line the static grammar does not run.  Only comments, blank lines, the OM helper functions
// toboolean/setVar/getVar (matched by their exact text) and `_type = {}` pass without one.
//
// The grammar is the shape Object Manager writes (docs/grenton.md F-36, docs/zaleglosci.md Z-740): declarations and
// functions at the top level, `function <name>()` bodies of one statement per line closed by `end`, each followed by
// its add_event.  OnInit is the function bound to event 0 of the CLU object.  A function that is never bound, or bound
// to an object the engine does not run, leaves no records.  The same parser runs twice per load: counting (Program
// fill false) and filling (static_program.h).
//
// Memory: the line buffer and the tables are the caller's (`script_line_bytes` of the board spec, the pool sized by
// the counting parse); the parser itself keeps a token array of about 250 B.  Not shared between tasks.

#include <cstdint>
#include <string_view>

#include "line_reader.h"
#include "lua_lexer.h"
#include "om_grammar.h"
#include "static_program.h"

namespace grenton::static_script
{

// One closed `function <name>()` body (FunctionObserver).
struct FunctionInfo
{
  std::string_view name;
  std::uint32_t line;    // line of the `function` header
  std::uint16_t lines;   // statement lines of the body
  std::uint16_t actions; // actions kept from it (before its add_event decides whether they stay)
};

// Called for every closed function body, before its add_event (diagnostics; the native tests count bodies with it).
using FunctionObserver = void (*)(void *ctx, const FunctionInfo &info);

class OmParser
{
public:
  // Fills `program` (already reset() on its tables); lines go through `line_buf` (line_cap bytes, >= 1).
  OmParser(Program &program, char *line_buf, std::uint16_t line_cap) : p_(program), reader_(line_buf, line_cap) {}

  // Takes the next bytes of om.lua.
  void feed(std::string_view chunk);

  // Reports every closed function body to `observer` (nullptr: none).
  void observe(FunctionObserver observer, void *ctx)
  {
    observer_ = observer;
    observer_ctx_ = ctx;
  }

  // Ends the file: the last line without LF, an unclosed function or block, a function without add_event.  Call
  // once after the last feed().
  void finish();

private:
  // Where the parser is.
  enum class Mode : std::uint8_t
  {
    Top,      // top level of the file
    Function, // inside `function <name>()`: one action per line
    Block,    // inside a block that is not run (an OM helper while it matches, or an unsupported construct)
  };

  // State of the last function.
  enum class FnState : std::uint8_t
  {
    None,   // no function, or the last one was bound or dropped
    Open,   // its body is being read
    Closed, // its `end` was read; waits for its add_event
    Bound,  // bound at least once (a second add_event of the same function binds again)
  };

  // The last `function <name>()` read: its actions are `count` records from offset `first`.
  struct Fn
  {
    char name[kFunctionNameMax + 1] = {};
    std::uint32_t first = 0; // record offset of its first action
    std::uint32_t end = 0;   // record offset behind its last action (set at `end`)
    std::uint16_t count = 0;
    std::uint16_t lines = 0;
    std::uint16_t actions_mark = 0;
    std::uint32_t line = 0;
    FnState state = FnState::None;
  };

  // Handles the line the reader just ended.
  void on_line();
  // A line that could not be tokenized (too long or a bad string): one anomaly, block depth from its first word.
  void raw_line(AnomalyKind kind);
  // A tokenized line in each mode.
  void top_line(const LineCtx &l);
  void function_line(const LineCtx &l);
  void block_line(const LineCtx &l, bool matched);
  // Top-level fixed OM text (helper function header, `_type = {}`); true = handled.
  bool fixed_top_text(std::string_view raw);
  // Top-level `function ...`: an event function, an OM helper or an unsupported function.
  void start_function(const LineCtx &l);
  // Top-level `OBJ:method(...)` or `setVar(...)`: add_event, or a statement of the load list.
  void top_method(const LineCtx &l);
  // Top-level `x = <literal>` and `_type["x"] = "<type>"` of a user variable.
  void top_variable(const LineCtx &l);
  // An action of the load list (counting: only counted).
  void load_action(const Action &a, std::uint32_t line, const ExprItems *items = nullptr);
  // Fill parse: the slot references of (object, event) to the records of the last function.
  void link_slots(const Object &o, std::uint8_t event);
  // `OBJ:add_event(n, fn)` of the last function.
  void bind(const LineCtx &l);
  // Why an add_event line is no binding of the last function (no value = it is); writes its event index.
  Problem binding_problem(const LineCtx &l, std::uint8_t &event) const;
  // Removes the records of the last function (it is not bound).
  void drop_function();
  // A function still waiting for its add_event when the next one starts or the file ends is never bound.
  void settle_function();
  // Enters a block that is not run with `depth` open levels (0 = the line closed it already).
  void enter_block(int depth, const Boilerplate *expected);
  // Notes a helper whose whole text matched (the flags of Program).
  void note_helper(const Boilerplate *helper);
  // Adds an anomaly for line `line` of om.lua.
  void anomaly(std::uint32_t line, AnomalyKind kind);

  Program &p_;
  LineReader reader_;
  Tokens tokens_{};
  Mode mode_ = Mode::Top;
  std::uint16_t depth_ = 0;                 // open blocks in Function (body = 1) and Block mode
  const Boilerplate *expected_ = nullptr;   // OM helper text still matching in Block mode
  std::uint8_t expected_pos_ = 0;           // next expected line of it
  std::uint32_t block_line_ = 0;            // line that opened the current Block or Function
  Fn fn_{};
  FunctionObserver observer_ = nullptr;
  void *observer_ctx_ = nullptr;
};

} // namespace grenton::static_script

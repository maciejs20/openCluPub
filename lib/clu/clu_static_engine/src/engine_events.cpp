// Event queue and actions of the static engine (static_engine.h): the CLU's event queue (lua_cmd_system_event) with
// the ONINIT_CFM entry, the body of an event read from its four slots (static_program.h, operator 2026-10-19), the
// actions in order with their arguments read left to right first (Lua evaluates them before the call), a value of
// another CLU as an argument and a remote call as a statement waiting for the reply like the parked coroutine of the
// Lua engine (session life, OnNoResponse, "error"; decision of 2026-10-19: no deviation), arithmetic expressions of
// arguments evaluated in Lua order (P-47, also around a value of another CLU), the load list run like
// om.lua's top level (outside a coroutine a remote call is sent and returns nil, F-33), OnInit when due and the
// 100 ms timer steps caught up from their grid.

#include "static_engine.h"

#include <cstring>

#include "io8.h"
#include "lua_args.h"
#include "timer_step.h"

namespace grenton::static_engine
{
namespace
{

namespace clu = grenton::runtime::clu_object;
namespace remote = grenton::runtime::remote_call;

// Arguments of an action that are references resolved when it runs.
bool is_reference(ss::ArgKind kind)
{
  return kind == ss::ArgKind::Get || kind == ss::ArgKind::Var || kind == ss::ArgKind::Remote ||
         kind == ss::ArgKind::Expr || kind == ss::ArgKind::Global;
}

// A remote call that waits for its reply (execute method 0).
bool waits(const ss::Value &v)
{
  return v.kind == ss::ArgKind::Remote && v.feature == remote::kExecuteMethod;
}

} // namespace

// Appends an event (or the ONINIT_CFM entry); a full queue drops it and counts it.  An event of an object the project
// binds no body to is not queued: dispatch() would run nothing for it (the static engine has no internal observers),
// so it only took a place a bound event needs and was counted as dropped in a burst of module reports (Z-728).
void Engine::queue(int slot, int event, bool unblock)
{
  if (!unblock && slot >= 0 &&
      (event < 0 || event >= ss::kEventVectors ||
       ss::slot_ref(p_, static_cast<std::uint16_t>(slot), static_cast<std::uint8_t>(event), 0) == ss::kNone))
  {
    return;
  }
  if (queue_ == nullptr || queue_count_ >= sizes_.queue || slot < 0)
  {
    counters_.events_dropped += 1;
    return;
  }
  Queued &q = queue_[(queue_head_ + queue_count_) % sizes_.queue];
  q.slot = static_cast<std::uint16_t>(slot);
  q.event = static_cast<std::uint8_t>(event);
  q.unblock = unblock;
  queue_count_ = static_cast<std::uint16_t>(queue_count_ + 1);
  queue_peak_ = queue_count_ > queue_peak_ ? queue_count_ : queue_peak_;
}

// The gate fires OnInit once, so its entries wait here until the queue has room: a full queue at that moment would
// otherwise drop OnInit or ONINIT_CFM and the timers would never start.
void Engine::queue_init_entries()
{
  const auto room = [this]() { return queue_ != nullptr && queue_count_ < sizes_.queue; };
  for (; init_pending_ && slots_ != nullptr && init_next_ < p_.objects; ++init_next_)
  {
    if (slots_[init_next_].kind != Kind::Clu)
    {
      continue;
    }
    if (!room())
    {
      return;
    }
    queue(init_next_, clu::kOnInitEvent, false);
  }
  init_pending_ = false;
  if (unblock_pending_ && room())
  {
    queue(0, 0, true);
    unblock_pending_ = false;
  }
}

// Runs the queued events in order, also the ones they raise, up to the per-pass bound (the rest waits for the next
// pass, so a chain of events that raise each other never holds the task).
void Engine::run_events()
{
  while (queue_count_ > 0 && events_this_pass_ < sizes_.events_per_pass)
  {
    const Queued q = queue_[queue_head_];
    queue_head_ = static_cast<std::uint16_t>((queue_head_ + 1) % sizes_.queue);
    queue_count_ = static_cast<std::uint16_t>(queue_count_ - 1);
    events_this_pass_ = static_cast<std::uint16_t>(events_this_pass_ + 1);
    dispatch(q);
  }
}

// One event: the ONINIT_CFM entry unblocks the timers; any other runs the body of (object, event).  A body that may
// wait for a remote reply needs a waiting place, like the coroutine every Lua handler takes: without one the body is
// dropped and counted.
void Engine::dispatch(const Queued &q)
{
  if (q.unblock)
  {
    ready_ = true;
    return;
  }
  if (q.event >= ss::kEventVectors || ss::slot_ref(p_, q.slot, q.event, 0) == ss::kNone)
  {
    return;
  }
  if (needs_wait(q.slot, q.event) && free_wait() == nullptr)
  {
    counters_.events_dropped += 1;
    return;
  }
  BodyRun run;
  run.object = q.slot;
  run.event = q.event;
  run_body(run);
}

// The actions of a body from `run.pos` on; a failed action (a Lua error in the CLU) ends the body, a remote reply
// parks it.
void Engine::run_body(BodyRun run)
{
  for (;;)
  {
    const ss::BodyPos at = run.pos;
    ss::Action a;
    if (!ss::next_action(p_, run.object, run.event, run.pos, a))
    {
      return;
    }
    const std::uint16_t record = at.offset != ss::kNone ? at.offset : ss::slot_ref(p_, run.object, run.event, at.slot);
    ss::Value values[ss::kMaxArgs];
    const Step step = run_action(a, record, values, 0, run);
    if (step == Step::Error)
    {
      counters_.action_errors += 1;
      return;
    }
    if (step == Step::Parked)
    {
      return;
    }
  }
}

// The load list: om.lua's top-level statements in file order (the start values of the user variables, the Storage
// registrations), outside a coroutine.  A failed statement is counted; the CLU's require would stop there with a
// Lua error, which OM's statements never raise.
void Engine::run_load_list()
{
  for (std::uint16_t i = 0; i < p_.loads && i < p_.t.load_cap; ++i)
  {
    ss::Action a;
    bool more = false;
    std::uint16_t next = 0;
    if (!ss::decode_action(p_, p_.t.load[i], a, more, next))
    {
      continue;
    }
    BodyRun run;
    run.coroutine = false;
    ss::Value values[ss::kMaxArgs];
    if (run_action(a, p_.t.load[i], values, 0, run) == Step::Error)
    {
      counters_.action_errors += 1;
    }
  }
}

// One action: its arguments from `from` on (values[0 .. from) are resolved already), then the call.
Engine::Step Engine::run_action(const ss::Action &a, std::uint16_t record, ss::Value *values, std::uint8_t from,
                                BodyRun &run)
{
  if (a.kind == ss::ActionKind::RemoteExecute)
  {
    ss::Value ignored;
    return start_remote(a.target, a.index, a.args[0].text, record, kStatementWait, values, run, ignored);
  }
  const Step resolved = resolve_args(a, record, values, from, run);
  return resolved == Step::Done ? call_action(a, record, values, run) : resolved;
}

// The call of an action with its resolved arguments; the results are not used by the static grammar.
Engine::Step Engine::call_action(const ss::Action &a, std::uint16_t, const ss::Value *values, BodyRun &)
{
  ss::Value result;
  bool ok = true;
  switch (a.kind)
  {
  case ss::ActionKind::Set:
    ok = call_set(a.target, a.index, a.argc > 0 ? values[0] : ss::Value{}, result);
    break;
  case ss::ActionKind::SetVar:
    ok = set_var(a.target, values[0]);
    break;
  case ss::ActionKind::SetGlobal:
    ok = set_global(values[0].text, values[1]);
    break;
  case ss::ActionKind::Assign:
    assign_var(a.target, values[0]);
    break;
  default:
    ok = call_execute(a.target, a.index, values, a.argc, result);
    break;
  }
  return ok ? Step::Done : Step::Error;
}

// The arguments from `from` on, left to right: a literal as it is, `OBJ:get(f)` and a user variable read now, a value
// of another CLU through its remote call (which may park the body with the values read so far), an expression by
// run_expr().
Engine::Step Engine::resolve_args(const ss::Action &a, std::uint16_t record, ss::Value *values, std::uint8_t from,
                                  BodyRun &run)
{
  for (std::uint8_t i = from; i < a.argc && i < ss::kMaxArgs; ++i)
  {
    const ss::Value &arg = a.args[i];
    values[i] = arg;
    if (!is_reference(arg.kind))
    {
      continue;
    }
    if (arg.kind == ss::ArgKind::Get && !call_get(arg.object, arg.feature, values[i]))
    {
      return Step::Error;
    }
    if (arg.kind == ss::ArgKind::Var && !var_value(arg.object, values[i]))
    {
      return Step::Error;
    }
    if (arg.kind == ss::ArgKind::Global)
    {
      global_value(arg.text, values[i]);
    }
    if (arg.kind == ss::ArgKind::Remote)
    {
      const Step step = start_remote(arg.object, arg.feature, arg.text, record, i, values, run, values[i]);
      if (step != Step::Done)
      {
        return step;
      }
    }
    if (arg.kind == ss::ArgKind::Expr)
    {
      ExprRun e;
      e.at = arg.object;
      e.left = arg.feature;
      const Step step = run_expr(record, values, i, run, e);
      if (step != Step::Done)
      {
        return step;
      }
    }
  }
  return Step::Done;
}

// The items of expression argument `arg` from `e` on, in Lua order (P-47): each operand read like an argument (a
// failing get, a missing variable: a Lua error) and pushed, each operator applied (a non-number operand: the Lua
// error "attempt to perform arithmetic"); a value of another CLU may park the body with the stack so far.  The
// result goes to values[arg].
Engine::Step Engine::run_expr(std::uint16_t record, ss::Value *values, std::uint8_t arg, BodyRun &run, ExprRun &e)
{
  while (e.left > 0)
  {
    ss::Value item;
    if (!ss::expr_item(p_, e.at, item))
    {
      return Step::Error;
    }
    e.left = static_cast<std::uint8_t>(e.left - 1);
    if (item.kind == ss::ArgKind::Op)
    {
      if (!e.stack.apply(static_cast<ss::ExprOp>(item.feature)))
      {
        return Step::Error;
      }
      continue;
    }
    ss::Value v = item;
    bool ok = true;
    if (item.kind == ss::ArgKind::Get)
    {
      ok = call_get(item.object, item.feature, v);
    }
    else if (item.kind == ss::ArgKind::Var)
    {
      ok = var_value(item.object, v);
    }
    else if (item.kind == ss::ArgKind::Global)
    {
      global_value(item.text, v);
    }
    else if (item.kind == ss::ArgKind::Remote)
    {
      const Step step = start_remote(item.object, item.feature, item.text, record, arg, values, run, v, &e);
      if (step != Step::Done)
      {
        return step;
      }
    }
    if (!ok || !e.stack.push(v))
    {
      return Step::Error;
    }
  }
  values[arg] = e.stack.result();
  return Step::Done;
}

// RemoteClu execute(m, "<text>") (clu_objects remote.cpp): another method answers nil; a new session, the req: sent by
// the platform; not sent → "error" at once and the body goes on; outside a coroutine (the load list) the call is sent
// and answers nil (F-33); sent in a body → it waits for the resp: of that session or its session life (410 ms for a
// read, else 10 ms, remote_call::session_ms), then OnNoResponse and "error".  `now` gets the value when no wait.
Engine::Step Engine::start_remote(std::uint16_t remote, std::uint8_t method, std::string_view body,
                                  std::uint16_t record, std::uint8_t arg, const ss::Value *values, BodyRun &run,
                                  ss::Value &now, const ExprRun *expr)
{
  now = nil_value();
  if (method != remote::kExecuteMethod)
  {
    return Step::Done;
  }
  const Slot *target = slot(remote);
  const std::uint32_t session = sessions_.issue();
  if (target == nullptr || !pf_.send_remote(pf_.ctx, target->sn, session, body.data()))
  {
    note_remote_failed();
    now = text_value(remote::kErrorText);
    return Step::Done;
  }
  Wait *w = run.coroutine ? free_wait() : nullptr;
  if (w == nullptr)
  {
    return Step::Done; // outside a coroutine; in a body dispatch() checked the place before it started
  }
  park(*w, run, record, arg, values, expr);
  w->remote = remote;
  w->session = session;
  w->deadline = pf_.now_ms(pf_.ctx) + remote::session_ms(body.data());
  return Step::Parked;
}

// Fills the wait of a parked body: its position, the action and the values read before the remote argument; for a
// call inside an expression also where the expression goes on and its operand stack (numbers only, no text).
void Engine::park(Wait &w, const BodyRun &run, std::uint16_t record, std::uint8_t arg, const ss::Value *values,
                  const ExprRun *expr)
{
  char *text = w.text;
  const std::uint16_t cap = w.text_cap;
  const bool heap = w.text_heap;
  w = Wait{};
  w.text = text;
  w.text_cap = cap;
  w.text_heap = heap;
  // The values may view this wait's own text (a body that parks again on resume): a block it grows out of stays
  // until every value is held.
  KeptText keep;
  w.used = true;
  w.object = run.object;
  w.event = run.event;
  w.pos = run.pos;
  w.action = record;
  w.arg = arg;
  for (std::uint8_t i = 0; arg != kStatementWait && i < arg && i < ss::kMaxArgs; ++i)
  {
    hold(w, w.held[i], values[i], &keep);
  }
  release_kept(keep);
  if (expr == nullptr)
  {
    return;
  }
  w.in_expr = true;
  w.expr_at = expr->at;
  w.expr_left = expr->left;
  w.expr_depth = expr->stack.depth;
  for (std::uint8_t k = 0; k < expr->stack.depth && k < ss::kExprDepthMax; ++k)
  {
    hold(w, w.held[ss::kMaxArgs + k], expr->stack.v[k]);
  }
}

// Keeps one value in a wait; a string goes into the wait's text, which grows for it like a variable's (P-45), or is
// cut (and counted) when it still does not fit.
void Engine::hold(Wait &w, Held &h, const ss::Value &v, KeptText *keep)
{
  h = Held{};
  h.kind = v.kind;
  h.bits = v.integer;
  if (v.kind == ss::ArgKind::Float)
  {
    std::memcpy(&h.bits, &v.number, sizeof v.number);
  }
  if (v.kind != ss::ArgKind::String)
  {
    return;
  }
  if (w.text_used + v.text.size() > w.text_cap)
  {
    grow_wait_text(w, w.text_used + v.text.size(), keep);
  }
  const std::size_t room = w.text_cap > w.text_used ? w.text_cap - w.text_used : 0u;
  const std::size_t n = v.text.size() < room ? v.text.size() : room;
  counters_.text_cut += n < v.text.size() ? 1u : 0u;
  if (n > 0)
  {
    std::memmove(w.text + w.text_used, v.text.data(), n);
  }
  h.off = w.text_used;
  h.len = static_cast<std::uint16_t>(n);
  w.text_used = static_cast<std::uint16_t>(w.text_used + n);
}

// The wait's text grown to hold `need` bytes (operator 2026-10-19, P-45: the text step, at most static_text_max) in
// a block of the platform, its used bytes copied; nothing without memory or at the bound (the caller cuts).  The old
// block is freed, or handed to `keep` when a value being held may still view it.
void Engine::grow_wait_text(Wait &w, std::size_t need, KeptText *keep)
{
  const std::uint16_t cap = ss::text_buffer_bytes(need, sizes_.text_step, sizes_.text_max);
  if (cap <= w.text_cap)
  {
    return;
  }
  auto *block = static_cast<char *>(pf_.allocate(pf_.ctx, cap, "static wait text"));
  if (block == nullptr)
  {
    return;
  }
  if (w.text_used > 0)
  {
    std::memcpy(block, w.text, w.text_used);
  }
  if (w.text_heap && keep != nullptr && keep->block == nullptr)
  {
    keep->block = w.text;
    keep->cap = w.text_cap;
  }
  else if (w.text_heap)
  {
    pf_.release(pf_.ctx, w.text);
    text_bytes_ -= w.text_cap;
  }
  w.text = block;
  w.text_cap = cap;
  w.text_heap = true;
  text_bytes_ += cap;
}

// Frees a block a park kept.
void Engine::release_kept(KeptText &keep)
{
  if (keep.block != nullptr)
  {
    pf_.release(pf_.ctx, keep.block);
    text_bytes_ -= keep.cap;
    keep = KeptText{};
  }
}

// A held value as a Value (a String views the wait's text).
ss::Value Engine::held_value(const Wait &w, const Held &h) const
{
  ss::Value v;
  v.kind = h.kind;
  if (h.kind == ss::ArgKind::Float)
  {
    std::memcpy(&v.number, &h.bits, sizeof v.number);
  }
  else
  {
    v.integer = h.bits;
  }
  if (h.kind == ss::ArgKind::String)
  {
    v.text = std::string_view(w.text + h.off, h.len);
  }
  return v;
}

// A finished wait: the action goes on with the reply (held in the argument slot, or pushed on the stack of the
// expression it is an operand of, which then goes on) and the later arguments, then the rest of the body.  The place
// is free again before the action goes on (a later remote argument of the same body may take it; park() then moves
// the held strings to the front of the same text, never over one it still has to move).
void Engine::resume(Wait &w)
{
  BodyRun run;
  run.object = w.object;
  run.event = w.event;
  run.pos = w.pos;
  const std::uint16_t record = w.action;
  const std::uint8_t arg = w.arg;
  w.used = false;
  ss::Action a;
  bool more = false;
  std::uint16_t next = 0;
  Step step = Step::Done;
  if (arg != kStatementWait && ss::decode_action(p_, record, a, more, next))
  {
    ss::Value values[ss::kMaxArgs];
    for (std::uint8_t i = 0; i <= arg && i < ss::kMaxArgs; ++i)
    {
      values[i] = held_value(w, w.held[i]);
    }
    if (w.in_expr)
    {
      step = resume_expr(w, record, values, run);
    }
    if (step == Step::Done)
    {
      step = resolve_args(a, record, values, static_cast<std::uint8_t>(arg + 1), run);
    }
    if (step == Step::Done)
    {
      step = call_action(a, record, values, run);
    }
  }
  if (step == Step::Error)
  {
    counters_.action_errors += 1;
    return;
  }
  if (step == Step::Done)
  {
    run_body(run);
  }
}

// The expression a wait was parked in: its stack back from the held values, the reply pushed, the rest of its items.
Engine::Step Engine::resume_expr(const Wait &w, std::uint16_t record, ss::Value *values, BodyRun &run)
{
  ExprRun e;
  e.at = w.expr_at;
  e.left = w.expr_left;
  for (std::uint8_t k = 0; k < w.expr_depth && k < ss::kExprDepthMax; ++k)
  {
    e.stack.v[k] = held_value(w, w.held[ss::kMaxArgs + k]);
  }
  e.stack.depth = w.expr_depth;
  if (!e.stack.push(values[w.arg]))
  {
    return Step::Error;
  }
  return run_expr(record, values, w.arg, run, e);
}

// True when the body of (object, event) has a remote call (it may wait).
bool Engine::needs_wait(std::uint16_t object, std::uint8_t event) const
{
  ss::BodyPos pos;
  ss::Action a;
  while (ss::next_action(p_, object, event, pos, a))
  {
    if (a.kind == ss::ActionKind::RemoteExecute && a.index == remote::kExecuteMethod)
    {
      return true;
    }
    for (std::uint8_t i = 0; i < a.argc && i < ss::kMaxArgs; ++i)
    {
      if (waits(a.args[i]) || (a.args[i].kind == ss::ArgKind::Expr && expr_waits(a.args[i])))
      {
        return true;
      }
    }
  }
  return false;
}

// `_G[name]` of a global om.lua does not declare (P-46): the value a setVar gave it, else nil.
void Engine::global_value(std::string_view name, ss::Value &out) const
{
  const std::uint16_t var = find_global(name);
  if (var == ss::kNone || !var_value(var, out))
  {
    out = nil_value();
  }
}

// True when expression `v` has a value of another CLU among its items.
bool Engine::expr_waits(const ss::Value &v) const
{
  std::uint16_t at = v.object;
  for (std::uint8_t k = 0; k < v.feature; ++k)
  {
    ss::Value item;
    if (!ss::expr_item(p_, at, item))
    {
      return false;
    }
    if (waits(item))
    {
      return true;
    }
  }
  return false;
}

// A free waiting place, or nullptr.
Engine::Wait *Engine::free_wait()
{
  for (std::uint8_t i = 0; waits_ != nullptr && i < sizes_.waits; ++i)
  {
    if (!waits_[i].used)
    {
      return &waits_[i];
    }
  }
  return nullptr;
}

// A remote call that was not sent or not answered (the dashboard counter and the platform's note).
void Engine::note_remote_failed()
{
  counters_.remote_failed += 1;
  if (pf_.remote_failed != nullptr)
  {
    pf_.remote_failed(pf_.ctx);
  }
}

// The resp: of a waiting body's session: its value (push_result of remote.cpp) into the awaited argument.  An empty
// body ends the session without a reply, as UDPs_GetSessionMessage_unsafe marks it dead and returns length 0
// (dump 362020-362078, 5.15.24 N:112398-112450): the next step_waits raises OnNoResponse and gives "error"
// (l_remote_clu_call_cont dump 276119-276145).
void Engine::deliver_remote(std::uint32_t session, std::string_view reply)
{
  for (std::uint8_t i = 0; waits_ != nullptr && i < sizes_.waits; ++i)
  {
    Wait &w = waits_[i];
    if (!w.used || w.replied || w.dead || w.session != session)
    {
      continue;
    }
    if (reply.empty())
    {
      w.dead = true;
      continue;
    }
    w.replied = true;
    if (w.arg != kStatementWait && w.arg < ss::kMaxArgs)
    {
      hold(w, w.held[w.arg], reply_value(reply));
    }
  }
}

// Bodies whose reply came go on; bodies whose session life ran out or ended with an empty body raise OnNoResponse on
// their RemoteClu object (and count as failed) and go on with the result "error" (remote_cont).
void Engine::step_waits(std::uint32_t now_ms)
{
  for (std::uint8_t i = 0; waits_ != nullptr && i < sizes_.waits; ++i)
  {
    Wait &w = waits_[i];
    if (!w.used || (!w.replied && !w.dead && static_cast<std::int32_t>(now_ms - w.deadline) < 0))
    {
      continue;
    }
    if (!w.replied)
    {
      note_remote_failed();
      queue(w.remote, remote::kOnNoResponse, false);
      if (w.arg != kStatementWait && w.arg < ss::kMaxArgs)
      {
        hold(w, w.held[w.arg], text_value(remote::kErrorText));
      }
    }
    resume(w);
  }
}

// Every missed 100 ms step on the grid from the OnInit stamp: the CLU timer, then the module logic tick, then the
// events they raised (the tick order of the Lua engine's registered ticks: CLU, IO_MODULE_DIN_8).
void Engine::timer_steps(std::uint32_t now_ms, std::uint32_t &steps)
{
  if (static_cast<std::int32_t>(now_ms - tick_at_) < 0)
  {
    return;
  }
  while (now_ms - tick_at_ >= grenton::runtime::kLuaTimerStepMs)
  {
    if (pf_.feed != nullptr)
    {
      pf_.feed(pf_.ctx);
    }
    tick_at_ += grenton::runtime::kLuaTimerStepMs;
    clu_tick(now_ms);
    module_logic::io8::tick(*this);
    run_events();
    steps += 1;
  }
}

// The pass of Vm::advance and poll_jobs: queued events, OnInit when due (with ONINIT_CFM after it), the timer steps
// once the timers run, then the waiting bodies.
std::uint32_t Engine::step(std::uint32_t now_ms)
{
  std::uint32_t steps = 0;
  events_this_pass_ = 0;
  if (!loaded_)
  {
    return 0;
  }
  run_events();
  if (!emergency_ && gate_.take_due(now_ms))
  {
    // The timer grid starts at the start stamp (no object armed it with the host clock).
    tick_at_ = gate_.armed_ms();
    init_pending_ = true;
    init_next_ = 0;
    unblock_pending_ = true;
  }
  queue_init_entries();
  run_events();
  if (ready_ && !emergency_)
  {
    timer_steps(now_ms, steps);
  }
  step_waits(now_ms);
  run_events();
  return steps;
}

// Once per load, after its first pass.
bool Engine::take_supply_report()
{
  const bool due = supply_pending_ && loaded_ && !emergency_;
  supply_pending_ = false;
  return due;
}

} // namespace grenton::static_engine

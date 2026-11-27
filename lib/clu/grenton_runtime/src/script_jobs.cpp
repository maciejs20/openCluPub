// Coroutine jobs of the Lua VM (pure logic, no hardware): the pool of coroutines for req: bodies,
// object events and the main job (main.lua or the emergency script, standing in for the CLU main thread, D-04),
// their parking (SYSTEM.Wait, SYSTEM.Loop, remote execute), resumption from the task loop, the queue of finished
// req: answers, and the bridge functions of remote calls to another CLU (F-31, F-33, F-40, F-47). Only from the task
// that owns the Vm.

#include "req_eval.h"

#include "class_catalog.h"
#include "clu_env.h"
#include "message_fit.h"

#include "readable_result.h"
#include "vm_internal.h"

#include <cstdio>
#include <cstring>
#include <ctime>
#include <new>
#include <span>
#include <type_traits>

#include "ms_clock.h"

namespace grenton::runtime
{
namespace
{

// Copies `text` into the reply diagnostic, truncated to the buffer.
void set_diag(ReqReply &reply, const char *text)
{
  std::snprintf(reply.diag, sizeof reply.diag, "%s", text);
}

// alloc_job() result when the Lua heap had no room for the coroutine (-1: no free job).
constexpr int kJobNoMemory = -2;

// Coroutine made by new_job_thread() and its registry reference (LUA_NOREF until anchored).
struct NewThread
{
  lua_State *co = nullptr;
  int ref = LUA_NOREF;
};

// Start of an event handler prepared by push_event_start(): the coroutine, the handler reference, the sender's Lua
// block (nullptr = nil) and the event argument; `nargs` is set to the number of pushed arguments.
struct EventStart
{
  lua_State *co = nullptr;
  int fn_ref = LUA_NOREF;
  bool has_sender = false;
  void *sender = nullptr;
  EventArgs args;
  int nargs = 0;
};

// Creates a coroutine and anchors it in the registry.  Runs under lua_pcall (protected_call): out of memory raises a
// Lua error there instead of the abort() of an unprotected one (Z-543).  Argument 1: the NewThread.
int new_job_thread(lua_State *state)
{
  auto *out = static_cast<NewThread *>(lua_touserdata(state, 1));
  out->co = lua_newthread(state);
  out->ref = luaL_ref(state, LUA_REGISTRYINDEX);
  return 0;
}

// Pushes the handler, the sender and the event_args table (F-72, overview.md 13.4; the CLU stores the value at key 1,
// push_event_args, US:13453) on the coroutine.  Runs under lua_pcall (protected_call): an allocation error on the
// coroutine, which has no handler of its own, is re-thrown to the protected call of the main state.  Argument 1: the
// EventStart.
int push_event_start(lua_State *state)
{
  auto *e = static_cast<EventStart *>(lua_touserdata(state, 1));
  lua_State *co = e->co;
  lua_rawgeti(co, LUA_REGISTRYINDEX, e->fn_ref);
  e->nargs = 0;
  if (!e->has_sender)
  {
    return 0;
  }
  if (e->sender != nullptr)
  {
    lua_pushlightuserdata(co, e->sender);
  }
  else
  {
    lua_pushnil(co);
  }
  e->nargs = 1;
  if (e->args.kind != EventArgsKind::None)
  {
    lua_newtable(co);
    if (e->args.kind == EventArgsKind::Int)
    {
      lua_pushinteger(co, static_cast<lua_Integer>(e->args.int_val));
    }
    else
    {
      lua_pushnumber(co, static_cast<lua_Number>(e->args.float_val));
    }
    lua_rawseti(co, -2, 1);
    e->nargs = 2;
  }
  return 0;
}

// Prepares the start of an event handler on `co` under a protected call on `state` (push_event_start); returns the
// number of arguments pushed, -1 when the Lua heap had no room.  Not inlined: the EventStart frame is gone before the
// handler is resumed, so it does not add to the deepest Lua path of the grenton task.
[[gnu::noinline]] int prepare_event_start(lua_State *state, lua_State *co, int fn_ref, bool has_sender, void *sender,
                                          const EventArgs &args)
{
  EventStart start;
  start.co = co;
  start.fn_ref = fn_ref;
  start.has_sender = has_sender;
  start.sender = sender;
  start.args = args;
  return protected_call(state, &push_event_start, &start) ? start.nargs : -1;
}

} // namespace

// Runs `fn(ctx)` under lua_pcall (see vm_internal.h); the error text is copied before the error object is popped.
bool protected_call(lua_State *state, lua_CFunction fn, void *ctx, int nresults, char *err, std::size_t err_cap)
{
  if (lua_checkstack(state, 2) == 0)
  {
    if (err != nullptr && err_cap > 0)
    {
      std::snprintf(err, err_cap, "%s", "stack overflow");
    }
    return false;
  }
  lua_pushcfunction(state, fn);
  lua_pushlightuserdata(state, ctx);
  if (lua_pcall(state, 1, nresults, 0) != LUA_OK)
  {
    if (err != nullptr && err_cap > 0)
    {
      const char *text = lua_tostring(state, -1);
      fit_message(err, err_cap, text != nullptr ? text : "?");
    }
    lua_pop(state, 1);
    return false;
  }
  return true;
}

// Pool of coroutine jobs (CFG_L_SYSTEM_MAX_COROUTINES) and the queue of finished req: answers.
struct JobPool
{
  // One coroutine: a req: body, an event handler or the main job.
  struct Job
  {
    bool used = false;
    bool yielded = false;
    bool is_req = false;
    bool is_main = false;
    bool has_reply = false;
    lua_State *co = nullptr;
    int ref = -2;
    std::uint8_t park = 0;
    std::uint32_t ready_at = 0;
    std::uint32_t session = 0;
    std::uint32_t req_job = 0; // id of a req: job (ReqReply::job), 0 for other jobs
    std::uint32_t remote_session = 0;
    int slot = -1;
    // Sender slot of the object event this handler job runs, -1 for req:, main and internal jobs.
    std::int16_t sender = -1;
    char *reply = nullptr;
    std::size_t reply_size = 0;
  };

  // A finished req: answer waiting for take_req.
  struct Done
  {
    bool used = false;
    std::uint32_t session = 0;
    std::uint32_t job = 0; // id of the req: job this answer belongs to
    ReqKind kind = ReqKind::RuntimeError;
    char diag[48] = {};
    char detail[160] = {};
    char text[kReqResultCap] = {};
  };

  // P-15: CFG_L_SYSTEM_MAX_COROUTINES, the upper bound of the board limit (Vm::set_max_coroutines).
  static constexpr int kMax = 256;
  // Most finished req: answers waiting at once (Vm::set_req_answer_slots).
  static constexpr int kMaxAnswers = 4;
  // `count` jobs (the board limit), allocated with the pool.
  Job *jobs = nullptr;
  int count = 0;
  // The jobs of the pool as a range.
  std::span<Job> all() const
  {
    return {jobs, static_cast<std::size_t>(count)};
  }
  // `done_count` finished req: answers (the board limit), allocated with the pool.
  Done *done = nullptr;
  int done_count = 0;
  // The answer entries as a range.
  std::span<Done> answers() const
  {
    return {done, static_cast<std::size_t>(done_count)};
  }
  // Index of the main job, -1 without one.
  int main_index = -1;
};
// The pool and its jobs are runtime blocks released without destructors (release_jobs()).
static_assert(std::is_trivially_destructible_v<JobPool> && std::is_trivially_destructible_v<JobPool::Job> &&
                  std::is_trivially_destructible_v<JobPool::Done>,
              "job pool blocks are freed without destructors");

namespace
{

// Frees the remote reply held by `job` (Lua allocator) and clears its reply fields.
void drop_reply(lua_State *state, JobPool::Job &job)
{
  if (job.reply != nullptr)
  {
    void *ud = nullptr;
    const lua_Alloc alloc = lua_getallocf(state, &ud);
    if (alloc != nullptr)
    {
      alloc(ud, job.reply, job.reply_size, 0);
    }
    job.reply = nullptr;
    job.reply_size = 0;
    job.has_reply = false;
  }
}

} // namespace

// Allocates the job pool once the Lua state exists; stays nullptr without memory.
void Vm::ensure_jobs()
{
  if (jobs_ != nullptr || state_ == nullptr)
  {
    return;
  }
  // Both blocks from the runtime allocator (Z-515: within the host's memory reserve).
  void *pool_mem = allocate_runtime_block(sizeof(JobPool), "job pool");
  if (pool_mem == nullptr)
  {
    return;
  }
  JobPool *pool = new (pool_mem) JobPool();
  const std::size_t n = static_cast<std::size_t>(max_jobs_);
  void *jobs_mem = allocate_runtime_block(n * sizeof(JobPool::Job), "jobs");
  if (jobs_mem == nullptr)
  {
    release_runtime_block(pool);
    return;
  }
  pool->jobs = static_cast<JobPool::Job *>(jobs_mem);
  for (std::size_t i = 0; i < n; ++i)
  {
    new (&pool->jobs[i]) JobPool::Job();
  }
  const std::size_t answers = static_cast<std::size_t>(answer_slots_);
  void *done_mem = allocate_runtime_block(answers * sizeof(JobPool::Done), "req answers");
  if (done_mem == nullptr)
  {
    release_runtime_block(pool->jobs);
    release_runtime_block(pool);
    return;
  }
  pool->done = static_cast<JobPool::Done *>(done_mem);
  for (std::size_t i = 0; i < answers; ++i)
  {
    new (&pool->done[i]) JobPool::Done();
  }
  pool->done_count = answer_slots_;
  pool->count = max_jobs_;
  jobs_ = pool;
}

// Sets the coroutine limit (board number, clamped to 1..CFG_L_SYSTEM_MAX_COROUTINES 256); a pool already made keeps
// its size until the next start.
void Vm::set_max_coroutines(int count)
{
  max_jobs_ = count < 1 ? 1 : (count > JobPool::kMax ? JobPool::kMax : count);
}

// Sets the req: answer queue (board number, clamped to 1..4); a pool already made keeps its size until the next start.
void Vm::set_req_answer_slots(int count)
{
  answer_slots_ = count < 1 ? 1 : (count > JobPool::kMaxAnswers ? JobPool::kMaxAnswers : count);
}

// Unreferences every coroutine, frees held replies and deletes the pool (pending req: are dropped).
void Vm::release_jobs()
{
  if (jobs_ == nullptr)
  {
    return;
  }
  if (state_ != nullptr)
  {
    for (int i = 0; i < jobs_->count; ++i)
    {
      JobPool::Job &job = jobs_->jobs[i];
      if (job.used && job.ref >= 0)
      {
        luaL_unref(state_, LUA_REGISTRYINDEX, job.ref);
      }
      if (job.used)
      {
        drop_reply(state_, job);
      }
    }
  }
  release_runtime_block(jobs_->done);
  release_runtime_block(jobs_->jobs);
  release_runtime_block(jobs_);
  jobs_ = nullptr;
  main_co_ = nullptr;
}

// Takes a free job with a new coroutine anchored in the registry, made under a protected call; -1 when none is free
// (or no job pool), kJobNoMemory when the Lua heap had no room for the coroutine (counted, events_no_memory()).
int Vm::alloc_job()
{
  ensure_jobs();
  if (jobs_ == nullptr || state_ == nullptr)
  {
    return -1;
  }
  for (int i = 0; i < jobs_->count; ++i)
  {
    JobPool::Job &job = jobs_->jobs[i];
    if (job.used)
    {
      continue;
    }
    NewThread made;
    if (!protected_call(state_, &new_job_thread, &made) || made.co == nullptr || made.ref == LUA_NOREF)
    {
      if (made.ref != LUA_NOREF)
      {
        luaL_unref(state_, LUA_REGISTRYINDEX, made.ref);
      }
      return kJobNoMemory;
    }
    job = {};
    job.used = true;
    job.co = made.co;
    job.ref = made.ref;
    job.slot = -1;
    const int used = jobs_used();
    if (used > jobs_peak_)
    {
      jobs_peak_ = used;
    }
    return i;
  }
  return -1;
}

// Returns job `index` to the pool: reply freed, coroutine unreferenced, main marker cleared.
void Vm::free_job(int index)
{
  if (jobs_ == nullptr || index < 0 || index >= jobs_->count)
  {
    return;
  }
  JobPool::Job &job = jobs_->jobs[index];
  if (state_ != nullptr)
  {
    drop_reply(state_, job);
  }
  if (job.ref >= 0 && state_ != nullptr)
  {
    luaL_unref(state_, LUA_REGISTRYINDEX, job.ref);
  }
  if (jobs_->main_index == index)
  {
    jobs_->main_index = -1;
    main_co_ = nullptr;
  }
  job = {};
  job.ref = -2;
  job.slot = -1;
}

// Records why the running coroutine yields (1 loop, 2 wait until ready_at, 3 remote reply of session/slot).
void Vm::note_yield(std::uint8_t kind, std::uint32_t ready_at, std::uint32_t session, int slot)
{
  park_kind_ = kind;
  park_ready_ = ready_at;
  park_session_ = session;
  park_slot_ = slot;
}

// Turns the end of a req: coroutine into the answer text (ReadableResult of the last result, F-31/F-32)
// and its kind; false on a runtime error or when the text does not fit `out`.
bool Vm::collect_chunk(lua_State *co, int status, char *out, std::size_t cap, ReqReply &reply)
{
  if (status != LUA_OK)
  {
    reply.kind = ReqKind::RuntimeError;
    if (const char *msg = lua_tostring(co, -1))
    {
      fit_message(reply.detail, sizeof reply.detail, msg);
    }
    set_diag(reply, timed_out_ ? "przekroczony czas skryptu" : "błąd wykonania req:");
    return false;
  }
  const int results = lua_gettop(co);
  if (results == 0)
  {
    if (out != nullptr && cap > 0)
    {
      std::snprintf(out, cap, "nil");
    }
    reply.kind = ReqKind::Value;
    return true;
  }
  // Several results: the CLU formats only the last one (udp_call_complete passes the stack top to
  // luaHlp_ReadableResult, useful-asm.txt 0xc41b4-0xc41ca).
  if (out == nullptr || cap == 0 || !format_readable(co, results, out, cap))
  {
    // With an answer buffer of the CLU size, a text of 2048 B or more is answered as an empty value,
    // as on the CLU. A smaller buffer (screen reads) reports every text that does not fit as TooLong.
    if (out != nullptr && cap >= kReqResultCap && lua_type(co, results) == LUA_TSTRING &&
        std::strlen(lua_tostring(co, results)) >= kReqResultCap)
    {
      out[0] = '\0';
      reply.kind = ReqKind::Value;
      return true;
    }
    reply.kind = ReqKind::TooLong;
    set_diag(reply, "wynik req: nie mieści się");
    return false;
  }
  reply.kind = ReqKind::Value;
  return true;
}

// Stores the answer of the finished req: job `index` in the done queue (poll_jobs keeps a slot free).
void Vm::finish_req(int index, int status)
{
  if (jobs_ == nullptr || index < 0)
  {
    return;
  }
  JobPool::Job &job = jobs_->jobs[index];
  JobPool::Done *slot = nullptr;
  for (JobPool::Done &done : jobs_->answers())
  {
    if (!done.used)
    {
      slot = &done;
      break;
    }
  }
  if (slot == nullptr)
  {
    slot = &jobs_->done[0];
  }
  *slot = {};
  slot->used = true;
  slot->session = job.session;
  slot->job = job.req_job;
  ReqReply reply;
  if (status == LUA_OK)
  {
    collect_chunk(job.co, status, slot->text, sizeof slot->text, reply);
  }
  else
  {
    collect_chunk(job.co, status, nullptr, 0, reply);
  }
  slot->kind = reply.kind;
  std::snprintf(slot->diag, sizeof slot->diag, "%s", reply.diag);
  std::snprintf(slot->detail, sizeof slot->detail, "%s", reply.detail);
  req_deadline_ = 0;
  now_ms_ = nullptr;
  budget_ms_ = 0;
}

// Runs the Lua handler `ref` of an event of `sender_slot` in a new coroutine (F-47): the sender (light userdata of
// the object's Lua block, so tostring(sender) == tostring(object), F-72) and, when args.kind != None, the table
// {1 = value} as event_args are its arguments.  No free coroutine: the event is dropped and counted
// (dropped_events()); no Lua memory for the coroutine or its arguments: refused and counted (events_no_memory()).
void Vm::spawn_fn(int ref, int sender_slot, const EventArgs &args)
{
  const int index = alloc_job();
  if (index < 0)
  {
    // No free coroutine and no Lua memory are counted apart (the dashboard tells them apart, Z-543).
    if (index == kJobNoMemory)
    {
      events_no_memory_ += 1;
    }
    else
    {
      dropped_events_ += 1;
    }
    note_handler_fail(sender_slot);
    return;
  }
  JobPool::Job &job = jobs_->jobs[index];
  job.sender = static_cast<std::int16_t>(sender_slot);
  const bool has_sender = sender_slot >= 0 && sender_slot < object_count_;
  // The arguments allocate (event_args table): prepared under a protected call, refused and counted without memory.
  const int nargs =
      prepare_event_start(state_, job.co, ref, has_sender, has_sender ? stubs_[sender_slot].lua_addr : nullptr, args);
  if (nargs < 0)
  {
    free_job(index);
    events_no_memory_ += 1;
    note_handler_fail(sender_slot);
    return;
  }
  lua_sethook(job.co, &Vm::time_hook, LUA_MASKCOUNT, kHookInstructions);
  park_kind_ = 0;
  const bool armed = arm_slice();
  const int status = resume_job(job.co, sender_slot, nargs);
  if (status != LUA_OK && status != LUA_YIELD)
  {
    note_lua_error(job.co, sender_slot, LuaErrorSite::Start);
  }
  end_slice(armed, job.co, status, true);
  if (status == LUA_YIELD)
  {
    job.yielded = true;
    job.park = park_kind_ == 0 ? 2 : park_kind_;
    job.ready_at = park_ready_;
    job.remote_session = park_session_;
    job.slot = park_slot_;
    return;
  }
  if (status != LUA_OK)
  {
    note_handler_fail(sender_slot);
  }
  free_job(index);
}

// Resumes `co`; while it runs `sender` is the running handler's sender (the previous one is restored after, so a
// nested run keeps its own).
int Vm::resume_job(lua_State *co, int sender, int nargs)
{
  const int outer = running_sender_;
  running_sender_ = sender;
  const int status = lua_resume(co, state_, nargs);
  running_sender_ = outer;
  return status;
}

// Reports a failed handler of an object event of `sender_slot` to the host observer (nothing without one or
// without a sender).
void Vm::note_handler_fail(int sender_slot, HandlerFail kind)
{
  if (handler_fail_hook_ != nullptr && sender_slot >= 0 && state_ != nullptr)
  {
    handler_fail_hook_(state_, sender_slot, kind);
  }
}

// Counts the error and copies its text (a non-string error object is described by its type) into the queue entry of
// the same sender and text, else a free entry; a full queue only counts it (take_lua_errors_unqueued).
void Vm::note_lua_error(lua_State *co, int sender_slot, LuaErrorSite site)
{
  if (timed_out_ || co == nullptr)
  {
    return;
  }
  lua_errors_ += 1;
  char text[kLuaErrorTextCap];
  if (lua_type(co, -1) == LUA_TSTRING || lua_type(co, -1) == LUA_TNUMBER)
  {
    fit_message(text, sizeof text, lua_tostring(co, -1));
  }
  else
  {
    std::snprintf(text, sizeof text, "(error object is a %s value)", luaL_typename(co, -1));
  }
  const auto sender = static_cast<std::int16_t>(sender_slot);
  for (std::uint8_t i = 0; i < lua_errors_queued_; ++i)
  {
    LuaError &queued = lua_error_queue_[i];
    if (queued.sender == sender && std::strcmp(queued.text, text) == 0)
    {
      queued.count = static_cast<std::uint16_t>(queued.count < UINT16_MAX ? queued.count + 1 : UINT16_MAX);
      return;
    }
  }
  if (lua_errors_queued_ >= kLuaErrorQueue)
  {
    lua_errors_unqueued_ += 1;
    return;
  }
  LuaError &entry = lua_error_queue_[lua_errors_queued_];
  entry.sender = sender;
  entry.site = site;
  entry.count = 1;
  std::snprintf(entry.text, sizeof entry.text, "%s", text);
  lua_errors_queued_ += 1;
}

// Pops the oldest queue entry into `out` (the rest move down).
bool Vm::take_lua_error(LuaError &out)
{
  if (lua_errors_queued_ == 0)
  {
    return false;
  }
  out = lua_error_queue_[0];
  for (std::uint8_t i = 1; i < lua_errors_queued_; ++i)
  {
    lua_error_queue_[i - 1] = lua_error_queue_[i];
  }
  lua_errors_queued_ -= 1;
  return true;
}

// Returns and clears the count of errors that found the queue full.
std::uint32_t Vm::take_lua_errors_unqueued()
{
  const std::uint32_t n = lua_errors_unqueued_;
  lua_errors_unqueued_ = 0;
  return n;
}

// Disarms the req: budget armed by eval(); called after every req: run (any exit: no coroutine, compile error, yield,
// end) and on close(), so arm_slice never refuses because of a finished req:.  Script task.
void Vm::disarm_req_budget()
{
  req_deadline_ = 0;
  now_ms_ = nullptr;
  budget_ms_ = 0;
}

// Arms the per-resume deadline (clock + slice, D-10) unless an outer run (eval, load_scripts or an
// enclosing resume) already has a deadline or budget, which then stays in force unchanged. Returns
// true when this call armed it; the caller passes that to end_slice after the resume.
bool Vm::arm_slice()
{
  if (req_deadline_ != 0 || budget_ms_ != 0 || clock_ms_ == nullptr || slice_ms_ == 0)
  {
    return false;
  }
  req_deadline_ = clu_env::deadline_after(clock_ms_(), slice_ms_);
  timed_out_ = false;
  restart_pace();
  return true;
}

// Disarms the deadline armed by arm_slice (nothing when `armed` is false, so an outer deadline stays).
// With `report`, a resume of `co` that ended with an error raised by the slice limit is counted and its
// Lua error text kept for the host log and status.
void Vm::end_slice(bool armed, lua_State *co, int status, bool report)
{
  if (!armed)
  {
    return;
  }
  req_deadline_ = 0;
  if (report && timed_out_ && status != LUA_OK && status != LUA_YIELD)
  {
    slice_timeouts_ += 1;
    const char *msg = co != nullptr ? lua_tostring(co, -1) : nullptr;
    fit_message(slice_detail_, sizeof slice_detail_, msg != nullptr ? msg : "time limit");
  }
  timed_out_ = false;
}

// Resumes every parked coroutine that is due (wait elapsed, remote reply/timeout, or a SYSTEM.Loop pass); finished
// req: answers go to the done queue, the end of the main job is noted; the event queue runs after every resume.
void Vm::poll_jobs(std::uint32_t now_ms)
{
  run_events();
  if (jobs_ == nullptr)
  {
    return;
  }
  // jobs_ is re-checked on every pass: a resumed coroutine may end the start and drop the pool.
  for (int i = 0; jobs_ != nullptr && i < jobs_->count; ++i)
  {
    if (job_due(i, now_ms))
    {
      resume_parked_job(i);
    }
  }
}

// True when job `index` is a parked coroutine that may be resumed at `now_ms`: its wait (park 2) elapsed, its remote
// call (park 3) has a reply or timed out, and for a req: the done queue has room. Called with jobs_ set.
bool Vm::job_due(int index, std::uint32_t now_ms) const
{
  const JobPool::Job &job = jobs_->jobs[index];
  if (!job.used || !job.yielded || job.co == nullptr)
  {
    return false;
  }
  const bool waiting = !ms_clock::reached(now_ms, job.ready_at);
  if (job.park == 2 && waiting)
  {
    return false;
  }
  if (job.park == 3 && !job.has_reply && waiting)
  {
    return false;
  }
  // A req: that finished now would overwrite an answer not yet taken; it waits one loop instead.
  return !job.is_req || done_slot_free();
}

// Resumes due job `index` for one slice: a new yield records its park kind, an end finishes it (req: answer, main
// job end, handler failure) and frees the slot. The event queue runs afterwards in both cases.  The Lua code of the
// slice may start jobs and so move the pool, so the job's fields are copied before and the job is fetched again
// after resume_job().
void Vm::resume_parked_job(int index)
{
  lua_State *const co = jobs_->jobs[index].co;
  const int sender = jobs_->jobs[index].sender;
  const bool is_req = jobs_->jobs[index].is_req;
  const bool is_main = jobs_->jobs[index].is_main;
  park_kind_ = 0;
  const bool armed = arm_slice();
  const int status = resume_job(co, sender, 0);
  if (status == LUA_YIELD)
  {
    end_slice(armed, co, status, false);
    if (park_kind_ != 0)
    {
      JobPool::Job &job = jobs_->jobs[index];
      job.park = park_kind_;
      job.ready_at = park_ready_;
      job.remote_session = park_session_;
      job.slot = park_slot_;
    }
    run_events();
    return;
  }
  jobs_->jobs[index].yielded = false;
  if (is_req)
  {
    finish_req(index, status);
  }
  else if (status != LUA_OK && !is_main)
  {
    // Before end_slice, which clears the slice-limit flag note_lua_error reads (a timeout has its own report).
    note_lua_error(co, sender, LuaErrorSite::Resume);
  }
  // After finish_req, which picks the req: diagnostic from timed_out_; a req: timeout is reported in its
  // answer, so only other coroutines are counted here.
  end_slice(armed, co, status, !is_req);
  note_job_end(is_main, status, co);
  if (status != LUA_OK && !is_req && !is_main)
  {
    note_handler_fail(sender);
  }
  free_job(index);
  run_events();
}

// Records what the end of a coroutine means for the start: the end of the main job (it never ends on its own)
// means Lua_Execute returned - for the emergency script LuaRunEmergency returned, State 4 (PANIC, dump:445698);
// for main.lua the host restarts the start path (main_ended(), with the Lua error text in load_error()).
void Vm::note_job_end(bool is_main, int status, lua_State *co)
{
  if (!is_main)
  {
    return;
  }
  if (emergency_)
  {
    panic_ = true;
    return;
  }
  load_error_[0] = '\0';
  if (status != LUA_OK)
  {
    note_load_error(co);
  }
  main_ended_ = true;
  scripts_loaded_ = false;
}

// Takes one finished req: answer (session, text and kind); false when the done queue is empty.
bool Vm::take_req(std::uint32_t &session, char *out, std::size_t cap, ReqReply &reply)
{
  if (jobs_ == nullptr)
  {
    return false;
  }
  for (JobPool::Done &done : jobs_->answers())
  {
    if (!done.used)
    {
      continue;
    }
    session = done.session;
    reply = {};
    reply.kind = done.kind;
    reply.job = done.job;
    std::snprintf(reply.diag, sizeof reply.diag, "%s", done.diag);
    std::snprintf(reply.detail, sizeof reply.detail, "%s", done.detail);
    if (out != nullptr && cap > 0)
    {
      std::snprintf(out, cap, "%s", done.text);
    }
    done = {};
    return true;
  }
  return false;
}

// True when the done queue has a free entry.
bool Vm::done_slot_free() const
{
  if (jobs_ == nullptr)
  {
    return false;
  }
  for (const JobPool::Done &done : jobs_->answers())
  {
    if (!done.used)
    {
      return true;
    }
  }
  return false;
}

// True while the req: job `job` runs or its answer waits in the done queue.
bool Vm::req_pending(std::uint32_t job) const
{
  if (jobs_ == nullptr || job == 0)
  {
    return false;
  }
  for (const JobPool::Job &j : jobs_->all())
  {
    if (j.used && j.is_req && j.req_job == job)
    {
      return true;
    }
  }
  for (const JobPool::Done &done : jobs_->answers())
  {
    if (done.used && done.job == job)
    {
      return true;
    }
  }
  return false;
}

// Compiles and starts a req: body in a new coroutine (F-31): finished -> answer now; yielded -> Pending,
// answered later through take_req; no free coroutine -> "error".
ReqReply Vm::run_req_chunk(const char *chunk, std::size_t chunk_len, std::uint32_t session, char *out, std::size_t cap)
{
  ReqReply reply;
  const int index = alloc_job();
  if (index < 0)
  {
    reply.kind = ReqKind::Value;
    set_diag(reply, "brak korutyny");
    if (out != nullptr && cap > 0)
    {
      std::snprintf(out, cap, "error");
    }
    return reply;
  }
  JobPool::Job &job = jobs_->jobs[index];
  job.is_req = true;
  job.session = session;
  // Own id of this job (Z-874 A3-09): two req: of one session are two jobs with two answers.
  last_req_job_ = last_req_job_ + 1 == 0 ? 1 : last_req_job_ + 1;
  job.req_job = last_req_job_;
  if (luaL_loadbuffer(job.co, chunk != nullptr ? chunk : "", chunk_len, "=(req)") != LUA_OK)
  {
    reply.kind = ReqKind::CompileError;
    set_diag(reply, "błąd składni req:");
    if (const char *msg = lua_tostring(job.co, -1))
    {
      fit_message(reply.detail, sizeof reply.detail, msg);
    }
    free_job(index);
    return reply;
  }
  lua_sethook(job.co, &Vm::time_hook, LUA_MASKCOUNT, kHookInstructions);
  park_kind_ = 0;
  const int status = lua_resume(job.co, state_, 0);
  if (status == LUA_YIELD)
  {
    job.yielded = true;
    job.park = park_kind_ == 0 ? 2 : park_kind_;
    job.ready_at = park_ready_;
    job.remote_session = park_session_;
    job.slot = park_slot_;
    reply.kind = ReqKind::Pending;
    reply.job = job.req_job;
    // The run of this eval ended with the yield: eval() disarms its deadline (disarm_req_budget) so it does not stay
    // armed as an "outer" limit for later top-level resumes; poll_jobs gives every resume its own slice (D-10).
    lua_sethook(state_, nullptr, 0, 0);
    return reply;
  }
  collect_chunk(job.co, status, out, cap, reply);
  free_job(index);
  lua_sethook(state_, nullptr, 0, 0);
  return reply;
}

// Moves the chunk on the top of state_ into a new main job and resumes it under the hook until its first yield
// (its SYSTEM.Loop, parked as kind 1 and resumed on every poll_jobs).  True when it yielded; false when no coroutine
// is free, or the chunk raised an error (its Lua text kept for load_error()) or returned.
bool Vm::start_main_job(bool emergency)
{
  const int index = alloc_job();
  if (index < 0)
  {
    lua_settop(state_, 0);
    return false;
  }
  JobPool::Job &job = jobs_->jobs[index];
  job.is_main = true;
  jobs_->main_index = index;
  main_co_ = job.co;
  lua_xmove(state_, job.co, 1);
  lua_sethook(job.co, &Vm::time_hook, LUA_MASKCOUNT, kHookInstructions);
  park_kind_ = 0;
  // The emergency script is the main job from its first line (State and SYSTEM see emergency mode at once).
  emergency_ = emergency;
  emergency_at_ = clock_ms_ != nullptr ? clock_ms_() : (now_ms_ != nullptr ? now_ms_() : 0);
  const int status = lua_resume(job.co, state_, 0);
  if (status == LUA_YIELD)
  {
    job.yielded = true;
    job.park = park_kind_ == 0 ? 1 : park_kind_;
    job.ready_at = park_ready_;
    job.remote_session = park_session_;
    job.slot = park_slot_;
    return true;
  }
  if (status != LUA_OK)
  {
    note_load_error(job.co);
    const char *text = lua_tostring(job.co, -1);
    timed_out_ = timed_out_ || (text != nullptr && std::strstr(text, "time limit") != nullptr);
  }
  free_job(index);
  return false;
}

// Sets the host callback that sends a req: to another CLU.
void Vm::set_remote(bool (*send)(std::uint32_t, std::uint32_t, const char *, void *), void *ud)
{
  remote_send_ = send;
  remote_ud_ = ud;
}

// Stores the resp: text of remote session `session` for the job waiting on it (copy in Lua memory).
void Vm::deliver_remote(std::uint32_t session, std::string_view text)
{
  if (jobs_ == nullptr || state_ == nullptr)
  {
    return;
  }
  for (JobPool::Job &job : jobs_->all())
  {
    if (!job.used || job.remote_session != session)
    {
      continue;
    }
    drop_reply(state_, job);
    void *ud = nullptr;
    const lua_Alloc alloc = lua_getallocf(state_, &ud);
    if (alloc == nullptr)
    {
      return;
    }
    const std::size_t bytes = text.size() + 1;
    void *block = alloc(ud, nullptr, LUA_TSTRING, bytes);
    if (block == nullptr)
    {
      return;
    }
    auto *stored = static_cast<char *>(block);
    if (!text.empty())
    {
      std::memcpy(stored, text.data(), text.size());
    }
    stored[text.size()] = '\0';
    job.reply = stored;
    job.reply_size = bytes;
    job.has_reply = true;
    return;
  }
}

// Sets the host callback that tells whether a TF-Bus module is in the device list.
void Vm::set_module_known(bool (*known)(std::uint32_t, std::uint32_t, void *), void *ud)
{
  module_known_ = known;
  module_ud_ = ud;
}

// Sets the host callbacks that find and read module files for `require` (D-29).
void Vm::set_module_files(ModuleFileSize size, ModuleFileRead read, void *ud)
{
  module_file_size_ = size;
  module_file_read_ = read;
  module_file_ud_ = ud;
}

// Sets the hook pacing callback and its period (D-31); nullptr or 0 turns pacing off.
void Vm::set_pace(void (*pace)(), std::uint32_t period_ms)
{
  pace_ = pace;
  pace_ms_ = period_ms;
}

// Starts a new pacing period at the current host time (start of a load, a req: or a resume).
void Vm::restart_pace()
{
  pace_last_ = clock_ms_ != nullptr ? clock_ms_() : (now_ms_ != nullptr ? now_ms_() : 0);
}

// Module objects of the last load whose module is not on openClu's module list.
int Vm::missing_modules() const
{
  return missing_modules_;
}

// OBJECT:new calls answered nil by a full class pool in the last load.
int Vm::pool_full() const
{
  return pool_full_;
}

// Jobs taken from the pool now; 0 without a pool.
int Vm::jobs_used() const
{
  if (jobs_ == nullptr)
  {
    return 0;
  }
  int used = 0;
  for (const JobPool::Job &job : jobs_->all())
  {
    used += job.used ? 1 : 0;
  }
  return used;
}

// Most jobs in use at once since the Vm was made.
int Vm::jobs_peak() const
{
  return jobs_peak_;
}

// Next session number of a remote call (never 0).
std::uint32_t issue_remote_session(lua_State *state)
{
  Vm *vm = vm_of(state);
  if (vm == nullptr)
  {
    return 1;
  }
  return vm->remote_sessions_.issue();
}

// Sends a remote req: through the host callback; false when nothing was sent.
bool dispatch_remote(lua_State *state, std::uint32_t ip, std::uint32_t session, const char *body)
{
  Vm *vm = vm_of(state);
  if (vm == nullptr || vm->remote_send_ == nullptr || body == nullptr)
  {
    return false;
  }
  return vm->remote_send_(ip, session, body, vm->remote_ud_);
}

// Reports a failed remote call of the running event handler (nothing outside one).
void note_remote_failed(lua_State *state)
{
  if (Vm *vm = vm_of(state))
  {
    vm->note_handler_fail(vm->running_sender_, HandlerFail::Remote);
  }
}

// Marks the running coroutine as waiting for the reply of `session` until `deadline_ms`.
void park_remote(lua_State *state, std::uint32_t session, int slot, std::uint32_t deadline_ms)
{
  if (Vm *vm = vm_of(state))
  {
    vm->note_yield(3, deadline_ms, session, slot);
  }
}

// Marks the running coroutine as resumed on every poll_jobs pass (kind 1, like SYSTEM.Loop) for object `slot`.
void park_poll(lua_State *state, int slot)
{
  if (Vm *vm = vm_of(state))
  {
    vm->note_yield(1, 0, 0, slot);
  }
}

// True when `slot` holds a Lua handler on vector `event` (0-15).
bool has_event_handler(lua_State *state, int slot, int event)
{
  const Vm *vm = vm_of(state);
  if (vm == nullptr || slot < 0 || slot >= vm->object_count_ || event < 0 || event >= clu_env::kEventVectors)
  {
    return false;
  }
  const EventList *events = vm->stubs_[slot].events;
  return events != nullptr && events->n[event] > 0;
}

// The reply text received for `session`, or nullptr while none arrived.
const char *remote_reply(lua_State *state, std::uint32_t session)
{
  Vm *vm = vm_of(state);
  if (vm == nullptr || vm->jobs_ == nullptr)
  {
    return nullptr;
  }
  for (const JobPool::Job &job : vm->jobs_->all())
  {
    if (!job.used || !job.has_reply || job.remote_session != session || job.reply == nullptr)
    {
      continue;
    }
    return job.reply;
  }
  return nullptr;
}

// Frees the reply held for `session`.
void release_remote_reply(lua_State *state, std::uint32_t session)
{
  Vm *vm = vm_of(state);
  if (vm == nullptr || vm->jobs_ == nullptr)
  {
    return;
  }
  for (JobPool::Job &job : vm->jobs_->all())
  {
    if (!job.used || job.remote_session != session)
    {
      continue;
    }
    drop_reply(state, job);
    return;
  }
}

// Stores the address of object slot `slot`.
void set_slot_address(lua_State *state, int slot, std::uint32_t address)
{
  Vm *vm = vm_of(state);
  if (vm != nullptr && vm->slot_in_range(slot))
  {
    vm->stubs_[slot].address = address;
  }
}

// Address of object slot `slot`; 0 out of range.
std::uint32_t slot_address(lua_State *state, int slot)
{
  Vm *vm = vm_of(state);
  if (vm == nullptr || !vm->slot_in_range(slot))
  {
    return 0;
  }
  return vm->stubs_[slot].address;
}

// Symbol / name of object slot `slot` (e.g. "CAL8833"); "" when out of range.
const char *slot_name(lua_State *state, int slot)
{
  const Vm *vm = vm_of(state);
  if (vm == nullptr || !vm->slot_in_range(slot))
  {
    return "";
  }
  return vm->stubs_[slot].name;
}

// Host millisecond clock; 0 without one.
std::uint32_t host_now(lua_State *state)
{
  const Vm *vm = vm_of(state);
  if (vm == nullptr || vm->clock_ms_ == nullptr)
  {
    return 0;
  }
  return vm->clock_ms_();
}

// Local time and epoch from host clock; false when host clock is not set.
bool host_local_time(lua_State *state, std::tm &out, std::int64_t *epoch_out)
{
  const Vm *vm = vm_of(state);
  if (vm == nullptr || vm->epoch_ == nullptr)
  {
    return false;
  }
  const std::int64_t ep = vm->epoch_();
  if (ep <= 0)
  {
    return false;
  }
  if (epoch_out != nullptr)
  {
    *epoch_out = ep;
  }
  const std::time_t when = static_cast<std::time_t>(ep);
  return localtime_r(&when, &out) != nullptr;
}

// Synchronised system time (0 while not valid) and uptime from the host hooks; false without both hooks.
bool host_clock(lua_State *state, std::int64_t &epoch, std::uint32_t &uptime_s)
{
  const Vm *vm = vm_of(state);
  if (vm == nullptr || (vm->epoch_ == nullptr && vm->uptime_s_ == nullptr))
  {
    return false;
  }
  epoch = vm->epoch_ != nullptr ? vm->epoch_() : 0;
  uptime_s = vm->uptime_s_ != nullptr ? vm->uptime_s_() : 0;
  return true;
}

// Marks one client poll tick as due for the next poll_clients() call.
void note_client_poll(lua_State *state)
{
  if (Vm *vm = vm_of(state))
  {
    vm->client_polls_due_ += 1;
  }
}

// Asks the host whether module `sn` (hardware type `hw`, 0 = any) is in the device list.
bool ask_module(lua_State *state, std::uint32_t sn, std::uint32_t hw)
{
  Vm *vm = vm_of(state);
  if (vm == nullptr || vm->module_known_ == nullptr)
  {
    return false;
  }
  return vm->module_known_(sn, hw, vm->module_ud_);
}

// Counts one module object of the running load whose module is not on openClu's module list.
void note_missing_module(lua_State *state)
{
  if (Vm *vm = vm_of(state))
  {
    vm->missing_modules_ += 1;
  }
}

} // namespace grenton::runtime

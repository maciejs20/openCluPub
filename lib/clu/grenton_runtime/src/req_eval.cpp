// Lifecycle of the Lua interpreter (Vm): opening, recycling between scripts, the time-limit
// hook and evaluation of `req:` bodies. Script loading is in script_load.cpp.

#include "req_eval.h"

#include "class_catalog.h"
#include "clu_env.h"
#include "vm_internal.h"
#include "readable_result.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>
#include <type_traits>

namespace grenton::runtime
{

// The core blocks (event ring, client table, report text) take the allocator of the Lua state as it is.
static_assert(std::is_same_v<lua_Alloc, BlockAlloc>, "BlockAlloc has the lua_Alloc signature");

namespace
{

// Copies `text` into the reply diagnostic, truncating it to the buffer size.
void set_diag(ReqReply &reply, const char *text)
{
  std::snprintf(reply.diag, sizeof reply.diag, "%s", text);
}

// Standard libraries present in the CLU's loadedlibs (5.15.24 IMG 0x2637c, dump:39426-39446): base, package,
// coroutine, table, string, math, utf8.  os, io and debug are not in the CLU loadedlibs (D-02); SYSTEM, OBJECT, log
// and global follow in install_script_api.
const luaL_Reg kCluLibs[] = {
  {"_G",            luaopen_base},
  {LUA_LOADLIBNAME, luaopen_package},
  {LUA_COLIBNAME,   luaopen_coroutine},
  {LUA_TABLIBNAME,  luaopen_table},
  {LUA_STRLIBNAME,  luaopen_string},
  {LUA_MATHLIBNAME, luaopen_math},
  {LUA_UTF8LIBNAME, luaopen_utf8},
  {nullptr, nullptr},
};

// Sets the CLU's predefined global ff and opens the standard Lua libraries the CLU loads (kCluLibs).
void open_clu_libs(lua_State *state)
{
  // ff = 255 before the libraries, as _lua_predefine_constants before luaL_openlibs (dump:445403, F-90).
  lua_pushinteger(state, static_cast<lua_Integer>(clu_env::kFfValue));
  lua_setglobal(state, clu_env::kFfName);
  for (const luaL_Reg *lib = kCluLibs; lib->func != nullptr; ++lib)
  {
    luaL_requiref(state, lib->name, lib->func, 1);
    lua_pop(state, 1);
  }
}

// Host hook of a Lua panic (Vm::set_panic_hook); nullptr = none.
void (*s_panic_hook)(const char *message) = nullptr;

// lua_atpanic handler: passes the error text (only a string already on the stack, so nothing is allocated) to the
// host hook.  Returning lets Lua abort().
int on_panic(lua_State *state)
{
  const char *msg = lua_type(state, -1) == LUA_TSTRING ? lua_tostring(state, -1) : nullptr;
  if (s_panic_hook != nullptr)
  {
    s_panic_hook(msg != nullptr ? msg : "?");
  }
  return 0;
}

} // namespace

// Sets the host hook of a Lua panic for every state opened after this call.
void Vm::set_panic_hook(void (*hook)(const char *message))
{
  s_panic_hook = hook;
}

// Frees jobs, queued events, features and clients and closes the Lua state.
Vm::~Vm()
{
  release_jobs();
  release_events();
  release_features();
  release_clients();
  if (state_ != nullptr)
  {
    lua_close(state_);
    state_ = nullptr;
  }
  // The slot table is a runtime block released without destructors.
  static_assert(std::is_trivially_destructible_v<StubSlot>, "slot table freed without destructors");
  release_runtime_block(stubs_);
  stubs_ = nullptr;
  slot_capacity_ = 0;
}

// Takes a slot table kSlotChunk entries larger (at most object_slots_) from the runtime allocator, moves the used
// slots into it and frees the old one; the new entries are empty slots.  false (table unchanged) at the limit or
// without memory.  Slots are addressed by index (StubBody::slot), so moving them keeps every object valid.
bool Vm::grow_slots()
{
  const int capacity = std::min(slot_capacity_ + kSlotChunk, object_slots_);
  if (capacity <= slot_capacity_)
  {
    return false;
  }
  void *mem = allocate_runtime_block(static_cast<std::size_t>(capacity) * sizeof(StubSlot), "object slots");
  if (mem == nullptr)
  {
    return false;
  }
  static_assert(std::is_trivially_copyable_v<StubSlot>, "slots moved by memcpy");
  auto *table = static_cast<StubSlot *>(mem);
  if (stubs_ != nullptr)
  {
    std::memcpy(table, stubs_, static_cast<std::size_t>(slot_capacity_) * sizeof(StubSlot));
  }
  for (int i = slot_capacity_; i < capacity; ++i)
  {
    new (&table[i]) StubSlot();
  }
  release_runtime_block(stubs_);
  stubs_ = table;
  slot_capacity_ = capacity;
  return true;
}

// Creates the Lua state (with `alloc` when given) and installs the script API.
// Does nothing and returns true when the state already exists.
bool Vm::open(lua_Alloc alloc, void *ud)
{
  if (state_ != nullptr)
  {
    return true;
  }
  // The slot table starts with one chunk from the runtime allocator (Z-515: within the host's memory reserve) and
  // grows with the objects of the script (grow_slots); without the first chunk no object could be made.
  if (stubs_ == nullptr && !grow_slots())
  {
    return false;
  }
  alloc_ = alloc;
  alloc_ud_ = ud;
  was_opened_ = true;
  state_ = alloc != nullptr ? lua_newstate(alloc, ud) : luaL_newstate();
  if (state_ == nullptr)
  {
    return false;
  }
  // A Lua error outside any protected call (e.g. no memory while the libraries open) reaches the host hook instead of
  // a silent abort() (Z-543).
  lua_atpanic(state_, &on_panic);
  // Client report blocks come from the same allocator as the Lua heap (PSRAM and budget on the board).
  report_alloc_ = lua_getallocf(state_, &report_alloc_ud_);
  clients_.configure(report_alloc_, report_alloc_ud_);
  // The event ring takes the same allocator; it is forgotten again when the open fails or the state closes.
  events_.configure(report_alloc_, report_alloc_ud_);
  client_reports_too_long_ = 0;
  client_reports_cloud_ = 0;
  // The libraries and the script API open inside a protected call: with too little memory (internal RAM at its script
  // reserve when PSRAM has no block, Z-515) the open fails and the state is closed, instead of a Lua panic and a
  // restart.
  lua_pushcfunction(state_, &Vm::open_protected);
  lua_pushlightuserdata(state_, this);
  const bool ok = lua_pcall(state_, 1, 1, 0) == LUA_OK && lua_toboolean(state_, -1) != 0;
  lua_settop(state_, 0);
  if (!ok)
  {
    release_events();
    lua_close(state_);
    state_ = nullptr;
    return false;
  }
  return true;
}

// Protected part of open(): libraries, the Vm key, the script API; the result as a boolean on the stack.
int Vm::open_protected(lua_State *state)
{
  Vm *vm = static_cast<Vm *>(lua_touserdata(state, 1));
  lua_settop(state, 0);
  open_clu_libs(state);
  lua_pushlightuserdata(state, vm);
  lua_setfield(state, LUA_REGISTRYINDEX, kVmRegistryKey);
  lua_pushboolean(state, vm->install_script_api() ? 1 : 0);
  return 1;
}

// Throws the current state away and opens a fresh one, ready for a new script.
// Plugin reset callbacks run first: object slot numbers of the old script point at other
// objects (or none) in the new one, so any plugin state keyed by slot must be dropped.  The host clock at this
// moment is the panel's boot of the start (A-1): OnInit becomes due 100 ms later.
bool Vm::recycle()
{
  const lua_Alloc alloc = alloc_;
  void *ud = alloc_ud_;
  close();
  on_init_.arm(clock_ms_ != nullptr ? clock_ms_() : 0);
  // Without a host clock the first advance() after the start stamps it (tests and hosts that only pass `now_ms`).
  start_stamped_ = clock_ms_ != nullptr;
  return open(alloc, ud);
}

// Closes the Lua state and frees everything it holds (plugin state, coroutines, features, clients),
// keeping the allocator so a later open()/load creates the machine again (Z-39, "forget project").
void Vm::close()
{
  disarm_req_budget();
  run_resets();
  release_jobs();
  release_events();
  release_features();
  release_clients();
  object_count_ = 0;
  stub_count_ = 0;
  stub_uses_ = 0;
  missing_modules_ = 0;
  pool_full_ = 0;
  slot_overflow_ = SlotOverflow{};
  for (int &used : module_pool_used_)
  {
    used = 0;
  }
  scripts_loaded_ = false;
  emergency_ = false;
  panic_ = false;
  main_ended_ = false;
  on_init_.reset();
  timers_blocked_ = true;
  // The timers of the next script start only after its init confirmation (advance() arms them again), and poll
  // ticks of the old CLU object are not carried over.
  tick_armed_ = false;
  client_polls_due_ = 0;
  // Dashboard leftovers belong to the closed project.
  wait_shortened_ = false;
  slice_timeouts_ = 0;
  slice_detail_[0] = '\0';
  host_step_errors_ = 0;
  host_step_detail_[0] = '\0';
  lua_errors_ = 0;
  lua_errors_queued_ = 0;
  lua_errors_unqueued_ = 0;
  if (state_ != nullptr)
  {
    lua_close(state_);
    state_ = nullptr;
  }
}

// Sets the panel bound of one client report (NUL included).
void Vm::set_client_report_max(std::size_t bytes)
{
  client_report_max_ = bytes;
}

// Client reports refused over the bound or without memory since the state was opened.
std::uint32_t Vm::client_reports_too_long() const
{
  return client_reports_too_long_;
}

// Changed MQTT client reports kept back since open (no cloud, A-21).
std::uint32_t Vm::client_reports_cloud() const
{
  return client_reports_cloud_;
}

// True when the state exists or was opened before and closed (a load opens it again).
bool Vm::reopenable() const
{
  return state_ != nullptr || was_opened_;
}

// True when the Lua state exists.
bool Vm::opened() const
{
  return state_ != nullptr;
}

// True when the request/slice deadline or the evaluation budget of `vm`'s running code has passed.
bool Vm::time_limit_passed(const Vm &vm)
{
  if (vm.req_deadline_ != 0 && vm.clock_ms_ != nullptr &&
      static_cast<std::int32_t>(vm.clock_ms_() - vm.req_deadline_) >= 0)
  {
    return true;
  }
  return vm.now_ms_ != nullptr && vm.budget_ms_ != 0 && vm.now_ms_() - vm.started_ms_ >= vm.budget_ms_;
}

// Instruction-count hook (every 1000 instructions): aborts the script when the request deadline or the evaluation
// budget has passed, otherwise feeds the watchdog while scripts load and hands the task back every pace period
// (D-31). The limit comes first and a run past it is neither fed nor paced: a script that catches the error in
// `while true do pcall(f) end` never reaches end_slice, and only the task watchdog can stop it then.
void Vm::time_hook(lua_State *state, lua_Debug *)
{
  auto *vm = vm_of(state);
  if (vm == nullptr)
  {
    return;
  }
  if (time_limit_passed(*vm))
  {
    vm->timed_out_ = true;
    luaL_error(state, "time limit");
  }
  if (vm->feed_ != nullptr)
  {
    vm->feed_();
  }
  // A slice may now run longer than the task watchdog period (10 s, D-31): the pace callback feeds the
  // task's watchdog entry and blocks one tick so the idle task of the core is not starved either.
  std::uint32_t (*const pace_clock)() = vm->clock_ms_ != nullptr ? vm->clock_ms_ : vm->now_ms_;
  if (vm->pace_ != nullptr && pace_clock != nullptr)
  {
    const std::uint32_t now = pace_clock();
    if (clu_env::pace_due(now, vm->pace_last_, vm->pace_ms_))
    {
      vm->pace_();
      vm->pace_last_ = pace_clock();
    }
  }
}

// Evaluates `return <body>` with a time budget and returns the result and diagnostics.
ReqReply Vm::eval(std::string_view body, char *out, std::size_t cap, std::uint32_t (*now_ms)(), std::uint32_t budget_ms,
                 std::uint32_t session)
{
  ReqReply reply;
  if (out != nullptr && cap > 0)
  {
    out[0] = '\0';
  }
  if (state_ == nullptr || out == nullptr || cap == 0)
  {
    reply.kind = ReqKind::RuntimeError;
    set_diag(reply, "interpreter nie jest gotowy");
    return reply;
  }
  if (body.size() > kMaxBody)
  {
    reply.kind = ReqKind::TooLong;
    set_diag(reply, "skrypt req: jest za długi");
    return reply;
  }

  std::memcpy(chunk_, "return ", 7);
  if (!body.empty())
  {
    std::memcpy(chunk_ + 7, body.data(), body.size());
  }
  const std::size_t chunk_len = 7 + body.size();
  chunk_[chunk_len] = '\0';

  timed_out_ = false;
  now_ms_ = now_ms != nullptr ? now_ms : clock_ms_;
  budget_ms_ = budget_ms;
  if (now_ms_ != nullptr && budget_ms != 0)
  {
    started_ms_ = now_ms_();
    req_deadline_ = clu_env::deadline_after(started_ms_, budget_ms);
  }
  restart_pace();
  const ReqReply reply_out = run_req_chunk(chunk_, chunk_len, session, out, cap);
  // Every exit of the run (no coroutine, compile error, yield, end) leaves no budget armed for later slices.
  disarm_req_budget();
  // The events the req: raised run right after it (Lua command queue of the CLU).
  run_events();
  return reply_out;
}

// Sets the object slots of one load (clamped to 1..kMaxStubs); ignored once the slot table exists.
void Vm::set_object_slots(int slots)
{
  if (stubs_ == nullptr)
  {
    object_slots_ = std::clamp(slots, 1, kMaxStubs);
  }
}

// Object slots of one load (the board limit).
int Vm::object_slots() const
{
  return object_slots_;
}

// The first OBJECT:new of the last load refused for a full slot table, count 0 without one.
const Vm::SlotOverflow &Vm::slot_overflow() const
{
  return slot_overflow_;
}

// Counts one refused OBJECT:new; the first one of the load keeps the limit and the name (last string argument, as
// the slot name is taken).  Grenton task, inside OBJECT:new.
void Vm::note_slot_overflow(lua_State *state)
{
  slot_overflow_.count += 1;
  if (slot_overflow_.count > 1)
  {
    return;
  }
  slot_overflow_.max = object_slots_;
  slot_overflow_.name[0] = '\0';
  for (int i = lua_gettop(state); i >= 3; --i)
  {
    if (lua_type(state, i) == LUA_TSTRING)
    {
      std::snprintf(slot_overflow_.name, sizeof slot_overflow_.name, "%s", lua_tostring(state, i));
      break;
    }
  }
}

} // namespace grenton::runtime

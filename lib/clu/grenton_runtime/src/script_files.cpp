// Starting a project from its CLU files and reading Lua files from the CLU volumes: load_main (Lua_Task /
// Lua_Execute of the CLU, N:180729-180850: a:\main.lua as the main job), load_emergency (LuaRunEmergency, N:180770:
// a:\emergncy.lua), the Lua file searcher of `require` (searcher_Lua, dump:438074), loadfile / dofile like the CLU
// luaL_loadfilex (N:30903-30930: chunk "@<name>", no BOM or '#' line skip), and coroutine.isyieldable /
// coroutine.running that answer for the main job what the CLU main thread answers.  Files are read through the
// module-file hooks of the host into a Lua userdata block (PSRAM and the Lua budget on the board) that lives only
// while the chunk compiles.  Grenton task only.

#include "req_eval.h"

#include "clu_env.h"
#include "vm_internal.h"

#include <cstdio>
#include <cstring>

namespace grenton::runtime
{
namespace
{

// Chunk name of luaL_loadfilex without a file name (IMG 0x259b8 "=stdin"); NEW-7: the panel reads an empty chunk.
constexpr const char *kStdinChunk = "=stdin";

} // namespace

// Reads `file` through the module-file hooks into a Lua block and compiles it with the chunk name "@<file>" and
// `mode` (nullptr = text and binary).  The status of luaL_loadbufferx with the chunk or the message on the top; a
// name the panel does not map, a missing file or a failed read gives LUA_ERRFILE with "cannot open <file>" (the CLU
// appends ": <strerror>", whose MQX text is not known; accepted without it, A-entry of 0.2.26, NEW-8).
int Vm::load_clu_file(lua_State *state, const char *file, const char *mode)
{
  clu_env::Volume volume = clu_env::Volume::A;
  char stored[64];
  std::size_t size = 0;
  if (file == nullptr || module_file_size_ == nullptr || module_file_read_ == nullptr ||
      !clu_env::module_file(file, volume, stored, sizeof stored) ||
      !module_file_size_(volume, stored, size, module_file_ud_))
  {
    lua_pushfstring(state, "cannot open %s", file != nullptr ? file : "");
    return LUA_ERRFILE;
  }
  auto *text = static_cast<char *>(lua_newuserdata(state, size == 0 ? 1 : size));
  if (!module_file_read_(volume, stored, text, size, module_file_ud_))
  {
    lua_pop(state, 1);
    lua_pushfstring(state, "cannot open %s", file);
    return LUA_ERRFILE;
  }
  lua_pushfstring(state, "@%s", file);
  const int status = luaL_loadbufferx(state, text, size, lua_tostring(state, -1), mode);
  // Chunk (or message) on the top: drop the chunk name and the text block under it.
  lua_remove(state, -2);
  lua_remove(state, -2);
  return status;
}

// Reads module file `filename` ("a:\\x.lua", "m:\\x.lua") for `require`.  False (stack unchanged) when the panel
// has no such file.  When it has it: pushes the chunk and the file name (true, the loader's second value), or
// raises the checkload error of the CLU's Lua searcher.
bool Vm::load_module_file(lua_State *state, const char *name, const char *filename)
{
  clu_env::Volume volume = clu_env::Volume::A;
  char stored[64];
  std::size_t size = 0;
  if (module_file_size_ == nullptr || !clu_env::module_file(filename, volume, stored, sizeof stored) ||
      !module_file_size_(volume, stored, size, module_file_ud_))
  {
    return false;
  }
  if (load_clu_file(state, filename, nullptr) != LUA_OK)
  {
    luaL_error(state, "error loading module '%s' from file '%s':\n\t%s", name, filename, lua_tostring(state, -1));
  }
  lua_pushstring(state, filename);
  return true;
}

// package searcher for Lua files, as searcher_Lua of the CLU (dump:438074): every template of package.path
// (upvalue 1 = package) with '?' replaced by the name ('.' -> '/', LUA_DIRSEP "/" of the CLU).  The first file
// the panel has is loaded; otherwise the text "\n\tno file '<file>'" for each template is returned.
int Vm::file_searcher(lua_State *state)
{
  const char *name = luaL_checkstring(state, 1);
  Vm *vm = vm_of(state);
  lua_getfield(state, lua_upvalueindex(1), "path");
  const char *path = lua_tostring(state, -1);
  if (path == nullptr)
  {
    return luaL_error(state, "'package.%s' must be a string", "path");
  }
  const char *module = luaL_gsub(state, name, ".", "/");
  lua_pushliteral(state, "");
  const int msg = lua_gettop(state);
  const char *cursor = path;
  while (true)
  {
    while (*cursor == ';')
    {
      ++cursor;
    }
    if (*cursor == '\0')
    {
      break;
    }
    const char *end = std::strchr(cursor, ';');
    const std::size_t len = end != nullptr ? static_cast<std::size_t>(end - cursor) : std::strlen(cursor);
    lua_pushlstring(state, cursor, len);
    const char *filename = luaL_gsub(state, lua_tostring(state, -1), "?", module);
    lua_remove(state, -2);
    if (vm != nullptr && vm->load_module_file(state, name, filename))
    {
      return 2;
    }
    lua_pushfstring(state, "%s\n\tno file '%s'", lua_tostring(state, msg), filename);
    lua_replace(state, msg);
    lua_pop(state, 1);
    cursor += len;
  }
  lua_settop(state, msg);
  return 1;
}

// Lua loadfile([name [, mode [, env]]]) like luaB_loadfile over the CLU luaL_loadfilex: the chunk (with `env` as its
// first upvalue when given), or nil and the message.  Without a name the CLU reads its console; the panel compiles
// an empty chunk "=stdin" (NEW-7, I-entry of 0.2.26).
int Vm::lua_loadfile(lua_State *state)
{
  const char *name = luaL_optstring(state, 1, nullptr);
  const char *mode = luaL_optstring(state, 2, nullptr);
  const int env = !lua_isnone(state, 3) ? 3 : 0;
  Vm *vm = vm_of(state);
  int status = LUA_ERRFILE;
  if (name == nullptr)
  {
    status = luaL_loadbufferx(state, "", 0, kStdinChunk, mode);
  }
  else if (vm != nullptr)
  {
    status = vm->load_clu_file(state, name, mode);
  }
  else
  {
    lua_pushfstring(state, "cannot open %s", name);
  }
  if (status != LUA_OK)
  {
    lua_pushnil(state);
    lua_insert(state, -2);
    return 2;
  }
  if (env != 0)
  {
    lua_pushvalue(state, env);
    if (lua_setupvalue(state, -2, 1) == nullptr)
    {
      lua_pop(state, 1);
    }
  }
  return 1;
}

// Continuation of dofile: every value the chunk returned (luaB_dofile's dofilecont).
int Vm::dofile_cont(lua_State *state, int, lua_KContext)
{
  return lua_gettop(state) - 1;
}

// Lua dofile([name]) like luaB_dofile: loads like loadfile (an error is raised), calls the chunk and returns all its
// results.
int Vm::lua_dofile(lua_State *state)
{
  const char *name = luaL_optstring(state, 1, nullptr);
  lua_settop(state, 1);
  Vm *vm = vm_of(state);
  int status = LUA_ERRFILE;
  if (name == nullptr)
  {
    status = luaL_loadbufferx(state, "", 0, kStdinChunk, nullptr);
  }
  else if (vm != nullptr)
  {
    status = vm->load_clu_file(state, name, nullptr);
  }
  else
  {
    lua_pushfstring(state, "cannot open %s", name);
  }
  if (status != LUA_OK)
  {
    return lua_error(state);
  }
  lua_callk(state, 0, LUA_MULTRET, 0, &Vm::dofile_cont);
  return dofile_cont(state, LUA_OK, 0);
}

// True when `state` is the coroutine of the main job.
bool Vm::is_main_thread(lua_State *state) const
{
  return main_co_ != nullptr && state == main_co_;
}

// coroutine.isyieldable(): false in the main job (the CLU main thread, NEW-9), the Lua answer elsewhere.
int Vm::co_isyieldable(lua_State *state)
{
  const Vm *vm = vm_of(state);
  const bool main = vm != nullptr && vm->is_main_thread(state);
  lua_pushboolean(state, !main && lua_isyieldable(state));
  return 1;
}

// coroutine.running(): in the main job the main thread and true (what the CLU main thread gets, NEW-9); elsewhere
// the running coroutine and whether it is the main thread, like luaB_corunning.
int Vm::co_running(lua_State *state)
{
  const Vm *vm = vm_of(state);
  if (vm != nullptr && vm->is_main_thread(state))
  {
    lua_rawgeti(state, LUA_REGISTRYINDEX, LUA_RIDX_MAINTHREAD);
    lua_pushboolean(state, 1);
    return 2;
  }
  const int ismain = lua_pushthread(state);
  lua_pushboolean(state, ismain);
  return 2;
}

// True when the running code may yield: a coroutine that is not the main job.
bool can_yield(lua_State *state)
{
  const Vm *vm = vm_of(state);
  return lua_isyieldable(state) != 0 && (vm == nullptr || !vm->is_main_thread(state));
}

// Resets the start flags and opens a fresh state; false (load_diag set) when no state can be opened.
bool Vm::begin_start()
{
  scripts_loaded_ = false;
  emergency_ = false;
  panic_ = false;
  main_ended_ = false;
  load_error_[0] = '\0';
  if (!reopenable() || !recycle())
  {
    std::snprintf(load_diag_, sizeof load_diag_, "%s", "interpreter nie jest gotowy");
    return false;
  }
  return true;
}

// Arms the load budget of a start (D-10): the hook calls `feed` and aborts the synchronous part after `budget_ms`
// measured with `now_ms` (0 / nullptr = no limit). Grenton task only.
void Vm::begin_load_budget(std::uint32_t (*now_ms)(), std::uint32_t budget_ms, void (*feed)())
{
  now_ms_ = now_ms;
  budget_ms_ = budget_ms;
  feed_ = feed;
  timed_out_ = false;
  if (now_ms != nullptr && budget_ms != 0)
  {
    started_ms_ = now_ms();
  }
  restart_pace();
}

// Disarms the load budget after the synchronous part of a start; timed_out_ stays for the diagnostic.
void Vm::end_load_budget()
{
  now_ms_ = nullptr;
  budget_ms_ = 0;
  feed_ = nullptr;
}

// Starts a:\main.lua as the main job (see the header).  The synchronous part runs under the load budget; the events
// the start queued run after it.
bool Vm::load_main(const char *file, std::uint32_t (*now_ms)(), std::uint32_t budget_ms, void (*feed)())
{
  if (!begin_start())
  {
    return false;
  }
  begin_load_budget(now_ms, budget_ms, feed);
  LoadStep step;
  step.file = file;
  const int status = protected_load(&Vm::load_main_step, step);
  bool started = false;
  bool opened = true;
  if (status != LUA_OK)
  {
    note_load_error(state_);
    opened = status != LUA_ERRFILE;
    lua_settop(state_, 0);
  }
  else
  {
    started = start_main_job(false);
  }
  end_load_budget();
  if (!started)
  {
    const char *text = timed_out_ ? "przekroczony czas wczytywania"
                                  : (opened ? "błąd skryptu main.lua" : "brak main.lua");
    std::snprintf(load_diag_, sizeof load_diag_, "%s", text);
    return false;
  }
  scripts_loaded_ = true;
  clu_env::format_load_diag(load_diag_, sizeof load_diag_, stub_count_, missing_modules_);
  run_events();
  return true;
}

// Starts the emergency script (see the header): the file through the hooks, else the built-in text, both with the
// chunk name "@a:\\emergncy.lua".
bool Vm::load_emergency(const char *file, const char *fallback, std::size_t fallback_n, std::uint32_t (*now_ms)(),
                        std::uint32_t budget_ms, void (*feed)())
{
  if (!begin_start())
  {
    return false;
  }
  // Every failure below means the emergency script itself failed: State 4 (dump:445698).
  panic_ = true;
  LoadStep step;
  step.file = file;
  step.fallback = fallback;
  step.fallback_n = fallback_n;
  const int status = protected_load(&Vm::load_emergency_step, step);
  if (status != LUA_OK)
  {
    note_load_error(state_);
    lua_settop(state_, 0);
    std::snprintf(load_diag_, sizeof load_diag_, "%s", "emergency script syntax error");
    return false;
  }
  begin_load_budget(now_ms, budget_ms, feed);
  const bool started = start_main_job(true);
  end_load_budget();
  if (!started)
  {
    std::snprintf(load_diag_, sizeof load_diag_, "%s",
                  timed_out_ ? "przekroczony czas wczytywania" : "emergency script did not yield");
    return false;
  }
  scripts_loaded_ = true;
  panic_ = false;
  std::snprintf(load_diag_, sizeof load_diag_, "%s", "tryb awaryjny");
  run_events();
  return true;
}

// True once the main job of the started project ended (see the header).
bool Vm::main_ended() const
{
  return main_ended_;
}

} // namespace grenton::runtime

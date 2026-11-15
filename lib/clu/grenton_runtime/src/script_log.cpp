// Script logging of the Lua VM: the `log` library (luaopen_llogging of the CLU, dump:433701-433721: logError,
// logWarning, logInfo, logDebug and print set into _G, so `log == _G`) writing to the telnet log queue and, for
// print, the console; the telnet user levels and the hooks of the CLU log file a:\LOG.TXT (LOGS.ON check, AddToLog,
// Log).  Runs in the task that owns the VM (grenton task); no state of its own, the Vm is found in the Lua registry.

#include "req_eval.h"
#include "telnet_log.h"
#include "vm_internal.h"
#include <cstring>

namespace grenton::runtime
{

// Common body of the log functions: every argument must be a string; print also goes to the console; the arguments go
// to the telnet queue as one line "[prefix] a\tb...\n" at `level`. Returns 0 (no Lua results); nothing happens without
// a Vm.
static int common_log(lua_State *state, std::int8_t level, const char *prefix, bool is_print)
{
  auto *vm = vm_of(state);
  if (vm == nullptr)
  {
    return 0;
  }

  int nargs = lua_gettop(state);
  if (nargs == 0)
  {
    return 0;
  }

  // Every argument must be a string (a number is converted like luaL_checkstring does).
  for (int i = 1; i <= nargs; ++i)
  {
    luaL_checkstring(state, i);
  }

  // print also goes to the console.
  if (is_print && vm->console() != nullptr)
  {
    for (int i = 1; i <= nargs; ++i)
    {
      const char *str = lua_tostring(state, i);
      vm->console()(str);
    }
  }

  // One telnet line: the prefix with the first argument, the others joined by tabs.
  if (vm->telnet_queue() != nullptr)
  {
    if (nargs == 1)
    {
      const char *str = lua_tostring(state, 1);
      vm->telnet_queue()->log(telnetlog::Type::User, level, true, "[%s] %s\n", prefix, str);
    }
    else
    {
      for (int i = 1; i <= nargs; ++i)
      {
        const char *str = lua_tostring(state, i);
        if (i == 1)
        {
          vm->telnet_queue()->log(telnetlog::Type::User, level, true, "[%s] %s\t", prefix, str);
        }
        else if (i == nargs)
        {
          vm->telnet_queue()->log(telnetlog::Type::User, level, false, "%s\n", str);
        }
        else
        {
          vm->telnet_queue()->log(telnetlog::Type::User, level, false, "%s\t", str);
        }
      }
    }
  }

  return 0;
}

// logError(...): logs the strings at the error level.
static int lua_logError(lua_State *state)
{
  return common_log(state, telnetlog::kLevelError, "ERROR", false);
}

// logWarning(...): logs the strings at the warning level.
static int lua_logWarning(lua_State *state)
{
  return common_log(state, telnetlog::kLevelWarning, "WARNING", false);
}

// logInfo(...): logs the strings at the info level.
static int lua_logInfo(lua_State *state)
{
  return common_log(state, telnetlog::kLevelInfo, "INFO", false);
}

// logDebug(...): logs the strings at the debug level.
static int lua_logDebug(lua_State *state)
{
  return common_log(state, telnetlog::kLevelDebug, "DEBUG", false);
}

// print(...): writes the strings to the console and logs them at the debug level.
static int lua_print(lua_State *state)
{
  return common_log(state, telnetlog::kLevelDebug, "DEBUG", true);
}

// luaopen of the `log` library (luaopen_llogging, dump:433701-433721): pushes the global table with logError,
// logWarning, logInfo, logDebug and print set in it (llogging_libs, dump:33273-33285; print of the base library is
// replaced) and returns it, so luaL_requiref("log", ..., 1) makes `log` and package.loaded.log the global table.
int open_log_lib(lua_State *state)
{
  const luaL_Reg funcs[] = {
      {"logError", lua_logError}, {"logWarning", lua_logWarning}, {"logInfo", lua_logInfo},
      {"logDebug", lua_logDebug}, {"print", lua_print},           {nullptr, nullptr},
  };
  lua_pushglobaltable(state);
  luaL_setfuncs(state, funcs, 0);
  return 1;
}

// Sets the telnet user log level of the Vm and its telnet queue; nothing without a Vm.
void set_telnet_level(lua_State *state, std::int8_t level)
{
  auto *vm = vm_of(state);
  if (vm == nullptr)
  {
    return;
  }
  vm->telnet_level_ = level;
  if (vm->telnet_queue_ != nullptr)
  {
    vm->telnet_queue_->set_user_level(level);
  }
}

// Sets the telnet developer log level of the Vm and its telnet queue (TelnetLogLevelDev); nothing without a Vm.
void set_telnet_dev_level(lua_State *state, std::int8_t level)
{
  auto *vm = vm_of(state);
  if (vm == nullptr)
  {
    return;
  }
  vm->telnet_dev_level_ = level;
  if (vm->telnet_queue_ != nullptr)
  {
    vm->telnet_queue_->set_dev_level(level);
  }
}

// Appends `n` bytes of `text` to the CLU log through the hook of the Vm; false without a Vm or hook, or when the hook
// fails.
bool clu_log_append(lua_State *state, const char *text, std::size_t n)
{
  auto *vm = vm_of(state);
  if (vm != nullptr && vm->clu_log_append_ != nullptr)
  {
    return vm->clu_log_append_(text, n);
  }
  return false;
}

// telnsrv_is_telnet_logging_port_enabled: the logging flag of the telnet queue of the Vm.
bool telnet_logging_on(lua_State *state)
{
  auto *vm = vm_of(state);
  return vm != nullptr && vm->telnet_queue() != nullptr && vm->telnet_queue()->enabled();
}

// Queues one dated telnet line of `kind` at `level` through the queue of the Vm.
bool telnet_log_text(lua_State *state, TelnetKind kind, std::int8_t level, const char *text)
{
  auto *vm = vm_of(state);
  if (vm == nullptr || vm->telnet_queue() == nullptr || text == nullptr)
  {
    return false;
  }
  static_assert(static_cast<int>(telnetlog::Type::Clu) == static_cast<int>(TelnetKind::Clu) &&
                    static_cast<int>(telnetlog::Type::Developer) == static_cast<int>(TelnetKind::Developer),
                "TelnetKind follows telnetlog::Type");
  return vm->telnet_queue()->log(static_cast<telnetlog::Type>(static_cast<std::uint8_t>(kind)), level, true, "%s",
                                 text);
}

// Passes `text` to the console hook of the Vm; nothing without a Vm, hook or text.
void console_print(lua_State *state, const char *text)
{
  auto *vm = vm_of(state);
  if (vm != nullptr && vm->console() != nullptr && text != nullptr)
  {
    vm->console()(text);
  }
}

// Asks the hook of the Vm whether a:\LOGS.ON opens; false without a Vm or hook.
bool clu_log_enabled(lua_State *state)
{
  auto *vm = vm_of(state);
  return vm != nullptr && vm->clu_log_enabled_ != nullptr && vm->clu_log_enabled_();
}

// Pushes the CLU log text on the Lua stack through the hook of the Vm; false (nothing pushed) without a Vm or hook.
bool clu_log_push(lua_State *state)
{
  auto *vm = vm_of(state);
  if (vm != nullptr && vm->clu_log_push_ != nullptr)
  {
    return vm->clu_log_push_(state);
  }
  return false;
}

} // namespace grenton::runtime

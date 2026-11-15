// CLU log a:\LOG.TXT behind Vm::set_clu_log (P-17, like lLocalCluClass_AddToLog / _Log, 5.13.02 dump:274840-274980):
// the a:\LOGS.ON check and the append of the generic clu/clu_host.cpp, and the read of the whole file into a Lua
// string for the Log feature.  ClearLog changes nothing in the
// file (the CLU reopens it in append mode), so it has no hook.  Grenton task only (FileStore is not thread-safe).

#include "grenton/script/script.h"

#include "lua.hpp"

#include <cstring>

namespace grenton::internal
{
namespace
{
// Read chunk of the file into the luaL_Buffer; the memory of the whole text comes from the Lua allocator (PSRAM).
constexpr std::size_t kCluLogChunk = 512;
} // namespace

// LOGS.ON hook of the Vm: the generic check (clu/clu_host.cpp).  Grenton task.
static bool clu_log_enabled_cb()
{
  return clu_log_enabled();
}

// AddToLog hook of the Vm: the generic append (clu/clu_host.cpp).  Grenton task.
static bool clu_log_append_cb(const char *text, std::size_t n)
{
  return clu_log_append(text, n);
}

// Log hook of the Vm: pushes the text of LOG.TXT; false without the file (the caller pushes nil).  Grenton task.
static bool clu_log_push_cb(lua_State *state)
{
  Runtime &rt = runtime();
  if (rt.files == nullptr || !rt.files_ok || !rt.files->clu_log_exists())
  {
    return false;
  }
  luaL_Buffer b;
  luaL_buffinit(state, &b);
  std::size_t offset = 0;
  while (true)
  {
    char *dst = luaL_prepbuffsize(&b, kCluLogChunk);
    const std::size_t got = rt.files->read_clu_log(offset, dst, kCluLogChunk);
    if (got == 0)
    {
      break;
    }
    luaL_addsize(&b, got);
    offset += got;
  }
  luaL_pushresult(&b);
  return true;
}

// Installs the CLU log hooks (LOGS.ON check, append, read) in the Vm.  Grenton task.
void install_clu_log(runtime::Vm &vm)
{
  vm.set_clu_log(clu_log_enabled_cb, clu_log_append_cb, clu_log_push_cb);
}

} // namespace grenton::internal

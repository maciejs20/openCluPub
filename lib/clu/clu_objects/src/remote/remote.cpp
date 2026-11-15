// RemoteClu class (class id 1): `CLUx:execute(0, body)` sends a Lua call to another CLU and waits for the reply
// for the CLU session life (410 ms for a read, 10 ms for any other call, clu_env::remote_session_ms; an empty resp:
// body ends it at the next pass); then OnNoResponse and "error".  The constructor adds the CLU address to the QoS
// peer list when the CLU QoS is 1 (FUN_000c44f6); the list grows on demand and is freed at every script load.  A
// call not sent or not answered is also reported to the host (note_remote_failed, SmartPanel red frame) without
// changing the Lua result.  Runs on the task that runs Lua.  The session numbers, session life and constants are
// the shared core (remote_call.h).
// <climits> before lua.hpp: on the ESP <limits.h> has no LLONG_MAX, which Lua 5.3 needs.
#include <climits>

#include "lua.hpp"

#include "remote/remote.h"

#include "class_catalog.h"
#include "clu_number.h"
#include "clu/clu.h"
#include "clu_env.h"
#include "remote_call.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace clu_objects::remote
{
namespace
{

namespace call = grenton::runtime::remote_call;

// Entries the QoS peer list grows by.
constexpr std::size_t kPeerChunk = 4;

// QoS peers in creation order (heap, grown in chunks); emptied by reset_peers().  Grenton task only.
std::uint32_t *s_peers = nullptr;
std::size_t s_peer_count = 0;
std::size_t s_peer_cap = 0;

// Appends `ip` to the QoS peer list; a failed growth leaves the list as it was (that object gets no link, its calls
// go by UDP).
void add_peer(std::uint32_t ip)
{
  if (s_peer_count == s_peer_cap)
  {
    const std::size_t cap = s_peer_cap + kPeerChunk;
    void *grown = std::realloc(s_peers, cap * sizeof(std::uint32_t));
    if (grown == nullptr)
    {
      return;
    }
    s_peers = static_cast<std::uint32_t *>(grown);
    s_peer_cap = cap;
  }
  s_peers[s_peer_count] = ip;
  s_peer_count += 1;
}

// Reset hook (every script load): the RemoteClu objects of the old script are gone, so is the peer list.
void reset_peers()
{
  std::free(s_peers);
  s_peers = nullptr;
  s_peer_count = 0;
  s_peer_cap = 0;
}

// Pushes the reply text of the other CLU as a Lua value: "true"/"false" as booleans, "nil" as nil, a
// number as a number, anything else as a string.
void push_result(lua_State *state, const char *text)
{
  if (std::strcmp(text, "false") == 0)
  {
    lua_pushboolean(state, 0);
    return;
  }
  if (std::strcmp(text, "true") == 0)
  {
    lua_pushboolean(state, 1);
    return;
  }
  if (std::strcmp(text, "nil") == 0)
  {
    lua_pushnil(state);
    return;
  }
  if (lua_stringtonumber(state, text) == 0)
  {
    lua_pushstring(state, text);
  }
}

// Continuation of execute() after the yield: pushes the reply of the other CLU and releases it, or raises
// OnNoResponse and returns "error" when none came in time.  An empty body ends the session without a reply
// (UDPs_GetSessionMessage_unsafe dump 362020-362078 marks it dead and returns length 0, which
// l_remote_clu_call_cont dump 276119-276145 reads as "still waiting"; 5.15.24 N:112398-112450): the body waits one
// more pass under session 0, which no resp: matches, and then takes the OnNoResponse path.
int remote_cont(lua_State *state, int, lua_KContext)
{
  const auto session = static_cast<std::uint32_t>(luaL_checkinteger(state, 4));
  const char *text = grenton::runtime::remote_reply(state, session);
  if (text != nullptr && *text == '\0')
  {
    grenton::runtime::release_remote_reply(state, session);
    grenton::runtime::park_remote(state, 0, grenton::runtime::self_slot(state), grenton::runtime::host_now(state));
    return lua_yieldk(state, 0, 0, &remote_cont);
  }
  if (text == nullptr)
  {
    grenton::runtime::note_remote_failed(state);
    grenton::runtime::raise_event(state, grenton::runtime::self_slot(state), call::kOnNoResponse);
    lua_pushstring(state, call::kErrorText);
    return 1;
  }
  push_result(state, text);
  grenton::runtime::release_remote_reply(state, session);
  return 1;
}

// Constructor hook: stores the IP address (argument 3 of OBJECT:new) in the object slot and, while the CLU QoS is 1,
// adds it to the QoS peer list (FUN_000c44f6).
void construct(lua_State *state, int slot)
{
  const auto ip = grenton::runtime::clu_d2uiz(luaL_checknumber(state, 3));
  grenton::runtime::set_slot_address(state, slot, ip);
  if (clu_objects::clu::qos() != 0)
  {
    add_peer(ip);
  }
}

// execute(method, ...) of a RemoteClu object: method 0 sends a Lua call to the other CLU and, inside a
// coroutine, yields until the reply (outside one it returns nil at once, F-33); "error" when the send
// fails.  Other methods return nil.
int execute(lua_State *state)
{
  const int method = static_cast<int>(luaL_checkinteger(state, 2));
  if (method != call::kExecuteMethod)
  {
    lua_pushnil(state);
    return 1;
  }
  const char *body = luaL_checkstring(state, 3);
  const int slot = grenton::runtime::self_slot(state);
  const std::uint32_t ip = grenton::runtime::slot_address(state, slot);
  const std::uint32_t session = grenton::runtime::issue_remote_session(state);
  if (!grenton::runtime::dispatch_remote(state, ip, session, body))
  {
    grenton::runtime::note_remote_failed(state);
    lua_pushstring(state, call::kErrorText);
    return 1;
  }
  // Outside a coroutine the CLU sends and returns nil (F-33).
  if (!lua_isyieldable(state))
  {
    lua_pushnil(state);
    return 1;
  }
  const std::uint32_t deadline = grenton::runtime::host_now(state) + call::session_ms(body);
  grenton::runtime::park_remote(state, session, slot, deadline);
  lua_pushinteger(state, static_cast<lua_Integer>(session));
  return lua_yieldk(state, 0, 0, &remote_cont);
}

} // namespace

// Registers the RemoteClu class (class id 1) and the reset hook of the QoS peer list; true on success.
bool register_plugin()
{
  const grenton::runtime::ClassPlugin plugin{
      .class_id = call::kClass,
      .name = "RemoteClu",
      .execute = &execute,
      .construct = &construct,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_reset(&reset_peers);
}

// Number of QoS peers since the last script load.
std::size_t qos_peer_count()
{
  return s_peer_count;
}

// Address of QoS peer `index`, 0 past the end.
std::uint32_t qos_peer(std::size_t index)
{
  return index < s_peer_count ? s_peers[index] : 0u;
}

} // namespace clu_objects::remote

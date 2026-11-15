// Storage object (class 44) of the Lua runtime (pure logic), like CLU 5.15.24 (see storage.h): the Lua side of the
// user store of clu_engine_core storage_store.h (boxes, registered features, budget, snapshot; shared with the static
// engine): the methods Set / Get / Delete / Erase / RegisterFeature / RegisterObjectFeature with their events and
// results, the global of a registered feature restored from its box, the poll of 25 features per CLU poll tick with
// the overflow telnet lines, and the properties 0 Keys and 1 UsedSpace.  The store's blocks come from the object
// table allocator (PSRAM on the board).  Only from the task that owns the Lua state.

#include <climits>

#include "lua.hpp"

#include "storage/storage.h"

#include "class_catalog.h"
#include "clu_number.h"
#include "object_table.h"
#include "storage_space.h"
#include "storage_store.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace clu_objects::storage
{
namespace
{

namespace store = grenton::runtime::storage_store;
namespace space = grenton::runtime::storage_space;

// Storage events (lua_cmd_system_event in lStorage_SetValue / DeleteValue / EraseStorage): 0 OnChange, 1 OnNotStored.
constexpr int kEventOnChange = 0;
constexpr int kEventNotStored = 1;
// Block name of a RegisterObjectFeature key on the memory page.
constexpr const char *kFeatureBlock = "storage_feature";

// Properties of lStorage_Properties (dump table; 5.15.24 IMG 0x22610): 0 Keys, 1 UsedSpace (read only), the table of
// the shared core storage_space.h (the class has no OM XML).
constexpr const grenton::gen::XmlFeature (&kFeatures)[2] = space::kFeatures;
constexpr int kPropKeys = space::kPropKeys;
constexpr int kPropUsedSpace = space::kPropUsedSpace;

// Pushes the value of `box` like lStorage_GetValue (a text up to its first NUL).
void push_box(lua_State *state, const store::Box &box)
{
  switch (box.kind)
  {
  case store::kKindBool:
    lua_pushboolean(state, box.value()[0] != 0 ? 1 : 0);
    return;
  case store::kKindText:
    lua_pushstring(state, reinterpret_cast<const char *>(box.value()));
    return;
  case store::kKindNumber:
  {
    double number = 0;
    std::memcpy(&number, box.value(), sizeof number);
    lua_pushnumber(state, number);
    return;
  }
  case store::kKindInteger:
  {
    std::int64_t integer = 0;
    std::memcpy(&integer, box.value(), sizeof integer);
    lua_pushinteger(state, static_cast<lua_Integer>(integer));
    return;
  }
  default:
    lua_pushnil(state);
    return;
  }
}

// A value read from Lua with its CLU type byte and bytes (an 8-byte number, a 1-byte bool or the text).
struct Value
{
  std::uint8_t kind = store::kKindNone;
  std::size_t len = 0;
  const void *data = nullptr;
  std::uint8_t flag = 0;
  double number = 0;
  std::int64_t integer = 0;

  // Default state: kind none, no data. Not copyable: `data` may point at the own members.
  Value() = default;
  Value(const Value &) = delete;
  Value &operator=(const Value &) = delete;
};

// Reads the value at `index` like lStorage_SetValue / the type function FUN_000aa13c: boolean, number (integer or
// float) or string (its Lua length; `text_strlen` uses strlen like Set); anything else is kind none. Fills the
// caller's default-constructed `v` in place, so `v.data` stays valid while `v` lives.
void read_value(lua_State *state, int index, bool text_strlen, Value &v)
{
  switch (lua_type(state, index))
  {
  case LUA_TBOOLEAN:
    v.kind = store::kKindBool;
    v.flag = lua_toboolean(state, index) != 0 ? 1 : 0;
    v.data = &v.flag;
    v.len = 1;
    break;
  case LUA_TNUMBER:
    if (lua_isinteger(state, index) != 0)
    {
      v.kind = store::kKindInteger;
      v.integer = static_cast<std::int64_t>(lua_tointeger(state, index));
      v.data = &v.integer;
    }
    else
    {
      v.kind = store::kKindNumber;
      v.number = static_cast<double>(lua_tonumber(state, index));
      v.data = &v.number;
    }
    v.len = 8;
    break;
  case LUA_TSTRING:
  {
    std::size_t len = 0;
    const char *text = lua_tolstring(state, index, &len);
    v.kind = store::kKindText;
    v.data = text;
    v.len = text_strlen ? std::strlen(text) : len;
    break;
  }
  default:
    break;
  }
}

// lStorage_SetLuaValue: when the global `key` is not nil it gets the stored value of `box`.
void restore_global(lua_State *state, const char *key, const store::Box &box)
{
  const int top = lua_gettop(state);
  if (lua_getglobal(state, key) != LUA_TNIL && box.kind <= store::kKindInteger)
  {
    push_box(state, box);
    lua_setglobal(state, key);
  }
  lua_settop(state, top);
}

// FUN_000c8d10: a global `key` of type boolean, number or string is registered (storage_store register_key) and a
// stored value goes back into the global first; any other type registers nothing.
void register_key(lua_State *state, const char *key)
{
  const int top = lua_gettop(state);
  lua_getglobal(state, key);
  Value v;
  read_value(state, -1, false, v);
  lua_settop(state, top);
  if (v.kind == store::kKindNone)
  {
    return;
  }
  const store::Box *box = store::register_key(key);
  if (box != nullptr)
  {
    restore_global(state, key, *box);
  }
}

// Reader of the poll (storage_store ValueOf): the global of the feature read like lStorage_SetValue (ud: the Lua
// state and the Value whose members the data points to).  A text stays alive through its global.
struct PollRead
{
  lua_State *state = nullptr;
  Value v;
};

// ValueOf over the globals of the Lua state.
void global_value(void *ud, const char *key, store::FeatureValue &out)
{
  auto *r = static_cast<PollRead *>(ud);
  lua_getglobal(r->state, key);
  r->v.kind = store::kKindNone;
  read_value(r->state, -1, false, r->v);
  lua_pop(r->state, 1);
  out.kind = r->v.kind;
  out.data = r->v.data;
  out.len = r->v.len;
}

// The telnet lines of a poll round (storage_store overflow_step).
void report_overflow(lua_State *state, bool overflow)
{
  const store::OverflowLines lines = store::overflow_step(overflow, grenton::runtime::telnet_logging_on(state));
  if (lines.clu)
  {
    grenton::runtime::telnet_log_text(state, grenton::runtime::TelnetKind::Clu, -1, store::kOverflowLine);
  }
  if (lines.gone)
  {
    grenton::runtime::telnet_log_text(state, grenton::runtime::TelnetKind::Developer, 4, store::kOverflowGoneLine);
  }
}

// lStorage_handlePollingTickEvent / FUN_000c8e1c: one poll round of the shared store over the Lua globals.  The CLU
// never polls again once the group index reaches count / 25 for an exact multiple of 25 (hypothesis); the panel
// wraps to the first group instead (operator NEW-3 2026-10-14, A-entry).
void poll(lua_State *state)
{
  if (store::feature_count() == 0)
  {
    return;
  }
  PollRead r;
  r.state = state;
  report_overflow(state, store::poll_round(&global_value, &r));
}

// Method 0 Set(key, value) (lStorage_SetValue): a key that is not a string or a value that is not a boolean, number
// or string answers nil without an event; otherwise the result of Storage_AddKey raises OnChange (>= 0) or
// OnNotStored (-1); a key too long raises nothing.  Answers nil.
int set_value(lua_State *state)
{
  if (lua_type(state, 3) != LUA_TSTRING)
  {
    lua_pushnil(state);
    return 1;
  }
  Value v;
  read_value(state, 4, true, v);
  if (v.kind == store::kKindNone)
  {
    lua_pushnil(state);
    return 1;
  }
  const int added = store::add_key(lua_tostring(state, 3), v.kind, v.data, v.len);
  const SetResult result = added >= 0 ? SetResult::Stored
                                      : (added == store::kAddFailed ? SetResult::NotStored : SetResult::Refused);
  const int event = set_event(result);
  if (event >= 0)
  {
    grenton::runtime::raise_event(state, grenton::runtime::self_slot(state), event);
  }
  lua_pushnil(state);
  return 1;
}

// Method 1 Get(key) (lStorage_GetValue): luaL_checklstring of the key (a Lua error for other types), the stored
// value or nil.
int get_value(lua_State *state)
{
  const char *key = luaL_checklstring(state, 3, nullptr);
  const store::Box *box = store::find_box(key, std::strlen(key));
  if (box == nullptr)
  {
    lua_pushnil(state);
    return 1;
  }
  push_box(state, *box);
  return 1;
}

// Method 2 Delete(key) (lStorage_DeleteValue): luaL_checklstring of the key; a removed box raises OnChange, a
// missing one nothing.  Answers nil.
int delete_value(lua_State *state)
{
  const char *key = luaL_checklstring(state, 3, nullptr);
  if (store::remove_box(key, std::strlen(key)))
  {
    grenton::runtime::raise_event(state, grenton::runtime::self_slot(state), kEventOnChange);
  }
  lua_pushnil(state);
  return 1;
}

// Method 3 Erase(flag) (IMG 0xa9e96): luaL_checknumber; a non-zero flag formats the store (every box gone), raises
// OnChange and runs one poll round (lStorage_handlePollingTickEvent).  Answers nil.
int erase_storage(lua_State *state)
{
  if (luaL_checknumber(state, 3) != 0)
  {
    store::erase_boxes();
    grenton::runtime::raise_event(state, grenton::runtime::self_slot(state), kEventOnChange);
    poll(state);
  }
  lua_pushnil(state);
  return 1;
}

// Method 4 RegisterFeature(name) (lStorage_RegisterFeature): a string registers (register_key) and answers no
// value (it pushes nil but returns 0); any other argument answers nil.
int register_feature(lua_State *state)
{
  if (lua_type(state, 3) != LUA_TSTRING)
  {
    lua_pushnil(state);
    return 1;
  }
  register_key(state, lua_tostring(state, 3));
  lua_pushnil(state);
  return 0;
}

// Method 5 RegisterObjectFeature(name, index) (IMG 0xaa26c): name a string and index a number, else nil; the key is
// snprintf("%s:%d") of the name and the index converted with __aeabi_d2uiz but printed signed (dump 312350-312371,
// Z-846: -1 → "0", 1e10 → 4294967295 printed "-1") into strlen(name) + 3 bytes (so at most one character after the
// colon: "sw:-") and is registered like a global feature (the global "<name>:<c>" never exists in a
// normal project, so nothing is registered).  Answers no value.
int register_object_feature(lua_State *state)
{
  if (lua_type(state, 3) != LUA_TSTRING || lua_type(state, 4) != LUA_TNUMBER)
  {
    lua_pushnil(state);
    return 1;
  }
  const char *name = lua_tostring(state, 3);
  const auto index = static_cast<std::int32_t>(grenton::runtime::clu_d2uiz(luaL_checknumber(state, 4)));
  const std::size_t cap = std::strlen(name) + 3;
  auto *key = static_cast<char *>(object_table::allocate_zeroed(cap, kFeatureBlock));
  if (key == nullptr)
  {
    return 0;
  }
  std::snprintf(key, cap, "%s:%d", name, static_cast<int>(index));
  register_key(state, key);
  object_table::release(key);
  return 0;
}

// TextSink of the key list into a luaL_Buffer.
void add_to_buffer(void *ud, const char *text, std::size_t n)
{
  luaL_addlstring(static_cast<luaL_Buffer *>(ud), text, n);
}

// Property 0 Keys (__lStorage_PushKeysToStack): the key list text of the shared store.
int push_keys(lua_State *state)
{
  luaL_Buffer b;
  luaL_buffinit(state, &b);
  store::key_list(&add_to_buffer, &b);
  luaL_pushresult(&b);
  return 1;
}

// Getter of class 44: 0 Keys, 1 UsedSpace (a float number); a set of either answers nil.  -1 for other indexes.
int push_results(lua_State *state, int index)
{
  if (index == kPropKeys)
  {
    return push_keys(state);
  }
  if (index == kPropUsedSpace)
  {
    lua_pushnumber(state, static_cast<lua_Number>(used_space_percent(gfs_used_bytes(), store::budget())));
    return 1;
  }
  return -1;
}

// Setter of class 44: both properties are read only; a set of Keys answers the key list like its get (lStorage_Keys
// ignores the direction, dump 311609 → 311558-311598, Z-846), a set of UsedSpace answers nil.
int write_results(lua_State *state, int index)
{
  if (index == kPropKeys)
  {
    return push_keys(state);
  }
  if (index != kPropUsedSpace)
  {
    return -1;
  }
  lua_pushnil(state);
  return 1;
}

// execute callback of class 44: dispatches the method number (argument 2).
int execute(lua_State *state)
{
  switch (static_cast<int>(luaL_checkinteger(state, 2)))
  {
  case 0:
    return set_value(state);
  case 1:
    return get_value(state);
  case 2:
    return delete_value(state);
  case 3:
    return erase_storage(state);
  case 4:
    return register_feature(state);
  case 5:
    return register_object_feature(state);
  default:
    lua_pushnil(state);
    return 1;
  }
}

} // namespace

// Event of a Set result as lStorage_SetValue raises it: ret >= 0 → OnChange, -1 → OnNotStored, any other → none.
int set_event(SetResult result)
{
  switch (result)
  {
  case SetResult::Stored:
    return kEventOnChange;
  case SetResult::NotStored:
    return kEventNotStored;
  case SetResult::Refused:
    break;
  }
  return -1;
}

// Registers class 44 and its poll tick in the class catalog; the shared store takes its blocks from the object
// table allocator from now on.
bool register_plugin()
{
  store::set_allocator(&object_table::allocate_block, &object_table::release_block);
  const grenton::runtime::ClassPlugin plugin{
      .class_id = 44,
      .name = "Storage",
      .features = kFeatures,
      .feature_count = sizeof kFeatures / sizeof kFeatures[0],
      .write_results = &write_results,
      .execute = &execute,
      .push_results = &push_results,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_poll_tick(&poll);
}

// Sets the byte budget (0 = none).
void set_budget(std::size_t bytes)
{
  store::set_budget(bytes);
}

// Bytes of the boxes.
std::size_t used_bytes()
{
  return store::used_bytes();
}

// GFS usedSpace of the boxes (shared store).
std::size_t gfs_used_bytes()
{
  return store::gfs_used_bytes();
}

// Storage_CheckFreeSpacePercent through the shared core (storage_space.h).
std::uint32_t used_space_percent(std::size_t used, std::size_t total)
{
  return space::used_space_percent(used, total);
}

// Frees every box and feature.
void clear()
{
  store::clear();
}

// Changed since the last saved snapshot.
bool is_dirty()
{
  return store::is_dirty();
}

// Marks the last snapshot as saved.
void note_snapshot_saved()
{
  store::note_snapshot_saved();
}

// Writes every box and the CRC (shared store).
bool write_snapshot(WriteFn write, void *ud)
{
  return store::write_snapshot(write, ud);
}

// Reads a binary snapshot (shared store).
LoadResult load_snapshot(ReadFn read, void *ud, std::size_t size)
{
  return store::load_snapshot(read, ud, size);
}

// Letters of the old text lines.
bool is_text_snapshot(std::uint8_t first)
{
  return store::is_text_snapshot(first);
}

// Parses the old text snapshot (shared store).
bool load_text_snapshot(const char *text, std::size_t size)
{
  return store::load_text_snapshot(text, size);
}

} // namespace clu_objects::storage

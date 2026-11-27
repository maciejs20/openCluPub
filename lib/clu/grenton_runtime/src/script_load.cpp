// The Lua object model of the Vm: OBJECT:new, the stub metatable (get / set / execute / add_event), the SYSTEM,
// OBJECT, log and global libraries, SYSTEM functions (Init, Loop, Wait, clients, fetchValues), client reports, the
// timer step with the OnInit step, and the slot access functions used by class plugins.  Starting a project from
// its files is in script_files.cpp, the event queue in event_queue.cpp.  Runs on the grenton task only.

#include "req_eval.h"

#include "clu_env.h"
#include "clu_model.h"
#include "clu_number.h"
#include "clu_status.h"
#include "readable_result.h"
#include "readable_value.h"
#include "vm_internal.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <new>

#include "ms_clock.h"

namespace grenton::runtime
{

namespace
{

constexpr const char *kStubMeta = "clu.stub";
// Argument of OnInit (on_lua_timer_init: `uint_32 val = 3456`, US:12846-12853).
constexpr std::int64_t kOnInitArg = clu_object::kOnInitArg;

// Plugin serving a new object of `class_id`: the registered one, or the table its variant picks from the
// OBJECT:new arguments on the stack (register_variant).  nullptr for an unknown class.
const ClassPlugin *choose_plugin(lua_State *state, int class_id)
{
  const ClassPlugin *plugin = find_class(class_id);
  const ClassPlugin *(*const variant)(lua_State *) = find_variant(class_id);
  if (variant != nullptr)
  {
    const ClassPlugin *chosen = variant(state);
    if (chosen != nullptr)
    {
      plugin = chosen;
    }
  }
  return plugin;
}

// True when `plugin` serves the object for real (any callback, or accept() says it is in the installation);
// false = the object is a stub (D-18).  Called after construct, with the OBJECT:new arguments on the stack.
bool is_real_plugin(lua_State *state, const ClassPlugin *plugin)
{
  if (plugin == nullptr)
  {
    return false;
  }
  if (plugin->execute != nullptr || plugin->read != nullptr || plugin->write != nullptr || plugin->push != nullptr ||
      plugin->seed != nullptr)
  {
    return true;
  }
  return plugin->accept != nullptr && plugin->accept(state);
}

// OBJECT.equal(a, b) / a:equal(b) exactly as lBaseClass_Equal (dump:271773-271810, F-90): both pointers
// are read from argument 1 (`lua_touserdata(L, 1)` twice), so the answer is always true - the CLU's bug,
// kept on purpose (D-28).  Never raises: lua_touserdata gives NULL for a non-userdata on both reads.
int object_equal(lua_State *state)
{
  const void *one = lua_touserdata(state, 1);
  const void *two = lua_touserdata(state, 1);
  lua_pushboolean(state, one == two ? 1 : 0);
  return 1;
}

// __tostring of an object: "userdata: <address>", the same text as tostring() of the sender light userdata of its
// events (F-72): written by Lua's own "%p", so the address has the CLU form of the Lua build (bare hex, Z-589).
int object_tostring(lua_State *state)
{
  lua_pushfstring(state, "userdata: %p", lua_touserdata(state, 1));
  return 1;
}

struct StubBody
{
  int class_id;
  int slot;
};

// Pushes a host-computed live value. Returns false (nothing pushed) for LiveKind::Absent.
bool push_live(lua_State *state, const LiveValue &live)
{
  switch (live.kind)
  {
  case LiveKind::Nil:
    lua_pushnil(state);
    return true;
  case LiveKind::Int:
    lua_pushinteger(state, static_cast<lua_Integer>(live.integer));
    return true;
  case LiveKind::Number:
    lua_pushnumber(state, live.number);
    return true;
  case LiveKind::Bool:
    lua_pushboolean(state, live.flag ? 1 : 0);
    return true;
  case LiveKind::Text:
    lua_pushstring(state, live.text);
    return true;
  case LiveKind::Absent:
    return false;
  }
  return false;
}

// True when feature `f` of an XML table holds text (value type "str").
bool is_text_feature(const grenton::gen::XmlFeature &f)
{
  return f.value_type != nullptr && std::strcmp(f.value_type, "str") == 0;
}

} // namespace

// Allocates and seeds the feature cells of a slot from its class table.  Sets slot.io when
// the class has an XML table; classes without one stay stubs.
void Vm::init_slot_features(StubSlot &slot)
{
  slot.io = false;
  const ClassPlugin *plugin = slot.plugin;
  if (plugin == nullptr || plugin->features == nullptr || plugin->feature_count == 0)
  {
    return;
  }
  const grenton::gen::XmlFeature *features = plugin->features;
  const std::size_t count = plugin->feature_count;
  int max_index = -1;
  for (std::size_t i = 0; i < count; ++i)
  {
    if (features[i].index > max_index)
    {
      max_index = features[i].index;
    }
  }
  if (max_index < 0 || max_index >= kFeatCap)
  {
    return;
  }
  // One block per object: the cells, then kFeatureTextCap bytes for each string feature (no text for numbers).
  std::size_t texts = 0;
  for (std::size_t i = 0; i < count; ++i)
  {
    texts += is_text_feature(features[i]) ? 1 : 0;
  }
  const std::size_t cells_bytes = static_cast<std::size_t>(max_index + 1) * sizeof(FeatureCell);
  const std::size_t bytes = cells_bytes + texts * kFeatureTextCap;
  slot.feat = static_cast<FeatureCell *>(allocate_object_block(bytes, "feature cells"));
  if (slot.feat == nullptr)
  {
    return;
  }
  slot.feat_cap = static_cast<std::uint8_t>(max_index + 1);
  slot.feat_bytes = static_cast<std::uint16_t>(bytes);
  slot.io = true;
  std::size_t next_text = 0;
  for (std::size_t i = 0; i < count; ++i)
  {
    const int index = features[i].index;
    FeatureCell &feat = slot.feat[index];
    feat.used = true;
    feat.writable = features[i].can_set;
    feat.is_int = true;
    feat.number = 0;
    if (is_text_feature(features[i]))
    {
      feat.is_str = true;
      feat.is_int = false;
      // A duplicate index of the same table keeps the text it already has.
      if (feat.text_offset == 0)
      {
        const std::size_t at = cells_bytes + next_text * kFeatureTextCap;
        feat.text_offset = static_cast<std::uint16_t>(at - static_cast<std::size_t>(index) * sizeof(FeatureCell));
        next_text += 1;
      }
    }
    else if (features[i].value_type != nullptr && std::strcmp(features[i].value_type, "confirmation") == 0)
    {
      feat.is_bool = true;
      feat.is_int = false;
    }
    if (plugin->seed != nullptr)
    {
      plugin->seed(feat, index);
    }
  }
}

// Pushes one stored feature in its Lua type (text, bool, integer or float).  Returns false
// when the cell is unused.
bool Vm::push_feature(lua_State *state, const FeatureCell &feat)
{
  if (!feat.used)
  {
    return false;
  }
  if (feat.is_str)
  {
    lua_pushstring(state, feat.text());
  }
  else if (feat.is_bool)
  {
    lua_pushboolean(state, feat.number != 0);
  }
  else if (feat.is_int)
  {
    lua_pushinteger(state, static_cast<lua_Integer>(feat.number));
  }
  else
  {
    lua_pushnumber(state, feat.number);
  }
  return true;
}

// Frees the feature cells and event lists of all slots and unreferences their callbacks.
void Vm::release_features()
{
  for (int i = 0; i < object_count_; ++i)
  {
    release_object_block(stubs_[i].feat, stubs_[i].feat_bytes);
    stubs_[i].feat = nullptr;
    stubs_[i].feat_cap = 0;
    stubs_[i].feat_bytes = 0;
    EventList *events = stubs_[i].events;
    if (events != nullptr)
    {
      for (int v = 0; v < clu_env::kEventVectors; ++v)
      {
        // The registry references exist only while the state is open; the blocks are the host allocator's.
        for (int n = 0; state_ != nullptr && n < events->n[v]; ++n)
        {
          luaL_unref(state_, LUA_REGISTRYINDEX, events->refs[v][n]);
        }
        release_object_block(events->refs[v], sizeof(int) * clu_env::kRefsPerEvent);
      }
      events->~EventList();
      release_object_block(events, sizeof(EventList));
    }
    stubs_[i].events = nullptr;
    stubs_[i].counting = false;
  }
}

// Sets the firmware text and the uptime / epoch sources shown by the CLU object.
void Vm::set_runtime(const char *firmware, std::uint32_t (*uptime_s)(), std::int64_t (*epoch)())
{
  firmware_[0] = '\0';
  if (firmware != nullptr)
  {
    std::snprintf(firmware_, sizeof firmware_, "%s", firmware);
  }
  uptime_s_ = uptime_s;
  epoch_ = epoch;
}

// Sets the host clock and sleep functions and the cap on one SYSTEM:Wait (0 = 2000 ms).
void Vm::set_host(std::uint32_t (*now_ms)(), void (*sleep_ms)(std::uint32_t), std::uint32_t wait_cap_ms)
{
  clock_ms_ = now_ms;
  sleep_ms_ = sleep_ms;
  wait_cap_ms_ = wait_cap_ms == 0 ? 2000 : wait_cap_ms;
}

// Sets the function that applies SetDateTime to the system clock.
void Vm::set_time_adjust(void (*set_unix)(std::int64_t))
{
  set_unix_ = set_unix;
}

// Applies a Unix time through the host function, when the host gave one.
void apply_unix_time(lua_State *state, std::int64_t unix_s)
{
  auto *vm = vm_of(state);
  if (vm != nullptr && vm->set_unix_ != nullptr)
  {
    vm->set_unix_(unix_s);
  }
}

// Local wall clock (saturated to uint32 like the CLU) -> UTC through mktime -> apply_unix_time(); false when the
// stamp cannot be split or mktime refuses it.
bool apply_local_wall_time(lua_State *state, double wall)
{
  std::int64_t utc = 0;
  if (!clu_objects::clu::local_wall_to_utc(wall, utc))
  {
    return false;
  }
  apply_unix_time(state, utc);
  return true;
}

// Copies the current NTP server and time zone shown by the CLU object.
void Vm::set_time_values(const char *ntp_server, std::uint32_t time_zone)
{
  std::snprintf(ntp_server_, sizeof ntp_server_, "%s", ntp_server != nullptr ? ntp_server : "");
  time_zone_ = time_zone;
}

// Sets the function that stores NTP server / time zone changes in openClu's settings.
void Vm::set_time_config(bool (*store)(const char *ntp_server, std::int64_t time_zone))
{
  store_time_ = store;
}

// Jak CLU: nowa wartość działa od razu, więc get zaraz po set już ją widzi.
// Bez gospodarza (test bez ustawień) wartość zostaje tylko w Vm, jak w RAM CLU.
bool store_time_config(lua_State *state, const char *ntp_server, std::int64_t time_zone)
{
  auto *vm = vm_of(state);
  if (vm == nullptr || (vm->store_time_ != nullptr && !vm->store_time_(ntp_server, time_zone)))
  {
    return false;
  }
  if (ntp_server != nullptr)
  {
    std::snprintf(vm->ntp_server_, sizeof vm->ntp_server_, "%s", ntp_server);
  }
  if (time_zone >= 0)
  {
    vm->time_zone_ = static_cast<std::uint32_t>(time_zone);
  }
  return true;
}

// Sets the run limit of one coroutine resume without an outer deadline (0 = 2000 ms, D-10).
void Vm::set_slice_limit(std::uint32_t slice_ms)
{
  slice_ms_ = slice_ms == 0 ? 2000 : slice_ms;
}

// Sets the telnet log queue and passes it the current user and developer levels.
void Vm::set_telnet(telnetlog::Queue *queue)
{
  telnet_queue_ = queue;
  if (telnet_queue_ != nullptr)
  {
    telnet_queue_->set_user_level(telnet_level_);
    telnet_queue_->set_dev_level(telnet_dev_level_);
  }
}

// Sets the function that prints script log lines to the console.
void Vm::set_console(void (*console)(const char *))
{
  console_ = console;
}

// Sets the functions that back the CLU log a:\LOG.TXT (LOGS.ON check, append, push of the text).
void Vm::set_clu_log(bool (*enabled)(), bool (*append)(const char *, std::size_t), bool (*push)(lua_State *))
{
  clu_log_enabled_ = enabled;
  clu_log_append_ = append;
  clu_log_push_ = push;
}

// Number of events dropped because no free coroutine was available.
int Vm::dropped_events() const
{
  return dropped_events_;
}

// Number of coroutines aborted by the slice limit (D-10); req: jobs are not counted here.
std::uint32_t Vm::slice_timeouts() const
{
  return slice_timeouts_;
}

// Lua error text of the last coroutine aborted by the slice limit; "" before the first.
const char *Vm::last_slice_timeout() const
{
  return slice_detail_;
}

// True when a SYSTEM:Wait was shortened to the host cap.
bool Vm::wait_shortened() const
{
  return wait_shortened_;
}

// True when the last load_scripts finished without error.
bool Vm::scripts_loaded() const
{
  return scripts_loaded_;
}

// True once the scripts are loaded and ONINIT_CFM unblocked the timers (clu_ctx.is_ready, F-43); in emergency mode
// only more than 3000 ms after the emergency start, as l_local_clu_is_ready (clu_object::clu_is_ready).
bool Vm::ready() const
{
  const std::uint32_t now = clock_ms_ != nullptr ? clock_ms_() : emergency_at_;
  return clu_object::clu_is_ready(emergency_, now, emergency_at_, scripts_loaded_ && !timers_blocked_);
}

// True when the VM is running the emergency script (load_scripts failed, dump:445532).
bool Vm::emergency() const
{
  return emergency_;
}

// True when the emergency script itself failed (State 4, dump:445698).
bool Vm::panic() const
{
  return panic_;
}

// Number of objects that were used as stubs (classes without a plugin).
int Vm::stub_count() const
{
  return stub_count_;
}

// Slots in use since the last load.
int Vm::object_count() const
{
  return object_count_;
}

// Highest slot count of any load since the Vm was made.
int Vm::object_peak() const
{
  return object_peak_;
}

// Classes 0 (CLU), 1 (remote CLU) and 2 (module) keep an IP address or the module's own SN in the
// address, so only higher classes with a module SN are elements.
bool Vm::element_at(int index, int &class_id, std::uint32_t &sn, std::uint8_t &number, const char *&symbol) const
{
  if (index < 0 || index >= object_count_)
  {
    return false;
  }
  const StubSlot &slot = stubs_[index];
  if (slot.class_id <= kModuleClass || slot.address == 0)
  {
    return false;
  }
  class_id = slot.class_id;
  sn = slot.address;
  number = slot.number;
  symbol = slot.name;
  return true;
}

// Copies the class, address and symbol of slot `index`.
bool Vm::object_at(int index, int &class_id, std::uint32_t &address, const char *&symbol) const
{
  if (index < 0 || index >= object_count_)
  {
    return false;
  }
  const StubSlot &slot = stubs_[index];
  class_id = slot.class_id;
  address = slot.address;
  symbol = slot.name;
  return true;
}

// Points at the slot record and copies the userdata pointer kept by object_new.
bool Vm::object_ptrs(int index, const void *&slot, const void *&lua) const
{
  if (index < 0 || index >= object_count_)
  {
    return false;
  }
  slot = &stubs_[index];
  lua = stubs_[index].lua_addr;
  return true;
}

// Lua method obj:get(index).  Reads from the class plugin (push / read) or the stored
// feature cell; objects without an XML table count as stub uses and return nil.
int Vm::stub_get(lua_State *state)
{
  const auto *body = static_cast<const StubBody *>(luaL_checkudata(state, 1, kStubMeta));
  Vm *vm = vm_of(state);
  // lBaseClass_Get takes the index as (uint8)luaL_checkinteger (dump:271567-271650): get(257) is get(1) (Z-209).
  const int index = static_cast<int>(clu_env::index_byte(luaL_checkinteger(state, 2)));
  if (vm != nullptr && body->slot >= 0 && body->slot < vm->object_count_ && vm->stubs_[body->slot].io)
  {
    const StubSlot &slot = vm->stubs_[body->slot];
    const ClassPlugin *plugin = slot.plugin;
    if (plugin != nullptr)
    {
      if (plugin->push_results != nullptr)
      {
        const int results = plugin->push_results(state, index);
        if (results >= 0)
        {
          return results;
        }
      }
      if (plugin->push != nullptr && plugin->push(state, index))
      {
        return 1;
      }
      if (plugin->read != nullptr)
      {
        const HostClock clock{.firmware = vm->firmware_,
                              .uptime_s = vm->uptime_s_,
                              .epoch = vm->epoch_,
                              .ntp_server = vm->ntp_server_,
                              .time_zone = vm->time_zone_,
                              .telnet_level = vm->telnet_level_,
                              .telnet_dev_level = vm->telnet_dev_level_,
                              .emergency = vm->emergency_,
                              .panic = vm->panic_,
                              .module_missing = vm->missing_modules_ > 0};
        LiveValue live;
        plugin->read(index, clock, live);
        if (push_live(state, live))
        {
          return 1;
        }
      }
    }
    if (slot.feat != nullptr && index >= 0 && index < slot.feat_cap && push_feature(state, slot.feat[index]))
    {
      return 1;
    }
    lua_pushnil(state);
    return 1;
  }
  if (vm != nullptr)
  {
    vm->stub_uses_ += 1;
  }
  lua_pushnil(state);
  return 1;
}

namespace
{

// Writes argument 3 of obj:set(index, value) into the writable cell `feat` by its type: text from a
// string, a flag from a boolean or a number (non-zero = on), a number (integer kept as such) from a
// number.  A value of another type changes nothing.
void write_feature_cell(lua_State *state, FeatureCell &feat)
{
  if (feat.is_str && lua_isstring(state, 3))
  {
    feat.set_text(lua_tostring(state, 3));
  }
  else if (feat.is_bool && (lua_isboolean(state, 3) || lua_isnumber(state, 3)))
  {
    const bool on = lua_isboolean(state, 3) ? lua_toboolean(state, 3) != 0 : lua_tonumber(state, 3) != 0;
    feat.number = on ? 1 : 0;
  }
  else if (!feat.is_str && !feat.is_bool && lua_isnumber(state, 3))
  {
    feat.is_int = lua_isinteger(state, 3) != 0;
    feat.number = feat.is_int ? static_cast<double>(lua_tointeger(state, 3)) : lua_tonumber(state, 3);
  }
}

// Offers obj:set(index, value) to `plugin`: the number of results it left on the stack (write_results, or
// one nil after `write` took it), -1 when the plugin does not handle `index`.
int plugin_write(const ClassPlugin *plugin, lua_State *state, int index)
{
  if (plugin == nullptr)
  {
    return -1;
  }
  if (plugin->write_results != nullptr)
  {
    const int results = plugin->write_results(state, index);
    if (results >= 0)
    {
      return results;
    }
  }
  if (plugin->write != nullptr && plugin->write(state, index))
  {
    lua_pushnil(state);
    return 1;
  }
  return -1;
}

} // namespace

// Lua method obj:set(index, value).  The class plugin may take the write with its own results
// (write_results) or with nil (write); otherwise a writable feature cell is updated according to its
// type and nil is returned.
int Vm::stub_set(lua_State *state)
{
  const auto *body = static_cast<const StubBody *>(luaL_checkudata(state, 1, kStubMeta));
  Vm *vm = vm_of(state);
  // lBaseClass_Set takes the index as (uint8)luaL_checkinteger (dump:271651-271712): set(257, v) is set(1, v).
  const int index = static_cast<int>(clu_env::index_byte(luaL_checkinteger(state, 2)));
  if (vm != nullptr && body->slot >= 0 && body->slot < vm->object_count_ && vm->stubs_[body->slot].io)
  {
    StubSlot &slot = vm->stubs_[body->slot];
    const bool in_range = slot.feat != nullptr && index >= 0 && index < slot.feat_cap;
    const int results = plugin_write(slot.plugin, state, index);
    if (results >= 0)
    {
      return results;
    }
    if (in_range && slot.feat[index].used && slot.feat[index].writable)
    {
      write_feature_cell(state, slot.feat[index]);
    }
    lua_pushnil(state);
    return 1;
  }
  if (vm != nullptr)
  {
    vm->stub_uses_ += 1;
  }
  lua_pushnil(state);
  return 1;
}

// Lua method obj:execute(method, ...).  Delegated to the class plugin when it has one;
// otherwise a stub that counts the use and returns nil.
int Vm::stub_execute(lua_State *state)
{
  const auto *body = static_cast<const StubBody *>(luaL_checkudata(state, 1, kStubMeta));
  Vm *vm = vm_of(state);
  // lBaseClass_Execute takes the method as (uint8)luaL_checkinteger (dump:271713-271772): execute(256) is
  // execute(0) (Z-209).  The byte replaces argument 2, so every plugin reads the CLU method number.
  lua_pushinteger(state, static_cast<lua_Integer>(clu_env::index_byte(luaL_checkinteger(state, 2))));
  lua_replace(state, 2);
  if (vm != nullptr && body->slot >= 0 && body->slot < vm->object_count_)
  {
    const ClassPlugin *plugin = vm->stubs_[body->slot].plugin;
    if (plugin != nullptr && plugin->execute != nullptr)
    {
      return plugin->execute(state);
    }
  }
  const bool io = vm != nullptr && body->slot >= 0 && body->slot < vm->object_count_ && vm->stubs_[body->slot].io;
  if (vm != nullptr && !io)
  {
    vm->stub_uses_ += 1;
  }
  lua_pushnil(state);
  return 1;
}

// Lua obj:add_event(vector, function) and OBJECT.add_event(obj, vector, function), as
// lBaseClass_AddEventHandler (dump:271466-271560, F-90): argument 3 not a function -> nil, nothing kept;
// the low byte of the vector >= 16 -> nil; otherwise the callback takes the first free of the six places of
// that vector (a seventh is dropped) and the call returns nil.
int Vm::stub_add_event(lua_State *state)
{
  const auto *body = static_cast<const StubBody *>(luaL_checkudata(state, 1, kStubMeta));
  const auto raw = static_cast<std::int64_t>(luaL_checkinteger(state, 2));
  Vm *vm = vm_of(state);
  const bool io = vm != nullptr && body->slot >= 0 && body->slot < vm->object_count_ && vm->stubs_[body->slot].io;
  if (vm != nullptr && !io)
  {
    vm->stub_uses_ += 1;
  }
  std::uint8_t vector = 0;
  if (lua_type(state, 3) != LUA_TFUNCTION || !clu_env::event_vector(raw, vector) || vm == nullptr || body->slot < 0 ||
      body->slot >= vm->object_count_)
  {
    lua_pushnil(state);
    return 1;
  }
  StubSlot &slot = vm->stubs_[body->slot];
  if (slot.events == nullptr)
  {
    void *block = allocate_object_block(sizeof(EventList), "event list");
    slot.events = block != nullptr ? new (block) EventList() : nullptr;
  }
  EventList *events = slot.events;
  if (events != nullptr && events->refs[vector] == nullptr)
  {
    void *refs = allocate_object_block(sizeof(int) * clu_env::kRefsPerEvent, "event refs");
    events->refs[vector] = static_cast<int *>(refs);
  }
  if (events != nullptr && events->refs[vector] != nullptr && events->n[vector] < clu_env::kRefsPerEvent)
  {
    lua_pushvalue(state, 3);
    events->refs[vector][events->n[vector]] = luaL_ref(state, LUA_REGISTRYINDEX);
    events->n[vector] += 1;
  }
  lua_pushnil(state);
  return 1;
}

// Takes a slot of the CLU module pool chosen by the hardware type (argument 4 of OBJECT:new(2, ...), compared as a
// 64-bit integer like lBaseClass_createModule, dump:270213) for the running load.  False when that pool already
// holds as many module objects as the CLU has slots (F-91); the CLU then answers nil.  No bus check: the CLU
// makes the object for a module that is not on the bus too.
bool Vm::take_module_pool(lua_State *state)
{
  const std::uint64_t hw = lua_isnumber(state, 4) ? clu_d2ulz(lua_tonumber(state, 4)) : 0;
  const clu_env::ModulePool pool = clu_env::module_pool(hw);
  int &used = module_pool_used_[static_cast<int>(pool)];
  if (used >= clu_env::pool_capacity(pool))
  {
    return false;
  }
  used += 1;
  return true;
}

// Every object slot of the board taken: false (the caller answers nil like a full class pool, F-75; the dashboard
// shows the first one).  The slot table grows by a chunk when the next slot is past it; without memory the load fails
// with the Lua memory message (no return), like any allocation of the script that the heap refuses.
bool Vm::next_slot_ready(lua_State *state)
{
  if (object_count_ >= object_slots_)
  {
    note_slot_overflow(state);
    return false;
  }
  if (object_count_ >= slot_capacity_ && !grow_slots())
  {
    luaL_error(state, "not enough memory");
  }
  return true;
}

// Lua OBJECT:new(class, ...).  Takes the next slot, seeds its features, then lets the class
// plugin read the arguments (construct).  Unknown classes return nil.  A reused slot starts
// with no module SN or number.
int Vm::object_new(lua_State *state)
{
  // lBaseClass_New reads the class as `char c = luaL_checkinteger(L, 2)` (5.15.24 N:110043): only the low byte
  // counts, so OBJECT:new(262, ...) builds a Timer (class 6) and a negative number its low byte (N-2, 2026-10-14).
  const int class_id = static_cast<int>(clu_env::index_byte(luaL_checkinteger(state, 2)));
  Vm *vm = vm_of(state);
  // Unknown class (F-41): nil.
  const ClassPlugin *registered = find_class(class_id);
  if (registered == nullptr)
  {
    lua_pushnil(state);
    return 1;
  }
  // Checked before the class pools so a refused object takes no pool entry.
  if (vm != nullptr && !vm->next_slot_ready(state))
  {
    lua_pushnil(state);
    return 1;
  }
  // A module whose CLU pool is full (lBaseClass_createModule -> NULL, F-91): nil.
  if (class_id == kModuleClass && vm != nullptr && !vm->take_module_pool(state))
  {
    lua_pushnil(state);
    return 1;
  }
  // A virtual class whose pool of 64 is full (reserve) answers nil as well (l_base_class_create with a NULL
  // device, us:4273-4284); the dashboard counts it (R-1).
  if (registered->reserve != nullptr && !registered->reserve(state))
  {
    if (vm != nullptr)
    {
      vm->pool_full_ += 1;
    }
    lua_pushnil(state);
    return 1;
  }
  auto *body = static_cast<StubBody *>(lua_newuserdata(state, sizeof(StubBody)));
  body->class_id = class_id;
  body->slot = -1;
  if (vm != nullptr)
  {
    StubSlot &slot = vm->stubs_[vm->object_count_];
    slot.class_id = static_cast<std::uint8_t>(class_id);
    slot.counting = false;
    // A reused slot must not inherit the module SN or element number of an earlier script.
    slot.address = 0;
    slot.number = 0;
    // Store the Lua full-userdata address so spawn_fn can push it as sender light userdata
    // (tostring of light userdata with this address matches tostring of the global object, F-72).
    slot.lua_addr = body;
    slot.name[0] = '\0';
    const ClassPlugin *plugin = choose_plugin(state, class_id);
    slot.plugin = plugin;
    init_slot_features(slot);
    for (int i = lua_gettop(state); i >= 3; --i)
    {
      if (lua_type(state, i) == LUA_TSTRING)
      {
        std::snprintf(slot.name, sizeof slot.name, "%s", lua_tostring(state, i));
        break;
      }
    }
    body->slot = vm->object_count_;
    vm->object_count_ += 1;
    vm->object_peak_ = std::max(vm->object_peak_, vm->object_count_);
    // The object timers are stamped when om.lua creates the objects (lua_timer_every_tick at Init) and stay
    // blocked until the init confirmation; the first step after it catches up the whole time from here
    // (tick_timers N:143923).  Without a host clock the first unblocked advance() only arms the timers.
    if (!vm->tick_armed_ && vm->clock_ms_ != nullptr)
    {
      vm->tick_armed_ = true;
      vm->tick_at_ = vm->clock_ms_();
    }
    if (plugin != nullptr && plugin->construct != nullptr)
    {
      plugin->construct(state, body->slot);
    }
    if (!is_real_plugin(state, plugin))
    {
      vm->stub_count_ += 1;
    }
  }
  luaL_getmetatable(state, kStubMeta);
  lua_setmetatable(state, -2);
  return 1;
}

// Lua SYSTEM.Init() like l_system_init (US:12981-12992, 5.15.24 lua_system_init N:142606-142615): the first call
// checks a:\CONFIG.TXT (lSystem_ReadConfigTxt, N:141668-141716) and marks the state initialised; every call returns
// one nil.  OnInit is not run here: advance() queues it 100 ms after the start (on_lua_timer_init).  The TF-Bus
// wait of lSystem_InitTasks is not done (no TF-Bus; I-entry of 0.2.26).
int Vm::system_init(lua_State *state)
{
  Vm *vm = vm_of(state);
  if (vm != nullptr && vm->on_init_.note_system_init())
  {
    if (vm->config_exists_ != nullptr && !vm->config_exists_(vm->config_ud_) && vm->bad_main_ != nullptr)
    {
      vm->bad_main_(vm->config_ud_);
    }
  }
  lua_pushnil(state);
  return 1;
}

// Sets the SYSTEM.Init check of a:\CONFIG.TXT (see the header).
void Vm::set_config_check(bool (*config_exists)(void *), void (*bad_main)(void *), void *ud)
{
  config_exists_ = config_exists;
  bad_main_ = bad_main;
  config_ud_ = ud;
}

// Internal handler of ONINIT_CFM (lClientClass_OnInitConfirmation, dump:275417-275423): unblocks the timers; they
// catch up from their stamp at the next timer step.
void Vm::unblock_timers(lua_State *state, void *, const EventArgs &)
{
  if (Vm *vm = vm_of(state))
  {
    vm->timers_blocked_ = false;
  }
}

// OnInit step of advance(): once SYSTEM.Init ran and 100 ms passed since the start (process_init_delay before the
// blocked check, dump:358605-358622), queues OnInit (with {3456}) of every CLU object (class 0) and then
// the init confirmation (on_lua_timer_init, US:12846-12853), once per start.
void Vm::run_on_init(std::uint32_t now_ms)
{
  if (!on_init_.take_due(now_ms))
  {
    return;
  }
  // OnInit is event 0 of the local CLU (dump:374844) and event 1 of the GATE CLU object (its XML): the address
  // comes from the registered class-0 plugin.  OnTimer also has number 0, but of another class.
  const ClassPlugin *controller = find_class(0);
  const int on_init = controller != nullptr ? controller->on_init_event : 0;
  for (int i = 0; i < object_count_; ++i)
  {
    if (stubs_[i].class_id == 0)
    {
      call_event(state_, i, on_init, EventArgs::with_int(kOnInitArg));
    }
  }
  queue_internal(&Vm::unblock_timers, nullptr, EventArgs::with_int(kOnInitArg));
}

// Continuation of SYSTEM:Loop after the yield; nothing more to do.
int Vm::system_loop_cont(lua_State *, int, lua_KContext)
{
  return 0;
}

// Lua SYSTEM:Loop().  Collects garbage above the CLU threshold and hands one loop round
// back to the grenton task when running inside a coroutine.
int Vm::system_loop(lua_State *state)
{
  // Full collection above the CLU threshold (clu_env::gc_due, dump 377478-377493, Z-847).
  if (clu_env::gc_due(lua_gc(state, LUA_GCCOUNT, 0)))
  {
    lua_gc(state, LUA_GCCOLLECT, 0);
  }
  // Inside the main.lua coroutine one loop round goes back to the task (D-04); outside it the CLU returns at once.
  if (lua_isyieldable(state))
  {
    if (Vm *vm = vm_of(state))
    {
      vm->note_yield(1, 0, 0, -1);
    }
    return lua_yieldk(state, 0, 0, &Vm::system_loop_cont);
  }
  return 0;
}

// Continuation of SYSTEM:Wait: yields again until more than the timeout has passed.  Like l_system_wait_cont
// (dump 377326-377334, ann:156188-156199) it reads the timeout from stack index 1 and the start from index 2 with
// luaL_checkinteger: index 2 is the caller's second argument when there was one (a text raises a Lua error here, a
// number is taken as the start), else the stamp system_wait pushed.  The end test is strict like
// tickstamp_is_timeout (0x3deaa-0x3deae, Z-847).
int Vm::system_wait_cont(lua_State *state, int, lua_KContext)
{
  const auto timeout = static_cast<std::uint32_t>(luaL_checkinteger(state, 1));
  const auto start = static_cast<std::uint32_t>(luaL_checkinteger(state, 2));
  const Vm *vm = vm_of(state);
  const std::uint32_t now = vm != nullptr && vm->clock_ms_ != nullptr ? vm->clock_ms_() : 0;
  if (now - start > timeout)
  {
    return 0;
  }
  if (Vm *vm = vm_of(state))
  {
    vm->note_yield(2, start + timeout + 1u, 0, -1);
  }
  return lua_yieldk(state, 0, 0, &Vm::system_wait_cont);
}

// Lua SYSTEM:Wait(ms).  Inside a coroutine it yields until the time passes; outside one and in the main job (the
// CLU main thread, which cannot yield) it sleeps in the host, capped by wait_cap_ms_ (30 s on the board, D-30); the
// sleep does not count against the running limits.
int Vm::system_wait(lua_State *state)
{
  // dump:377354 keeps only the low 32 bits and treats them as a signed number.
  const auto timeout = static_cast<std::int32_t>(static_cast<std::uint32_t>(luaL_checkinteger(state, 1)));
  if (timeout < 0)
  {
    return 0;
  }
  if (can_yield(state))
  {
    Vm *vm = vm_of(state);
    const std::uint32_t start = vm != nullptr && vm->clock_ms_ != nullptr ? vm->clock_ms_() : 0;
    // With a second argument the continuation reads that one as the start, so it is resumed at the next pass and
    // decides there (the CLU runs it every pass); else at the end of the wait.
    const bool caller_start = lua_gettop(state) >= 2;
    if (vm != nullptr)
    {
      vm->note_yield(2, caller_start ? start : start + static_cast<std::uint32_t>(timeout) + 1u, 0, -1);
    }
    // The caller's arguments stay and the start stamp goes on top (l_system_wait dump 377379-377389, Z-847); the
    // continuation reads index 1 and 2.
    lua_pushinteger(state, static_cast<lua_Integer>(start));
    return lua_yieldk(state, 0, 0, &Vm::system_wait_cont);
  }
  // Outside a coroutine (a load, a C function that cannot yield): block up to the cap (D-30).
  Vm *vm = vm_of(state);
  const clu_env::WaitPlan plan = clu_env::plan_wait(timeout, vm != nullptr ? vm->wait_cap_ms_ : 0);
  if (vm == nullptr || plan.sleep_ms == 0)
  {
    return 0;
  }
  if (plan.shortened)
  {
    vm->wait_shortened_ = true;
  }
  if (vm->sleep_ms_ != nullptr)
  {
    // The host sleeps in short steps and feeds the task watchdog before each one (D-30).
    vm->sleep_ms_(plan.sleep_ms);
    // The time the script asked to wait is not running time: the load budget, the slice and the req:
    // deadline move on by it, otherwise a 30 s wait would always end in a "time limit" abort.
    vm->started_ms_ += plan.sleep_ms;
    if (vm->req_deadline_ != 0)
    {
      vm->req_deadline_ = clu_env::deadline_after(vm->req_deadline_, plan.sleep_ms);
    }
    vm->restart_pace();
  }
  return 0;
}

// The client table, its CLU constants (life, garbage collector, MQTT report id) and the report copies are the
// Lua-free ClientTable of clu_engine_core; the Vm adds the value tables (registry references) and the Lua reads.

// Frees the client list, the report blocks (before the Lua state that owns their allocator is closed)
// and unreferences the stored value tables.
void Vm::release_clients()
{
  report_.release();
  for (int i = 0; i < clients_.count(); ++i)
  {
    if (state_ != nullptr && clients_.at(i).list != LUA_NOREF)
    {
      luaL_unref(state_, LUA_REGISTRYINDEX, clients_.at(i).list);
    }
  }
  clients_.release();
}

// Unreferences the value table of one client and removes it (the rest shift down).
void Vm::drop_client(int index)
{
  if (index < 0 || index >= clients_.count())
  {
    return;
  }
  if (state_ != nullptr && clients_.at(index).list != LUA_NOREF)
  {
    luaL_unref(state_, LUA_REGISTRYINDEX, clients_.at(index).list);
  }
  clients_.remove(index);
}

// Client report as on the CLU (P-10b): `buildReport`, `buildValueTable`, `getObjectProp` and
// `appendValue` in dump/dump_CLU_ZWAVE_2-19-1-3-5.13.02-2419, lines about 391892-392160.  Entries are
// taken with lua_next (table order, not 1..n); a text is the name of a global variable, a table is
// {object, index} → object.get(object, index), anything else is nil.  A text goes in quotes without
// escaping, other types as a req: answer (format_readable).  The text grows in `report_` like the CLU
// strBuilder (Z-13); only openClu's bound or no memory stops it: then false and `report_` is cleared.
bool Vm::report_of(lua_State *state, int table, std::uint32_t id)
{
  report_.configure(report_alloc_, report_alloc_ud_, client_report_max_);
  report_.clear();
  char head[32];
  const int printed = client_report_head(id, head, sizeof head);
  bool ok = printed > 0 && report_.append(head, static_cast<std::size_t>(printed));
  const int base = lua_gettop(state);
  lua_pushnil(state);
  while (ok && lua_next(state, table) != 0)
  {
    const int item = lua_gettop(state);
    push_report_value(state, item);
    if (lua_type(state, -1) == LUA_TSTRING)
    {
      std::size_t length = 0;
      const char *value = lua_tolstring(state, -1, &length);
      ok = report_.append("\"", 1) && report_.append(value, length) && report_.append("\"", 1);
    }
    else if (report_.reserve_up_to(kReadableReserve) &&
             format_readable(state, -1, report_.tail(), report_.tail_room()))
    {
      report_.commit(std::strlen(report_.tail()));
    }
    else
    {
      ok = false;
    }
    ok = ok && report_.append(",", 1);
    // lua_next needs only the key on the top.
    lua_settop(state, item - 1);
  }
  lua_settop(state, base);
  if (!ok)
  {
    report_.clear();
    return false;
  }
  // The CLU overwrites the last character with the brace: for an empty list it is "{", so the report
  // is "clientReport:<id>:}".  openClu keeps this quirk (buildValueTable in the dump).
  report_.replace_last('}');
  return true;
}

// Pushes the value of the report entry at `item` (see report_of) on the top of the stack.
void Vm::push_report_value(lua_State *state, int item)
{
  const int type = lua_type(state, item);
  if (type == LUA_TSTRING)
  {
    lua_getglobal(state, lua_tostring(state, item));
    return;
  }
  if (type != LUA_TTABLE)
  {
    lua_pushnil(state);
    return;
  }
  lua_rawgeti(state, item, 1);
  const int object = lua_type(state, -1);
  // The CLU calls lua_getfield without a type check; on a number or a text without a metatable that
  // would raise an error through the whole clientRegister.  openClu gives nil, as for no object.
  const bool indexable = object == LUA_TTABLE || object == LUA_TUSERDATA;
  if (indexable && lua_getfield(state, -1, "get") == LUA_TFUNCTION)
  {
    lua_insert(state, -2);
    if (lua_rawgeti(state, item, 2) == LUA_TNUMBER)
    {
      // A call error leaves the message (a text): the CLU sends it in quotes.
      lua_pcall(state, 2, 1, 0);
      return;
    }
  }
  lua_settop(state, item);
  lua_pushnil(state);
}

// Appends a client (FUN_000cdab0) with the report in `report_` as its first previous report.  Returns false on out
// of memory.  The caller has removed an earlier client with the same key.
bool Vm::remember_client(lua_State *state, int table, const ClientKey &key)
{
  Client *slot = clients_.prepare(key, report_.data(), report_.size());
  if (slot == nullptr)
  {
    return false;
  }
  lua_pushvalue(state, table);
  slot->list = luaL_ref(state, LUA_REGISTRYINDEX);
  clients_.commit();
  return true;
}

// Builds the first report of a new client from the list at `list`, pushes it and stores the client.  A report over
// openClu's bound, without memory, or no memory for the client raises a Lua error (no answer to the req:).
bool Vm::register_client(lua_State *state, int list, const ClientKey &key)
{
  if (!report_of(state, list, client_report_id(key)))
  {
    client_reports_too_long_ += 1;
    luaL_error(state, "clientRegister: report over %d B or no memory", static_cast<int>(client_report_max_));
    return false;
  }
  // Push before remember_client: the Lua string is a copy, `report_` may be reused afterwards.
  lua_pushlstring(state, report_.data(), report_.size());
  if (!remember_client(state, list, key))
  {
    luaL_error(state, "clientRegister: no memory for the client");
    return false;
  }
  return true;
}

// Puts the changed report of `slot` into `out[ready]` (the caller left room) and returns the new count.  An MQTT
// client's report goes to the cloud on the CLU (cluSendResponse conn type 2, A-21): it is counted, not handed out.
int Vm::hand_out_report(const Client &slot, ClientReport *out, int ready)
{
  if (slot.kind == ClientKind::Mqtt)
  {
    client_reports_cloud_ += 1;
    return ready;
  }
  std::snprintf(out[ready].ip, sizeof out[ready].ip, "%s", slot.ip);
  out[ready].port = slot.port;
  out[ready].text = slot.prev;
  out[ready].len = slot.prev_len;
  return ready + 1;
}

// Handles the client poll ticks marked by the CLU object (note_client_poll) in passes of the client table: each
// pass takes its due ticks from every client's life and re-reads each client's report once; the reports that
// changed fill `out`.  A full `out` leaves the pass open and the next call goes on with the next client (the CLU
// sends every changed report of the tick, Z-746), so the caller calls again until fewer than `cap` come back.
// `out[i].text` points at the client's own copy, valid until the next call into the Vm.  A report over openClu
// bound (or without memory) is not sent and is counted.  Returns how many were filled (at most `cap`).
int Vm::poll_clients(ClientReport *out, int cap)
{
  // clientGarbageCollector of the pass that ended at the last call (the oldest go while more than 100 are registered):
  // it ran after the reports on the CLU too, and running it there would free what `out` points at before the send.
  if (client_collect_due_ && state_ != nullptr)
  {
    client_collect_due_ = false;
    while (clients_.count() > kMaxClients)
    {
      drop_client(0);
    }
  }
  if (!clients_.open_poll(client_polls_due_) || out == nullptr || cap <= 0 || state_ == nullptr)
  {
    return 0;
  }
  // Several ticks caught up in one loop pass: the reports would only differ in the first one, so one
  // read is enough, while every tick counts against the life (terminalClient, N:155382).
  int ready = 0;
  int &i = clients_.poll_cursor();
  while (i < clients_.count())
  {
    if (ready >= cap)
    {
      return ready;
    }
    Client &slot = clients_.at(i);
    slot.life -= clients_.poll_ticks();
    if (slot.life <= 0)
    {
      drop_client(i);
      continue;
    }
    // The report runs as a protected host step: a failed step sends nothing and is not a too-long report.
    ReportStep step;
    step.vm = this;
    step.list_ref = slot.list;
    step.id = slot.id;
    const Client before = slot;
    const bool stepped = host_step(&Vm::report_step, &step);
    // The step runs Lua: a `get` may register clients (the table grows and moves) or destroy one (the entries
    // shift), so `slot` may be gone; the entry is used only when index `i` still holds the same client.
    if (!same_client_at(i, before))
    {
      ++i;
      continue;
    }
    if (stepped && !step.ok)
    {
      client_reports_too_long_ += 1;
    }
    else if (stepped && ClientTable::differs(clients_.at(i), report_.data(), report_.size()) &&
             clients_.store(clients_.at(i), report_.data(), report_.size()))
    {
      ready = hand_out_report(clients_.at(i), out, ready);
    }
    ++i;
  }
  clients_.close_poll();
  client_collect_due_ = true;
  return ready;
}

// The OnInit step, then the registered ticks, one per kLuaTimerStepMs, catching up every missed step (no cap, like
// the CLU) once the timers are unblocked; `feed` runs before each step and the pace callback (set_pace, D-31) every
// pace period of clock time spent in the catch-up; the event queue runs after the OnInit step and after every step.
// Returns the number of steps run.
std::uint32_t Vm::advance(std::uint32_t now_ms, void (*feed)())
{
  if (state_ == nullptr)
  {
    return 0;
  }
  if (!start_stamped_)
  {
    start_stamped_ = true;
    on_init_.arm(now_ms);
  }
  // Events the host raised outside a Lua call since the last pass run first.
  run_events();
  run_on_init(now_ms);
  run_events();
  if (state_ == nullptr || timers_blocked_)
  {
    return 0;
  }
  if (!tick_armed_)
  {
    // No object armed the grid with the host clock (no clock, or no object yet): the CLU timer runs from the start
    // of the scripts, so the grid starts at the start stamp of OnInit.
    tick_armed_ = true;
    tick_at_ = on_init_.armed_ms();
  }
  // The steps stay drift-free (tick_at_ += 100); a long catch-up is fed step by step instead of capped,
  // so the watchdog limit is never stretched.  Feeding alone does not give the CPU away: the pace callback
  // blocks a tick so the idle task of the core runs during a large backlog.
  // The load stamps tick_at_ with the host clock, possibly after the caller read `now_ms`: a time before the
  // stamp is no backlog (unsigned now_ms - tick_at_ would wrap to about 4e9 ms, 43 million steps).
  if (!ms_clock::reached(now_ms, tick_at_))
  {
    return 0;
  }
  restart_pace();
  std::uint32_t steps = 0;
  while (state_ != nullptr && now_ms - tick_at_ >= kLuaTimerStepMs)
  {
    if (feed != nullptr)
    {
      feed();
    }
    if (pace_ != nullptr && clock_ms_ != nullptr && clu_env::pace_due(clock_ms_(), pace_last_, pace_ms_))
    {
      pace_();
      pace_last_ = clock_ms_();
    }
    tick_at_ += kLuaTimerStepMs;
    run_tick_steps();
    run_events();
    steps += 1;
  }
  return steps;
}

namespace
{

// Pushes the fetchValues text of the resolved value on the top (which it replaces), followed by a comma:
// a text in quotes without escaping, as the CLU builds it; other types as ReadableResult.  The list
// entry under it stays for lua_next.
void push_value_piece(lua_State *state)
{
  if (lua_type(state, -1) == LUA_TSTRING)
  {
    lua_pushliteral(state, "\"");
    lua_insert(state, -2);
    lua_pushliteral(state, "\",");
    lua_concat(state, 3);
    return;
  }
  // Every non-text value fits kFetchPieceCap (readable_value.h, Z-721), so the empty piece is only the guard.
  char rendered[kFetchPieceCap];
  if (!format_readable(state, -1, rendered, sizeof rendered))
  {
    rendered[0] = '\0';
  }
  lua_pop(state, 1);
  lua_pushfstring(state, "%s,", rendered);
}

// Napis to nazwa globala. Tabela to {obiekt, indeks}; get idzie przez pcall, zły opis daje nil.
void resolve_entry(lua_State *state)
{
  const int kind = lua_type(state, -1);
  if (kind == LUA_TSTRING)
  {
    const char *name = lua_tostring(state, -1);
    lua_getglobal(state, name != nullptr ? name : "");
    return;
  }
  if (kind != LUA_TTABLE)
  {
    lua_pushnil(state);
    return;
  }
  const int top = lua_gettop(state);
  if (lua_rawgeti(state, -1, 1) == LUA_TNIL)
  {
    lua_settop(state, top);
    lua_pushnil(state);
    return;
  }
  if (lua_getfield(state, -1, "get") != LUA_TFUNCTION)
  {
    lua_settop(state, top);
    lua_pushnil(state);
    return;
  }
  lua_rotate(state, -2, 1);
  if (lua_rawgeti(state, -3, 2) != LUA_TNUMBER)
  {
    lua_settop(state, top);
    lua_pushnil(state);
    return;
  }
  lua_pcall(state, 2, 1, 0);
}

} // namespace

// Lua SYSTEM:fetchValues({...}).  Builds the "values:{...}" text of the CLU without a length limit
// (strBuilder in fetchValues grows); error:8 when the argument is not a table.  The pieces collect in
// a Lua table, so an error raised while reading a value leaves nothing to free.
int Vm::system_fetch_values(lua_State *state)
{
  const int table = lua_gettop(state);
  if (lua_type(state, table) != LUA_TTABLE)
  {
    lua_pushstring(state, "error:8");
    return 1;
  }
  lua_createtable(state, 8, 0);
  const int parts = lua_gettop(state);
  lua_Integer count = 0;
  lua_pushliteral(state, "values:{");
  lua_rawseti(state, parts, ++count);
  lua_pushnil(state);
  while (lua_next(state, table) != 0)
  {
    resolve_entry(state);
    push_value_piece(state);
    lua_rawseti(state, parts, ++count);
    lua_pop(state, 1);
  }
  luaL_Buffer joined;
  luaL_buffinit(state, &joined);
  for (lua_Integer i = 1; i <= count; ++i)
  {
    lua_rawgeti(state, parts, i);
    luaL_addvalue(&joined);
  }
  luaL_pushresult(&joined);
  // The CLU overwrites the last character with the closing brace: the trailing comma, or "{" of an
  // empty list ("values:}"), as in clientReport (P-10b).
  std::size_t length = 0;
  const char *text = lua_tolstring(state, -1, &length);
  lua_pushlstring(state, text, length - 1);
  lua_pushliteral(state, "}");
  lua_concat(state, 2);
  return 1;
}

// True when client entry `index` exists and is the client `was` (same kind, address, id, session and list).
bool Vm::same_client_at(int index, const Client &was) const
{
  if (index < 0 || index >= clients_.count())
  {
    return false;
  }
  const Client &now = clients_.at(index);
  return now.used == was.used && now.kind == was.kind && now.id == was.id && now.session == was.session &&
         now.port == was.port && now.list == was.list && std::strcmp(now.ip, was.ip) == 0 &&
         std::strcmp(now.uuid, was.uuid) == 0;
}

// Lua SYSTEM:clientDestroy(ip, port, id).  Removes the matching client.  As on the CLU the three
// arguments are read from the top of the stack and the function returns that top unchanged (the id
// argument), because clientDestroy ends with `return 1` without a push (useful-asm.txt 0xcbadc).
int Vm::system_client_destroy(lua_State *state)
{
  if (lua_gettop(state) < 3)
  {
    return luaL_error(state, "clientDestroy: expected ip, port and id"); // nothing below the stack base is read
  }
  Vm *vm = vm_of(state);
  const char *ip = luaL_checkstring(state, -3);
  const auto port = static_cast<std::uint16_t>(luaL_checkinteger(state, -2));
  const auto id = static_cast<std::uint32_t>(luaL_checkinteger(state, -1));
  const int index = vm != nullptr ? vm->clients_.find_udp(ip, port, id) : -1;
  if (index >= 0)
  {
    vm->drop_client(index);
  }
  return 1;
}

// Lua SYSTEM:clientRegister(ip, port, id, {...}).  Returns the first report, or error:8 when the last
// argument is not a table (the only error:8 of the CLU, buildReport has no length limit, Z-13).  A
// report over openClu's bound or without memory raises a Lua error (no answer to the req:).
int Vm::system_client_register(lua_State *state)
{
  // SYSTEM:clientRegister(ip, port, id, {{object, feature}, ...}).  As on the CLU the arguments are
  // read from the top of the stack (ip -4 ... list -1), and an existing client with the same address
  // and id is removed before the list is checked: a call without a table still drops it and answers
  // error:8 (clientRegister, useful-asm.txt after 0xcbaec; F-34).  A non-string address keeps the Lua
  // error of luaL_checkstring (Z-49: the CLU reads an uninitialised variable there).
  if (lua_gettop(state) < 4)
  {
    return luaL_error(state, "clientRegister: expected ip, port, id and list"); // nothing below the stack base
  }
  Vm *vm = vm_of(state);
  ClientKey key;
  key.ip = luaL_checkstring(state, -4);
  key.port = static_cast<std::uint16_t>(luaL_checkinteger(state, -3));
  key.id = static_cast<std::uint32_t>(luaL_checkinteger(state, -2));
  const int list = lua_absindex(state, -1);
  const int existing = vm != nullptr ? vm->clients_.find_udp(key.ip, key.port, key.id) : -1;
  if (existing >= 0)
  {
    vm->drop_client(existing);
  }
  if (!lua_istable(state, list))
  {
    lua_pushstring(state, "error:8");
    return 1;
  }
  if (vm == nullptr)
  {
    return luaL_error(state, "clientRegister: no VM");
  }
  vm->register_client(state, list, key);
  return 1;
}

// Lua SYSTEM:mqttRegister(session, uuid, {...}) (mqttRegister, 5.15.24 N:155613): argument 2 is the session of the
// frame, argument 3 the client UUID.  A UUID that is not 36 characters long returns the top of the stack without a
// push; otherwise an MQTT client with the same UUID is removed, a last argument that is not a table answers
// error:8, and a table registers an MQTT client (report id 1, life 60 ticks) and returns its first report.
int Vm::system_mqtt_register(lua_State *state)
{
  Vm *vm = vm_of(state);
  ClientKey key;
  key.kind = ClientKind::Mqtt;
  key.session = static_cast<std::uint32_t>(luaL_checkinteger(state, 2));
  key.uuid = luaL_checklstring(state, 3, nullptr);
  if (std::strlen(key.uuid) != kMqttIdLen)
  {
    return 1;
  }
  const int existing = vm != nullptr ? vm->clients_.find_mqtt(key.uuid) : -1;
  if (existing >= 0)
  {
    vm->drop_client(existing);
  }
  const int list = lua_absindex(state, -1);
  if (!lua_istable(state, list))
  {
    lua_pushstring(state, "error:8");
    return 1;
  }
  if (vm == nullptr)
  {
    return luaL_error(state, "mqttRegister: no VM");
  }
  vm->register_client(state, list, key);
  return 1;
}

// Lua SYSTEM:mqttDestroy(session, uuid) (mqttDestroy, 5.15.24 N:155595): removes the MQTT client with this
// 36-character UUID and returns the top of the stack without a push, like the CLU.
int Vm::system_mqtt_destroy(lua_State *state)
{
  Vm *vm = vm_of(state);
  luaL_checkinteger(state, 2);
  const char *uuid = luaL_checklstring(state, 3, nullptr);
  const int index = vm != nullptr && std::strlen(uuid) == kMqttIdLen ? vm->clients_.find_mqtt(uuid) : -1;
  if (index >= 0)
  {
    vm->drop_client(index);
  }
  return 1;
}

int open_log_lib(lua_State *state);

namespace
{

// luaopen of the `global` library (IMG 0xc0e78): pushes _G with the registered global functions set in it.
int open_global_lib(lua_State *state)
{
  lua_pushglobaltable(state);
  for (int i = 0; i < global_function_count(); ++i)
  {
    lua_pushcfunction(state, global_function_at(i));
    lua_setfield(state, -2, global_function_name(i));
  }
  return 1;
}

} // namespace

// Installs the stub metatable, then the libraries in the CLU loadedlibs order after the standard ones (5.15.24 IMG
// 0x2637c: SYSTEM, OBJECT, log, global, each by luaL_requiref with a global, so `require "SYSTEM"` answers the
// table), the CLU package path, the searchers (preload, Lua files on a: and m:, the C searchers), loadfile and
// dofile on the CLU volumes, and the coroutine functions that see the main job as the main thread.  Does nothing
// and returns true when the metatable already exists.
bool Vm::install_script_api()
{
  if (luaL_newmetatable(state_, kStubMeta) == 0)
  {
    lua_pop(state_, 1);
    return true;
  }
  lua_newtable(state_);
  lua_pushcfunction(state_, &Vm::stub_get);
  lua_setfield(state_, -2, "get");
  lua_pushcfunction(state_, &Vm::stub_set);
  lua_setfield(state_, -2, "set");
  lua_pushcfunction(state_, &Vm::stub_execute);
  lua_setfield(state_, -2, "execute");
  lua_pushcfunction(state_, &Vm::stub_add_event);
  lua_setfield(state_, -2, "add_event");
  lua_pushcfunction(state_, &object_equal);
  lua_setfield(state_, -2, "equal");
  lua_setfield(state_, -2, "__index");
  // __tostring: format the object address as "userdata: 0x<hex>" so that tostring(object)
  // matches tostring(sender_light_userdata) for the same slot (F-72, overview.md 8.2).
  lua_pushcfunction(state_, &object_tostring);
  lua_setfield(state_, -2, "__tostring");
  lua_pop(state_, 1);

  luaL_requiref(state_, "SYSTEM", &Vm::open_system_lib, 1);
  luaL_requiref(state_, "OBJECT", &Vm::open_object_lib, 1);
  luaL_requiref(state_, "log", &open_log_lib, 1);
  // Library `global`, the last of the CLU 5.15.24 loadedlibs: its functions go into _G and package.loaded.global /
  // _G.global are _G itself (luaL_requiref with glb = 1).
  luaL_requiref(state_, "global", &open_global_lib, 1);
  lua_pop(state_, 4);

  // package.path / cpath as on the CLU (dump:40115, dump:40145) with m: after a: (D-29, A-27).  Searchers: preload,
  // the Lua files on a: and m:, then the stock C searchers, which find nothing on either device but add their
  // "no file" lines to the error like the CLU's (the CLU order of searcher_preload, searcher_Lua, searcher_C,
  // searcher_Croot).
  lua_getglobal(state_, "package");
  const int package = lua_gettop(state_);
  lua_pushstring(state_, clu_env::kPanelLuaPath);
  lua_setfield(state_, package, "path");
  lua_pushstring(state_, clu_env::kCluLuaCPath);
  lua_setfield(state_, package, "cpath");
  lua_getfield(state_, package, "searchers");
  const int searchers = lua_gettop(state_);
  lua_pushvalue(state_, package);
  lua_pushcclosure(state_, &Vm::file_searcher, 1);
  lua_rawseti(state_, searchers, 2);
  lua_settop(state_, package - 1);

  // loadfile / dofile read the CLU volumes like luaL_loadfilex of the CLU (N:30903-30930), not the ESP VFS.
  lua_pushcfunction(state_, &Vm::lua_loadfile);
  lua_setglobal(state_, "loadfile");
  lua_pushcfunction(state_, &Vm::lua_dofile);
  lua_setglobal(state_, "dofile");
  lua_getglobal(state_, LUA_COLIBNAME);
  lua_pushcfunction(state_, &Vm::co_isyieldable);
  lua_setfield(state_, -2, "isyieldable");
  lua_pushcfunction(state_, &Vm::co_running);
  lua_setfield(state_, -2, "running");
  lua_pop(state_, 1);
  return true;
}

// luaopen of the `SYSTEM` library (loadedlibs, IMG 0x2637c; dump:39438): the table of SYSTEM functions.
int Vm::open_system_lib(lua_State *state)
{
  const luaL_Reg funcs[] = {
      {"Init", &Vm::system_init},
      {"Loop", &Vm::system_loop},
      {"Wait", &Vm::system_wait},
      {"clientRegister", &Vm::system_client_register},
      {"clientDestroy", &Vm::system_client_destroy},
      {"mqttRegister", &Vm::system_mqtt_register},
      {"mqttDestroy", &Vm::system_mqtt_destroy},
      {"fetchValues", &Vm::system_fetch_values},
      {nullptr, nullptr},
  };
  luaL_newlib(state, funcs);
  return 1;
}

// luaopen of the `OBJECT` library: the same six functions as lbase_libs (dump:31324): new, add_event, set, get,
// execute, equal.  Through the table the object is argument 1: OBJECT.get(obj, 0) == obj:get(0).
int Vm::open_object_lib(lua_State *state)
{
  const luaL_Reg funcs[] = {
      {"new", &Vm::object_new},     {"add_event", &Vm::stub_add_event}, {"set", &Vm::stub_set},
      {"get", &Vm::stub_get},       {"execute", &Vm::stub_execute},     {"equal", &object_equal},
      {nullptr, nullptr},
  };
  luaL_newlib(state, funcs);
  return 1;
}

// Keeps the Lua error text on the top of `state` (when it is a text) for load_error().
void Vm::note_load_error(lua_State *state)
{
  const char *text = lua_type(state, -1) == LUA_TSTRING ? lua_tostring(state, -1) : nullptr;
  if (text != nullptr)
  {
    std::snprintf(load_error_, sizeof load_error_, "%s", text);
  }
}

// Lua error text of the last failed load, "" without one.
const char *Vm::load_error() const
{
  return load_error_;
}

// Short diagnostic of the last load (Polish, for the dashboard); empty when all is well.
const char *Vm::load_diag() const
{
  return load_diag_;
}

// True when `slot` is a used object slot.
bool Vm::slot_in_range(int slot) const
{
  return slot >= 0 && slot < object_count_;
}

// Feature cell of (slot, index), or nullptr when out of range or the class has no table.
FeatureCell *Vm::cell_at(int slot, int index)
{
  if (!slot_in_range(slot))
  {
    return nullptr;
  }
  StubSlot &object = stubs_[slot];
  if (object.feat == nullptr || index < 0 || index >= object.feat_cap)
  {
    return nullptr;
  }
  return &object.feat[index];
}

// Slot of the object passed as argument 1 of the running Lua method, or -1.
int self_slot(lua_State *state)
{
  const auto *body = static_cast<const StubBody *>(luaL_testudata(state, 1, kStubMeta));
  Vm *vm = vm_of(state);
  if (body == nullptr || vm == nullptr || !vm->slot_in_range(body->slot))
  {
    return -1;
  }
  return body->slot;
}

// Slot of the CLU object userdata at stack position `index`; -1 for any other value or a slot out of range.
int object_slot(lua_State *state, int index)
{
  const auto *body = static_cast<const StubBody *>(luaL_testudata(state, index, kStubMeta));
  Vm *vm = vm_of(state);
  if (body == nullptr || vm == nullptr || !vm->slot_in_range(body->slot))
  {
    return -1;
  }
  return body->slot;
}

// Class number of object `slot`; -1 when the slot is out of range.
int slot_class(lua_State *state, int slot)
{
  Vm *vm = vm_of(state);
  if (vm == nullptr || !vm->slot_in_range(slot))
  {
    return -1;
  }
  return vm->stubs_[slot].class_id;
}

// Runs the control function of the plugin serving object `slot`; false when there is none.
bool control_object(lua_State *state, int slot, float value)
{
  Vm *vm = vm_of(state);
  if (vm == nullptr || !vm->slot_in_range(slot))
  {
    return false;
  }
  const ClassPlugin *plugin = vm->stubs_[slot].plugin;
  if (plugin == nullptr || plugin->control == nullptr)
  {
    return false;
  }
  plugin->control(state, slot, value);
  return true;
}

// Reads the module SN of the object at stack position `index`.  False when it is not a
// class 2 object.
bool module_object_sn(lua_State *state, int index, std::uint32_t &sn)
{
  const auto *body = static_cast<const StubBody *>(luaL_testudata(state, index, kStubMeta));
  Vm *vm = vm_of(state);
  if (body == nullptr || vm == nullptr || !vm->slot_in_range(body->slot) || body->class_id != kModuleClass)
  {
    return false;
  }
  sn = vm->stubs_[body->slot].address;
  return true;
}

// Hardware type of the module object at `index`, kept in its slot number by the module object's
// construct callback.  false when the value is not a class 2 object.
bool module_object_hw(lua_State *state, int index, std::uint8_t &hw)
{
  const auto *body = static_cast<const StubBody *>(luaL_testudata(state, index, kStubMeta));
  Vm *vm = vm_of(state);
  if (body == nullptr || vm == nullptr || !vm->slot_in_range(body->slot) || body->class_id != kModuleClass)
  {
    return false;
  }
  hw = vm->stubs_[body->slot].number;
  return true;
}

// Stores the number of an element within its class (the fourth OBJECT:new argument).
void set_slot_number(lua_State *state, int slot, std::uint8_t number)
{
  Vm *vm = vm_of(state);
  if (vm != nullptr && vm->slot_in_range(slot))
  {
    vm->stubs_[slot].number = number;
  }
}

// Number of an element within its class; 0 when the slot is out of range.
std::uint8_t slot_number(lua_State *state, int slot)
{
  Vm *vm = vm_of(state);
  if (vm == nullptr || !vm->slot_in_range(slot))
  {
    return 0;
  }
  return vm->stubs_[slot].number;
}

// Slot of the element of `class_id` with module SN `sn` and number `number`, or -1.
// SN 0 is never matched, so elements without a module object are not found.
int find_module_element(lua_State *state, int class_id, std::uint32_t sn, std::uint8_t number)
{
  Vm *vm = vm_of(state);
  if (vm == nullptr || sn == 0)
  {
    return -1;
  }
  for (int i = 0; i < vm->object_count_; ++i)
  {
    const Vm::StubSlot &slot = vm->stubs_[i];
    if (slot.class_id == class_id && slot.address == sn && slot.number == number)
    {
      return i;
    }
  }
  return -1;
}

// Reads an integer feature.  False when the slot or feature is missing or is text.
bool read_int_feature(lua_State *state, int slot, int index, std::int64_t &value)
{
  Vm *vm = vm_of(state);
  FeatureCell *cell = vm != nullptr ? vm->cell_at(slot, index) : nullptr;
  if (cell == nullptr || !cell->used || cell->is_str)
  {
    return false;
  }
  value = static_cast<std::int64_t>(cell->number);
  return true;
}

// Reads a numeric (float) feature value.  Returns the raw cell.number (may be non-integer).
// Returns false when the slot or feature is missing or is a string cell.
bool read_float_feature(lua_State *state, int slot, int index, double &value)
{
  Vm *vm = vm_of(state);
  FeatureCell *cell = vm != nullptr ? vm->cell_at(slot, index) : nullptr;
  if (cell == nullptr || !cell->used || cell->is_str)
  {
    return false;
  }
  value = cell->number;
  return true;
}

// Reads a string feature.  Copies at most `cap-1` bytes into `out` and NUL-terminates.
// Returns false when the slot or feature is missing or is not a string cell.
bool read_str_feature(lua_State *state, int slot, int index, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  Vm *vm = vm_of(state);
  FeatureCell *cell = vm != nullptr ? vm->cell_at(slot, index) : nullptr;
  if (cell == nullptr || !cell->used || !cell->is_str)
  {
    return false;
  }
  const char *text = cell->text();
  std::size_t n = std::strlen(text);
  if (n >= cap)
  {
    n = cap - 1;
  }
  std::memcpy(out, text, n);
  out[n] = '\0';
  return true;
}

// Writes an integer feature.  False when the slot or feature is missing or is text.
bool write_int_feature(lua_State *state, int slot, int index, std::int64_t value)
{
  Vm *vm = vm_of(state);
  FeatureCell *cell = vm != nullptr ? vm->cell_at(slot, index) : nullptr;
  if (cell == nullptr || !cell->used || cell->is_str)
  {
    return false;
  }
  cell->is_int = true;
  cell->is_bool = false;
  cell->number = static_cast<double>(value);
  return true;
}

// Writes a float feature.  Sets is_int=false so push_feature returns a Lua number, not integer.
// Returns false when the slot or feature is missing or is a string cell.
bool write_float_feature(lua_State *state, int slot, int index, double value)
{
  Vm *vm = vm_of(state);
  FeatureCell *cell = vm != nullptr ? vm->cell_at(slot, index) : nullptr;
  if (cell == nullptr || !cell->used || cell->is_str)
  {
    return false;
  }
  cell->is_int  = false;
  cell->is_bool = false;
  cell->number  = value;
  return true;
}

// Writes a string feature.  Copies at most kFeatureTextCap-1 bytes from `text` and
// NUL-terminates.  Returns false when the slot or feature is missing or is not a string cell.
bool write_str_feature(lua_State *state, int slot, int index, const char *text)
{
  if (text == nullptr)
  {
    return false;
  }
  Vm *vm = vm_of(state);
  FeatureCell *cell = vm != nullptr ? vm->cell_at(slot, index) : nullptr;
  if (cell == nullptr || !cell->used || !cell->is_str)
  {
    return false;
  }
  cell->set_text(text);
  return true;
}

// Marks whether the slot is counted as an installed object.
void set_slot_counting(lua_State *state, int slot, bool counting)
{
  Vm *vm = vm_of(state);
  if (vm != nullptr && vm->slot_in_range(slot))
  {
    vm->stubs_[slot].counting = counting;
  }
}

// True when the slot is counted as an installed object.
bool slot_counting(lua_State *state, int slot)
{
  Vm *vm = vm_of(state);
  return vm != nullptr && vm->slot_in_range(slot) && vm->stubs_[slot].counting;
}

// Fills `out` with the slots of `class_id` (up to `cap`) and returns how many.
int collect_class_slots(lua_State *state, int class_id, int *out, int cap)
{
  Vm *vm = vm_of(state);
  if (vm == nullptr || out == nullptr || cap <= 0)
  {
    return 0;
  }
  int count = 0;
  for (int i = 0; i < vm->object_count_ && count < cap; ++i)
  {
    if (vm->stubs_[i].class_id == class_id)
    {
      out[count] = i;
      count += 1;
    }
  }
  return count;
}

} // namespace grenton::runtime

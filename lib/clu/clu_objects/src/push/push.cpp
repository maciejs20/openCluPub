// Purpose: Push (class 31) plugin (see push.h): the texts, the queue count and the interval of a CLU without a cloud
// connection.

// <climits> before lua.hpp: ESP limits.h lacks LLONG_MAX needed by Lua 5.3.
#include <climits>

#include "push/push.h"

#include "class_catalog.h"
#include "clu_number.h"
#include "object_table.h"
#include "xml_tables.h"

#include "lua.hpp"

#include <cstdint>
#include <cstring>

namespace clu_objects::push
{
namespace
{

using grenton::runtime::clu_d2uiz;

using grenton::gen::object_push_v1::kClassId;
using grenton::gen::object_push_v1::kFeatures;
using grenton::gen::object_push_v1::kFeaturesCount;
using grenton::gen::object_push_v1::kName;

// Events (XML): 0 OnSend follows a notification the cloud accepted (never on the panel, A-21), 1 OnOverflow.
constexpr int kEvOverflow = 1;
// Methods (img 0x220d8) and features (img 0x220f4).
constexpr int kMethodSetMessage = 0;
constexpr int kMethodClearMessage = 1;
constexpr int kMethodSetTitle = 2;
constexpr int kMethodClearTitle = 3;
constexpr int kMethodSend = 4;
constexpr int kMethodSetInterval = 5;
constexpr int kFeatMessage = 0;
constexpr int kFeatTitle = 1;
constexpr int kFeatLastSend = 2;
constexpr int kFeatInterval = 3;
// Longest message or title (method_set_outbox: length 1..500) and the queue length.
constexpr std::size_t kTextMax = 500;
constexpr std::uint8_t kQueueMax = 10;
// Block name of the texts.
constexpr const char *kTextBlock = "push_text";
// Argument of a method or a set.
constexpr int kArg = 3;

// One Push object of the running script.
struct Push
{
  char *message = nullptr;
  char *title = nullptr;
  std::uint32_t interval = 1;
  std::int16_t slot = -1;
  std::uint8_t queued = 0;

  // Frees the texts with the object.
  ~Push();
};

// Frees a text block of `text` (nullptr allowed) and clears the pointer.
void free_text(char *&text)
{
  if (text != nullptr)
  {
    object_table::release_block(text, std::strlen(text) + 1, kTextBlock);
    text = nullptr;
  }
}

// Frees the message and the title.
Push::~Push()
{
  free_text(message);
  free_text(title);
}

// Objects keyed by Vm slot, in creation order; freed on reload.
object_table::ObjectTable<Push> s_items{"push", kPoolSize};

// Push of the object in argument 1, or nullptr.
Push *self_push(lua_State *state)
{
  const int slot = grenton::runtime::self_slot(state);
  return slot < 0 ? nullptr : s_items.find(slot);
}

// method_set_outbox / method_set_title: luaL_checklstring of argument 3; 1..500 characters are stored (nil),
// anything else gives no result.
int set_text(lua_State *state, char *&text)
{
  std::size_t len = 0;
  const char *arg = luaL_checklstring(state, kArg, &len);
  len = std::strlen(arg);
  if (len == 0 || len > kTextMax)
  {
    return 0;
  }
  void *block = object_table::allocate_block(len + 1, kTextBlock);
  if (block == nullptr)
  {
    return 0;
  }
  free_text(text);
  text = static_cast<char *>(block);
  std::memcpy(text, arg, len + 1);
  lua_pushnil(state);
  return 1;
}

// method_set_interval: (uint32)luaL_checknumber; 0 gives no result.
int set_interval(lua_State *state, Push &p)
{
  const std::uint32_t v = clu_d2uiz(luaL_checknumber(state, kArg));
  if (v == 0)
  {
    return 0;
  }
  p.interval = v;
  lua_pushnil(state);
  return 1;
}

// method_push: a full queue drops its oldest notification with OnOverflow, then the new one is queued.
void send(lua_State *state, Push &p)
{
  if (p.queued >= kQueueMax)
  {
    p.queued = static_cast<std::uint8_t>(p.queued - 1);
    grenton::runtime::raise_event(state, p.slot, kEvOverflow);
  }
  p.queued = static_cast<std::uint8_t>(p.queued + 1);
}

// Pushes a text or nil.
void push_text(lua_State *state, const char *text)
{
  if (text == nullptr)
  {
    lua_pushnil(state);
  }
  else
  {
    lua_pushstring(state, text);
  }
}

// execute (img 0x220d8).
int execute_method(lua_State *state)
{
  const lua_Integer method = luaL_checkinteger(state, 2);
  Push *p = self_push(state);
  if (p == nullptr)
  {
    lua_pushnil(state);
    return 1;
  }
  switch (method)
  {
  case kMethodSetMessage:
    return set_text(state, p->message);
  case kMethodSetTitle:
    return set_text(state, p->title);
  case kMethodSetInterval:
    return set_interval(state, *p);
  case kMethodClearMessage:
    free_text(p->message);
    break;
  case kMethodClearTitle:
    free_text(p->title);
    break;
  case kMethodSend:
    send(state, *p);
    break;
  default:
    break;
  }
  lua_pushnil(state);
  return 1;
}

// Getter of class 31 (img 0x220f4); -1 past the table.
int push_results(lua_State *state, int index)
{
  const Push *p = self_push(state);
  if (p == nullptr)
  {
    return -1;
  }
  switch (index)
  {
  case kFeatMessage:
    push_text(state, p->message);
    return 1;
  case kFeatTitle:
    push_text(state, p->title);
    return 1;
  case kFeatLastSend:
    // Nothing was ever sent (no cloud, A-21): LastSendTime of 0 reads nil.
    lua_pushnil(state);
    return 1;
  case kFeatInterval:
    lua_pushinteger(state, static_cast<lua_Integer>(p->interval));
    return 1;
  default:
    return -1;
  }
}

// Setter of class 31: Message, Title and Interval are the methods; LastSendTime answers nil; -1 past the table.
int write_results(lua_State *state, int index)
{
  Push *p = self_push(state);
  if (p == nullptr)
  {
    return -1;
  }
  switch (index)
  {
  case kFeatMessage:
    return set_text(state, p->message);
  case kFeatTitle:
    return set_text(state, p->title);
  case kFeatInterval:
    return set_interval(state, *p);
  case kFeatLastSend:
    lua_pushnil(state);
    return 1;
  default:
    return -1;
  }
}

// Pool check of OBJECT:new(31, ...): nil when 64 objects exist.
bool reserve(lua_State *)
{
  return s_items.count() < kPoolSize;
}

// construct: no texts, interval 1 s and an empty queue.  The 1000 ms timer of the CLU only sends over the cloud
// (on a CLU without a connection it waits), so the panel has none.
void construct(lua_State *, int slot)
{
  Push *p = s_items.find_or_create(slot);
  if (p != nullptr)
  {
    p->slot = static_cast<std::int16_t>(slot);
  }
}

// Reset callback: the objects and their texts of the old script are freed.
void reset()
{
  s_items.clear();
}

} // namespace

// Registers class 31 and its reset.
bool register_plugin()
{
  const grenton::runtime::ClassPlugin plugin{
      .class_id = kClassId,
      .name = kName,
      .features = kFeatures,
      .feature_count = kFeaturesCount,
      .write_results = &write_results,
      .execute = &execute_method,
      .construct = &construct,
      .push_results = &push_results,
      .reserve = &reserve,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_reset(&reset);
}

} // namespace clu_objects::push

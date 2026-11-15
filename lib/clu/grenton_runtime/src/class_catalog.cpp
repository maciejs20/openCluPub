// Catalogue of Lua object classes, modules, tick, poll and reset callbacks and the `global` library functions.
// Plugins register themselves before the grenton task starts (or at the start of a native
// test); afterwards only that task reads the catalogue, so no locking is needed.

#include "class_catalog.h"

#include <cstring>
#include <new>

namespace grenton::runtime
{
namespace
{

// 26 classes are registered today (register_all); 29 keeps three spare.  The table lives in PSRAM (0.2.7).
constexpr int kMaxClasses = 29;
constexpr int kMaxModules = 8;
constexpr int kMaxTicks = 16;
constexpr int kMaxResets = 16;
constexpr int kMaxPollTicks = 4;
// Event observers (the Thermostat only today).
constexpr int kMaxEventObservers = 4;
constexpr int kMaxGlobalFunctions = 4;
// Class variants (class 12 only today).
constexpr int kMaxVariants = 2;

// Class table (kMaxClasses x 48 B = 1.4 KB): allocated by the first register_class() through the host allocator
// (PSRAM on the board, 0.2.7), so it does not take internal RAM for the whole run.  Never freed: the catalogue
// lives as long as the firmware.
ClassPlugin *s_classes = nullptr;
void *(*s_class_alloc)(std::size_t bytes) = nullptr;
int s_class_count = 0;
ModulePlugin s_modules[kMaxModules];
int s_module_count = 0;
void (*s_ticks[kMaxTicks])(lua_State *) = {};
int s_tick_count = 0;
void (*s_resets[kMaxResets])() = {};
int s_reset_count = 0;
void (*s_poll_ticks[kMaxPollTicks])(lua_State *) = {};
int s_poll_tick_count = 0;
EventObserver s_observers[kMaxEventObservers] = {};
int s_observer_count = 0;
// One function of the Lua library `global`.
struct GlobalFunction
{
  const char *name = nullptr;
  int (*fn)(lua_State *) = nullptr;
};
GlobalFunction s_globals[kMaxGlobalFunctions] = {};
int s_global_count = 0;
// One class variant: the class number and the function choosing the plugin of a new object.
struct Variant
{
  int class_id = -1;
  const ClassPlugin *(*choose)(lua_State *state) = nullptr;
};
Variant s_variants[kMaxVariants];
int s_variant_count = 0;

// Allocates and constructs the class table on first use: the host allocator when one was set, the C++ heap
// otherwise (native tests).  false without memory.
bool ensure_classes()
{
  if (s_classes != nullptr)
  {
    return true;
  }
  constexpr std::size_t kBytes = sizeof(ClassPlugin) * kMaxClasses;
  void *mem = s_class_alloc != nullptr ? s_class_alloc(kBytes) : ::operator new(kBytes, std::nothrow);
  if (mem == nullptr)
  {
    return false;
  }
  auto *table = static_cast<ClassPlugin *>(mem);
  for (int i = 0; i < kMaxClasses; ++i)
  {
    new (&table[i]) ClassPlugin();
  }
  s_classes = table;
  return true;
}

} // namespace

// Sets the allocator of the class table; takes effect only before the first register_class().
void set_class_allocator(void *(*allocate)(std::size_t bytes))
{
  s_class_alloc = allocate;
}

// Adds a class to the catalogue. Returns false when the catalogue is full or the class
// number is already taken.
bool register_class(const ClassPlugin &plugin)
{
  if (plugin.class_id < 0 || s_class_count >= kMaxClasses || find_class(plugin.class_id) != nullptr ||
      !ensure_classes())
  {
    return false;
  }
  ClassPlugin &slot = s_classes[s_class_count];
  slot = plugin;
  if (slot.name == nullptr)
  {
    slot.name = "";
  }
  s_class_count += 1;
  return true;
}

// Adds the variant function of a class.  false when the table is full or the class has one already.
bool register_variant(int class_id, const ClassPlugin *(*variant)(lua_State *state))
{
  if (variant == nullptr || s_variant_count >= kMaxVariants || find_variant(class_id) != nullptr)
  {
    return false;
  }
  s_variants[s_variant_count] = Variant{class_id, variant};
  s_variant_count += 1;
  return true;
}

// Variant function of the class, or nullptr.
const ClassPlugin *(*find_variant(int class_id))(lua_State *state)
{
  for (int i = 0; i < s_variant_count; ++i)
  {
    if (s_variants[i].class_id == class_id)
    {
      return s_variants[i].choose;
    }
  }
  return nullptr;
}

// Adds a module to the catalogue. Returns false for an empty or duplicate name, or when full.
bool register_module(const ModulePlugin &plugin)
{
  if (plugin.name == nullptr || plugin.name[0] == '\0' || s_module_count >= kMaxModules)
  {
    return false;
  }
  for (int i = 0; i < s_module_count; ++i)
  {
    if (s_modules[i].name != nullptr && std::strcmp(s_modules[i].name, plugin.name) == 0)
    {
      return false;
    }
  }
  ModulePlugin &slot = s_modules[s_module_count];
  slot = plugin;
  // Null text fields become empty strings so readers never dereference null.
  if (slot.type_id == nullptr)
  {
    slot.type_id = "";
  }
  if (slot.fw_type == nullptr)
  {
    slot.fw_type = "";
  }
  if (slot.fw_api_ver == nullptr)
  {
    slot.fw_api_ver = "";
  }
  s_module_count += 1;
  return true;
}

// Returns the class registered under `class_id`, or nullptr.
const ClassPlugin *find_class(int class_id)
{
  for (int i = 0; i < s_class_count; ++i)
  {
    if (s_classes[i].class_id == class_id)
    {
      return &s_classes[i];
    }
  }
  return nullptr;
}

// Number of registered classes.
int class_count()
{
  return s_class_count;
}

// Class at position `index` in registration order, or nullptr when out of range.
const ClassPlugin *class_at(int index)
{
  if (index < 0 || index >= s_class_count)
  {
    return nullptr;
  }
  return &s_classes[index];
}

// Number of registered modules.
int module_count()
{
  return s_module_count;
}

// Module at position `index` in registration order, or nullptr when out of range.
const ModulePlugin *module_at(int index)
{
  if (index < 0 || index >= s_module_count)
  {
    return nullptr;
  }
  return &s_modules[index];
}

// Registers a tick callback. Registering the same function twice is accepted and ignored.
// Returns false for a null pointer or a full list.
bool register_tick(void (*tick)(lua_State *state))
{
  if (tick == nullptr || s_tick_count >= kMaxTicks)
  {
    return false;
  }
  for (int i = 0; i < s_tick_count; ++i)
  {
    if (s_ticks[i] == tick)
    {
      return true;
    }
  }
  s_ticks[s_tick_count] = tick;
  s_tick_count += 1;
  return true;
}

// Runs every registered tick callback once (one kLuaTimerStepMs step).
void run_ticks(lua_State *state)
{
  if (state == nullptr)
  {
    return;
  }
  for (int i = 0; i < s_tick_count; ++i)
  {
    s_ticks[i](state);
  }
}

// Number of registered tick callbacks.
int tick_count()
{
  return s_tick_count;
}

// Tick callback at `index` in registration order, or nullptr when out of range.
TickFn tick_at(int index)
{
  if (index < 0 || index >= s_tick_count)
  {
    return nullptr;
  }
  return s_ticks[index];
}

// Registers a poll callback (the CLU ON_STORAGE_TICK family). Registering the same function twice is
// accepted and ignored.
bool register_poll_tick(void (*tick)(lua_State *state))
{
  if (tick == nullptr || s_poll_tick_count >= kMaxPollTicks)
  {
    return false;
  }
  for (int i = 0; i < s_poll_tick_count; ++i)
  {
    if (s_poll_ticks[i] == tick)
    {
      return true;
    }
  }
  s_poll_ticks[s_poll_tick_count] = tick;
  s_poll_tick_count += 1;
  return true;
}

// Runs every registered poll callback once; the CLU plugin calls it when its poll countdown ends.
void run_poll_ticks(lua_State *state)
{
  if (state == nullptr)
  {
    return;
  }
  for (int i = 0; i < s_poll_tick_count; ++i)
  {
    s_poll_ticks[i](state);
  }
}

// Registers an event observer; the same function twice is accepted and ignored.  false for a null pointer or
// a full list.
bool register_event_observer(EventObserver observer)
{
  if (observer == nullptr || s_observer_count >= kMaxEventObservers)
  {
    return false;
  }
  for (int i = 0; i < s_observer_count; ++i)
  {
    if (s_observers[i] == observer)
    {
      return true;
    }
  }
  s_observers[s_observer_count] = observer;
  s_observer_count += 1;
  return true;
}

// Calls every registered event observer in registration order.
void notify_event_observers(lua_State *state, int slot, int event, const EventArgs &args)
{
  if (state == nullptr)
  {
    return;
  }
  for (int i = 0; i < s_observer_count; ++i)
  {
    s_observers[i](state, slot, event, args);
  }
}

// Registers a function of the `global` library; the same name twice is accepted and ignored.
bool register_global_function(const char *name, int (*fn)(lua_State *state))
{
  if (name == nullptr || fn == nullptr || s_global_count >= kMaxGlobalFunctions)
  {
    return false;
  }
  for (int i = 0; i < s_global_count; ++i)
  {
    if (std::strcmp(s_globals[i].name, name) == 0)
    {
      return true;
    }
  }
  s_globals[s_global_count] = {name, fn};
  s_global_count += 1;
  return true;
}

// Number of registered `global` functions.
int global_function_count()
{
  return s_global_count;
}

// Name of `global` function `index`, nullptr out of range.
const char *global_function_name(int index)
{
  return index >= 0 && index < s_global_count ? s_globals[index].name : nullptr;
}

// Function of `global` entry `index`, nullptr out of range.
int (*global_function_at(int index))(lua_State *state)
{
  return index >= 0 && index < s_global_count ? s_globals[index].fn : nullptr;
}

// Registers a reset callback. Registering the same function twice is accepted and ignored.
// Returns false for a null pointer or a full list.
bool register_reset(void (*reset)())
{
  if (reset == nullptr || s_reset_count >= kMaxResets)
  {
    return false;
  }
  for (int i = 0; i < s_reset_count; ++i)
  {
    if (s_resets[i] == reset)
    {
      return true;
    }
  }
  s_resets[s_reset_count] = reset;
  s_reset_count += 1;
  return true;
}

// Runs every registered reset callback. The Vm calls this when it starts a new script.
void run_resets()
{
  for (int i = 0; i < s_reset_count; ++i)
  {
    s_resets[i]();
  }
}

} // namespace grenton::runtime

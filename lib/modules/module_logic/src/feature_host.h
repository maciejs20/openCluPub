#pragma once

// Purpose: the interface through which the Lua-free module logic (lib/modules/module_logic) reads and writes the
// feature values of the objects of the running project and raises their events.  Implemented once per engine: on
// the Lua state by the modules_objects adapters (LuaFeatureHost), on the static object table by the static engine.
// An object is addressed by its slot (the object number of the engine; -1 = none: reads fail, writes and events are
// ignored by the host).
// Threads: the grenton task only.  Invariant: a raised event is queued by the host and its handlers run after the
// current logic call returns (lua_cmd_system_event of the CLU), so the logic never re-enters itself.

#include <cstdint>

namespace module_logic
{

// Engine-side access to the objects of the running project.
class FeatureHost
{
public:
  // Integer feature `feature` of object `slot`; false when the object or feature is missing or is text.
  virtual bool read_int(int slot, int feature, std::int64_t &value) = 0;
  // Stores an integer feature; false when the object or feature is missing or is text.
  virtual bool write_int(int slot, int feature, std::int64_t value) = 0;
  // Stores a number (float) feature; false when the object or feature is missing or is text.
  virtual bool write_number(int slot, int feature, double value) = 0;
  // Raises event `event` of object `slot` without an argument.
  virtual void raise(int slot, int event) = 0;
  // Raises event `event` with one integer argument (EVENT_ARGS_INT, F-72).
  virtual void raise_int(int slot, int event, std::int64_t arg) = 0;
  // Raises event `event` with one number argument (EVENT_ARGS_FLOAT).
  virtual void raise_number(int slot, int event, double arg) = 0;
  // Host millisecond clock (wraps; compared wrap-safe by the logic).
  virtual std::uint32_t now_ms() = 0;
  // Serial number of the module of element `slot` (0 = none: the element is never reported to the bridge).
  virtual std::uint32_t module_sn(int slot) = 0;
  // Number of element `slot` within its class (the fourth argument of OBJECT:new); 0 when unknown.
  virtual std::uint8_t element_number(int slot) = 0;
  // Slot of the element of class `class_id` of module `sn` with number `number`; -1 when the project has none.
  virtual int find_element(int class_id, std::uint32_t sn, std::uint8_t number) = 0;
  // Feature `feature` of the CLU object (class 0) as a number; 0 when the CLU object or the feature is missing.
  virtual double clu_feature(int feature) = 0;

protected:
  ~FeatureHost() = default;
};

} // namespace module_logic

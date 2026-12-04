#pragma once

// State of the Lua engine in the project engine report (/api/status grenton.script, /health/ready script, docs/api.md):
// the pure mapping of the module's Lua state to the fields of the report.  Header
// only: the Lua engine's status code is its one caller, so an image without Lua carries none of it.
// Thread-safety: pure functions on values; any task.

#include <cstdint>

namespace grenton::runtime::lua_report
{

// Inputs read by the grenton task: the snapshot's load state and the opened Vm.
struct Input
{
  bool files_ok = false;     // the file store is usable
  bool loaded = false;       // the scripts or the CLU emergency script run (Snapshot::lua_loaded)
  bool emergency = false;    // the CLU emergency script runs (Snapshot::lua_emergency set)
  bool read_error = false;   // emergency cause: a stored project file could not be read
  bool gate_float = false;   // emergency cause: a GATE ModbusRTU object with float 16/48
  bool no_project = false;   // emergency cause: no a:\MAIN.LUA stored (A-130)
  bool interpreter_failed = false; // the Vm could not be created at start (no memory): nothing can load
  bool emergency_failed = false;   // the last load ended with the CLU emergency script failing too
  bool vm_open = false;      // the Vm exists and is opened
  bool vm_ready = false;     // Vm::ready(): OnInit ran, or over 3000 ms into emergency mode (F-43)
  int vm_objects = 0;        // Vm::object_count()
};

// Report fields; `objects` is 0 without an opened Vm, `load_error` a static string.
struct State
{
  bool loaded = false;
  bool emergency = false;
  bool ready = false;
  const char *load_error = "none";
  std::uint16_t objects = 0;
};

// Load failure id: "no_files", "no_interpreter" (no Vm), while the emergency script runs its cause "read_error",
// "no_project" (no MAIN.LUA stored), "gate_modbus_float", "load_error", "emergency_failed" when that script failed
// too (Z-893); otherwise "none".
constexpr const char *load_error_id(const Input &in)
{
  if (!in.files_ok)
  {
    return "no_files";
  }
  if (in.interpreter_failed)
  {
    return "no_interpreter";
  }
  if (!in.emergency)
  {
    return in.emergency_failed ? "emergency_failed" : "none";
  }
  if (in.read_error)
  {
    return "read_error";
  }
  if (in.no_project)
  {
    return "no_project";
  }
  return in.gate_float ? "gate_modbus_float" : "load_error";
}

// The report fields of `in`: `ready` is the gate of a req: frame on the Lua engine (an opened and ready Vm); `loaded`
// and `emergency` are the snapshot's own values, so they always equal lua_loaded and lua_emergency.  Objects saturate
// at 16 bits; a negative count reads 0.
constexpr State map(const Input &in)
{
  State s;
  s.loaded = in.loaded;
  s.emergency = in.emergency;
  s.ready = in.vm_open && in.vm_ready;
  s.load_error = load_error_id(in);
  if (in.vm_open && in.vm_objects > 0)
  {
    s.objects = static_cast<std::uint16_t>(in.vm_objects < 0xFFFF ? in.vm_objects : 0xFFFF);
  }
  return s;
}

} // namespace grenton::runtime::lua_report

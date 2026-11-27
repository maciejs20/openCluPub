#pragma once

// Registry of the object class registrations of one run.  It knows no class: the caller passes the registration
// functions (CLU identity: clu_builtin::register_classes and the board's extras such as SmartPanel; GATE identity:
// its list), so an image links only the class libraries it registers (rule G5 – the library never sees the board).
// The ESP32 loads no code at run time.
// Call from one thread, before the first OBJECT:new: from grenton::start() (grenton task) or from a native test.
// Invariant: every registration function is registered at most once (at most 12 distinct functions per run).

#include <cstddef>
#include <cstdint>

namespace clu_registry
{

// Registration function of an extra class plugin (e.g. smartpanel::register_plugin); false = catalogue refused it.
using Registration = bool (*)();

// Object Manager identity of openClu (D-01, operator M-A 2026-10-14): CLU_ZWAVE_2 with its virtual classes and
// TF-Bus modules (clu_builtin), CLU_GATE_MODBUS (GATE CLU object, GATE Timer, Modbus) or CLU_GATE_ALARM (GATE ALARM
// CLU object, GATE Timer, Satel and Jablotron classes, docs/gate-alarm/alarm.md); every one comes as `extra`.
enum class Identity : std::uint8_t
{
  Clu,
  GateModbus,
  GateAlarm,
};

// Registers each of the `n` functions of `extra` not registered before (null entries skipped); `identity` is kept
// for the call sites and changes nothing.  Returns false when a plugin did not enter the catalogue (full or duplicate
// class number), the record of 12 done functions is full, or `extra` is null with n > 0.  One identity per run: the
// catalogue is never mixed.
bool register_all(Identity identity, const Registration *extra, std::size_t n);

// Returns the address from OBJECT:new(0, ip, …) read during the last script load.
// Encoding: high byte = first octet (0xC0000264 = 192.0.2.100); 0 = no class-0 object or scripts not loaded.
std::uint32_t declared_clu_ip_u32();

// Clears the stored address (call before loading the scripts).
void reset_declared_clu_ip();

} // namespace clu_registry

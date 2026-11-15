#pragma once

// Compile-time registry of the built-in object classes (clu_objects, modules_objects).  A new class = its
// directory and one call in clu_registry.cpp; the ESP32 loads no code at run time.  Classes that exist only on
// some boards (SmartPanel) are not linked here: the caller passes their registration functions (rule G5 – the
// library never sees the board).
// Call from one thread, before the first OBJECT:new: from grenton::start() (grenton task) or from a native test.
// Invariant: the built-in classes and every extra registration function are registered at most once.

#include <cstddef>
#include <cstdint>

namespace clu_registry
{

// Registration function of an extra class plugin (e.g. smartpanel::register_plugin); false = catalogue refused it.
using Registration = bool (*)();

// Object Manager identity of the panel (D-01, operator M-A 2026-10-14): CLU_ZWAVE_2 with its virtual classes and
// TF-Bus modules, or CLU_GATE_MODBUS, whose classes (GATE CLU object, GATE Timer, Modbus) come only as `extra`.
enum class Identity : std::uint8_t
{
  Clu,
  GateModbus,
};

// Registers the built-in classes (once, only for Identity::Clu) and each of the `n` functions of `extra` not
// registered before.  Returns false when a plugin did not enter the catalogue (full or duplicate class number) or
// `extra` is null with n > 0.  One identity per run: the catalogue is never mixed.
bool register_all(Identity identity, const Registration *extra, std::size_t n);

// register_all(Identity::Clu, extra, n).
bool register_all(const Registration *extra, std::size_t n);

// Returns the address from OBJECT:new(0, ip, …) read during the last script load.
// Encoding: high byte = first octet (0xC0000264 = 192.0.2.100); 0 = no class-0 object or scripts not loaded.
std::uint32_t declared_clu_ip_u32();

// Clears the stored address (call before loading the scripts).
void reset_declared_clu_ip();

} // namespace clu_registry

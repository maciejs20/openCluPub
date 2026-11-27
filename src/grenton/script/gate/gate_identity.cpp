// CLU_GATE_MODBUS identity of the grenton module (features rs485 + modbus and Lua, scripts/build/features.py
// "rs485_modbus" and "lua"):
// registration of the GATE classes (lib/clu/gate_objects) and the start cause behind the GATE ResetReason.  The rest
// of GATE mode (no module list, GATE type numbers in the generated files, firmware text) asks grenton::gate_mode().
// Grenton task only.

#include "grenton/script/script.h"

#include "clu_registry.h"
#include "gate_modbus_objects.h"

namespace grenton::internal
{

// Registers the GATE CLU object, the GATE Timer and the ModbusRTU object (no CLU, module or SmartPanel classes) and
// gives the ModbusRTU objects their RS-485 port.
bool register_gate_classes()
{
  install_gate_modbus_port();
  return clu_registry::register_all(clu_registry::Identity::GateModbus, gate_objects::kRegistrations,
                                    gate_objects::kRegistrationCount);
}

// The GATE start cause (gate_objects::start_cause, shared with the GATE ALARM identity) from the boot reset.
void note_gate_start(bool first_after_boot)
{
  gate_objects::set_start_cause(gate_objects::start_cause(first_after_boot, boot_after_crash()));
}

// The GATE MODBUS firmware text of gate_objects.
const char *gate_firmware_text()
{
  return gate_objects::kFirmwareVersion;
}

} // namespace grenton::internal

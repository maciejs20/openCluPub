// CLU_GATE_MODBUS identity of the grenton module (features rs485 + modbus and Lua, scripts/build/features.py
// "rs485_modbus" and "lua"):
// registration of the GATE classes (lib/clu/gate_objects) and the start cause behind the GATE ResetReason.  The rest
// of GATE mode (no module list, GATE type numbers in the generated files, firmware text) asks grenton::gate_mode().
// Grenton task only.

#include "grenton/script/script.h"

#include <esp_system.h>

#include "clu_registry.h"
#include "core/supervisor.h"
#include "gate_objects.h"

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

// First start after boot: a panic or watchdog reset counts as an exception, any other reset as a power-on; every
// later load is a configuration reload (Z-539: which events the GATE counts as which is not stated).
void note_gate_start(bool first_after_boot)
{
  gate_objects::StartCause cause = gate_objects::StartCause::ConfigReload;
  if (first_after_boot)
  {
    switch (supervisor::reset_reason())
    {
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
      cause = gate_objects::StartCause::Exception;
      break;
    default:
      cause = gate_objects::StartCause::PowerOn;
      break;
    }
  }
  gate_objects::set_start_cause(cause);
}

// The GATE MODBUS firmware text of gate_objects.
const char *gate_firmware_text()
{
  return gate_objects::kFirmwareVersion;
}

} // namespace grenton::internal

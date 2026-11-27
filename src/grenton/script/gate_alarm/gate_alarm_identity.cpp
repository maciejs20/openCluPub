// CLU_GATE_ALARM identity of the grenton module (the gatealarm firmware class, scripts/build/features.py "gate_alarm",
// docs/gate-alarm/alarm.md 1.3, 9.1): registration of the GATE ALARM classes (lib/clu/clu_gate_alarm_objects with the
// GATE ALARM CLU object and the GATE Timer of lib/clu/gate_objects), the start cause behind the GATE ResetReason and
// the GATE ALARM firmware text.  No alarm port is installed until the alarm bridge exists, so the Satel objects read
// "no connection".  The rest of GATE mode asks grenton::gate_mode(), constant true in this image.
// Grenton task only (the firmware text: any task).

#include "grenton/script/script.h"

#include "clu_registry.h"
#include "gate_alarm_objects.h"

namespace grenton::internal
{

// Registers the GATE ALARM CLU object, the GATE Timer, the Satel classes and the Jablotron stubs (no CLU, module or
// SmartPanel classes).
bool register_gate_alarm_classes()
{
  return clu_registry::register_all(clu_registry::Identity::GateAlarm, gate_alarm_objects::kAlarmRegistrations,
                                    gate_alarm_objects::kAlarmRegistrationCount);
}

// The GATE start cause (gate_objects::start_cause, shared with the GATE MODBUS identity) from the boot reset.
void note_gate_start(bool first_after_boot)
{
  gate_objects::set_start_cause(gate_objects::start_cause(first_after_boot, boot_after_crash()));
}

// The GATE ALARM firmware text of gate_objects.
const char *gate_alarm_firmware_text()
{
  return gate_objects::kAlarmFirmwareVersion;
}

} // namespace grenton::internal

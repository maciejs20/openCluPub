#pragma once

// Purpose: public API of the GATE classes shared by every GATE identity (docs/gate-modbus/modbus.md sections 2-3): the
// GATE CLU object (class 0, fv578 table), the GATE Timer (class 6, object_gate_timer_v2.xml), the start cause behind
// ResetReason and the model (gate_model.h).  The Modbus classes of CLU_GATE_MODBUS and its registration list are in
// lib/clu/clu_gate_modbus_objects (gate_modbus_objects.h), so an image without Modbus leaves them out.
// Threads: register_* and set_start_cause() from the grenton task (or a native test) before the script load; the
// plugins run on the grenton task only.

#include "gate_model.h"

namespace gate_objects
{

// Registers the GATE CLU object (class 0) with its tick and reset; false when the catalogue refused it.
bool register_clu();

// Registers the GATE CLU object (class 0) of CLU_GATE_ALARM (its fv578 table without TelnetBusLogLevel and
// ModbusMasterFrameSpace, firmware text kAlarmFirmwareVersion) with its tick and reset; false when the catalogue
// refused it.  One of register_clu() and register_alarm_clu() per run.
bool register_alarm_clu();

// Registers the GATE Timer (class 6) with its tick and reset; false when the catalogue refused it.
bool register_timer();

// Cause of the coming script start, read by ResetReason (feature 26) of the GATE CLU object.  The host sets it
// before every script load.
void set_start_cause(StartCause cause);

} // namespace gate_objects

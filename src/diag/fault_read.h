#pragma once

// Internal readers of the fault evaluation pass (diag/faults.cpp): each fills the input structure of one area of
// lib/diag/diag_faults from the public getters of the owning modules (no logic beyond reading and copying) under
// `if constexpr` of its board features. Only the app loop calls them; state they keep between passes lives in the
// ReadHold of the fault block (allocated once with it by faults::start()).

#include "fault_eval.h"
#include "grenton/grenton.h"

namespace faults
{

// Last values of the reads guarded by a lock wait that can run out (kept when a pass misses the lock, so a busy
// lock does not clear and re-raise a fault). App loop only.
struct ReadHold
{
  bool value_ports_no_data = false; // grenton::copy_value_port_issues total above zero
  bool lua_error = false;           // grenton::copy_lua_errors count above zero
  // Plugin areas (read_bus).
  TextPool pool;                         // per-instance source texts of the pass (reset by read_bus)
  CounterRise rs485_rise[kMaxRs485] = {}; // timeouts of each RS485 bus position (rs485.noReply)
  bool pins_read = false;                // the pin conflict list below was computed once
  uint16_t pins_rev = 0;                 // board revision it was computed for
  uint8_t pin_count = 0;
  uint8_t pin_gpio[kMaxNames] = {};      // pins claimed by two plugins
  // Gate area (read_gate).
  grenton::GateAlarmStatus alarm;        // last GATE ALARM status read (running false until the first read)
};

// Inputs of the plugin areas plugin, mqtt, onewire, rs485 and modbus with their 1.21.0 health inputs
// (fault_read_bus.cpp); `now_ms` is the uptime of the pass. Only with the `clu` feature (plugin host).
void read_bus(PluginInputs &p, ReadHold &hold, uint32_t now_ms);

// CLU emulation inputs from the held Grenton snapshot `g` (it lives in the fault
// block, so the names it lends stay valid until evaluate() returns). Only with the `clu` feature.
void read_clu(Inputs &in, const grenton::Snapshot &g, ReadHold &hold);

// Inputs of the area gate from the held Grenton snapshot `s` (the float object's name it lends stays valid until
// evaluate() returns), the GATE getters and bus rs485-1 (fault_read_gate.cpp). Only with the `clu` feature.
void read_gate(GateInputs &g, const grenton::Snapshot &s, ReadHold &hold);

// Inputs of the area tfbus: the 1.21.0 health kind and reason, the anomaly bits and the start flags
// (fault_read_gate.cpp). Fills nothing outside the tfbus image.
void read_tfbus(TfbusInputs &t);

} // namespace faults

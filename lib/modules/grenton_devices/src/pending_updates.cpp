// Applying a queued port-output update to the output state (pending_updates.h, Z-933 G-02).  Part of
// lib/modules/grenton_devices; pure logic, no I/O.

#include "pending_updates.h"

namespace grenton::devices
{

// Writes the Lua value of DOUT `number` of module `sn` into value[] of its port.  false = no such module or port.
bool set_output_value(Outputs &outputs, uint32_t sn, uint8_t number, int32_t value)
{
  for (uint8_t m = 0; m < outputs.count; ++m)
  {
    OutputModule &module = outputs.modules[m];
    if (module.sn != sn)
    {
      continue;
    }
    uint8_t position = 0;
    if (!port_of_object(module.type, ObjectClass::Dout, number, position) || position >= module.port_count)
    {
      return false;
    }
    module.value[position] = value;
    return true;
  }
  return false;
}

// Dispatches one update by kind; returns the sequence counters it moves.  Caller holds the port-outputs lock.
AppliedSeq apply_pending(Outputs &outputs, const PendingUpdate &update)
{
  AppliedSeq seq;
  switch (update.kind)
  {
  case PendingKind::DoutValue:
    seq.outputs = set_output_value(outputs, update.sn, update.number, static_cast<int32_t>(update.value));
    break;
  case PendingKind::AoutLevel:
    seq.outputs = set_output_level(outputs, update.sn, update.number, update.value);
    break;
  case PendingKind::DinState:
    seq.inputs = set_din_value(outputs, update.sn, update.number, update.value != 0.0);
    break;
  case PendingKind::DinInertia:
    seq.outputs = set_din_inertia(outputs, update.sn, update.number, static_cast<uint8_t>(update.value));
    break;
  case PendingKind::ClearInertia:
    clear_din_inertia(outputs);
    seq.outputs = true;
    break;
  }
  return seq;
}

} // namespace grenton::devices

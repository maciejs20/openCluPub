#pragma once

// Purpose: the CLU bound of object slots of one script run, shared by both engines and the module logic
// (lib/modules/module_logic) that keeps per-slot state.  Header only; any thread.

namespace grenton::runtime
{

// Maximum number of object slots in one Vm run.  Must match Vm::kMaxStubs in req_eval.h.
// Plugins that need per-slot storage (DOUT auto-off, DIN press) use this as the array bound.
constexpr int kVmSlotCap = 400;

} // namespace grenton::runtime

// JSON of the IO_MODULE_DIN_8 model state (tfbus_io8_status.h).
#include "tfbus_io8_status.h"

namespace tfbus::status
{

// Every field of the IO8 state.
void io8_json(const Io8Status &s, JsonObject out) noexcept
{
  out["inputs"] = s.inputs;
  out["reported"] = s.reported;
  out["outputs"] = s.outputs;
  out["dl_active"] = s.dl_active;
  out["direct"] = s.direct;
  out["mains_hz"] = s.mains_hz;
  out["outputs_failed"] = s.outputs_failed;
  out["output_writes"] = s.output_writes;
  out["output_failures"] = s.output_failures;
}

// The summary fields.
void io8_summary_json(const Io8Status &s, JsonObject out) noexcept
{
  out["din"] = s.inputs;
  out["dout"] = s.outputs;
  out["dl_active"] = s.dl_active;
}

}  // namespace tfbus::status

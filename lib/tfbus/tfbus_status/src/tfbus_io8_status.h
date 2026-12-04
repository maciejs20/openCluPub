#pragma once

// The IO_MODULE_DIN_8 model as the TF-Bus status snapshot shows it (tfbus_snapshot.h, docs/api.md GET /api/tfbus
// "io8" and the io8 fields of /api/status "tfbus"): inputs, outputs, DistributedLogic mode, the stored settings
// without effect and the output write state.
//
// Plain value type, no heap; the JSON writers are pure.  Threads: filled by the tfbus task, copied by any task.

#include <ArduinoJson.h>

#include <cstdint>

namespace tfbus::status
{

// The IO8 model state (`present` false for another type).
struct Io8Status
{
  bool present = false;          // the configured type is IO_MODULE_DIN_8 and its model runs
  uint8_t inputs = 0;            // filtered inputs, bit n = DIN n+1
  uint8_t reported = 0;          // the mask the STATUS reply reports (latched)
  uint8_t outputs = 0;           // commanded outputs, bit n = DOUT n+1
  bool dl_active = false;        // DistributedLogic mode (no CLU contact for more than 5 s)
  uint8_t direct = 0;            // outputs marked direct by SET_VOLTAGE_TYPE (stored without effect, A-133)
  uint8_t mains_hz = 0;          // SET_FREQUENCY value (stored without effect, A-133)
  bool outputs_failed = false;   // the last write of the outputs to the board failed (anomaly outputs_failed)
  uint32_t output_writes = 0;    // output writes to the board since start
  uint32_t output_failures = 0;  // failed output writes since start
};

// GET /api/tfbus "io8": inputs, reported, outputs, dl_active, direct, mains_hz, outputs_failed, output_writes,
// output_failures.
void io8_json(const Io8Status &s, JsonObject out) noexcept;

// The io8 fields of the /api/status "tfbus" summary: din, dout, dl_active.
void io8_summary_json(const Io8Status &s, JsonObject out) noexcept;

}  // namespace tfbus::status

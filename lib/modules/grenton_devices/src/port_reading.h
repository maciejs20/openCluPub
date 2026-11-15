#pragma once

// Current value of every port of a module as the emulated module holds it, for the panel's diagnostic view
// (GET /api/grenton/ports, docs/api.md) and the MQTT port mirror (lib/plugins/mqtt_model).  Part of
// lib/modules/grenton_devices; pure logic over the output state (devices::Outputs), no I/O.
//
// Threads: none of its own.  The caller holds the lock that guards the Outputs it passes (the port-outputs mutex of
// the grenton module) for the time of the call; the results are plain copies.
// Invariant: a port without a value (a value input no data source reported, a value that is not finite, a position
// out of range) is ReadingKind::None, never a 0 (CLAUDE.md §4: no filler shown as a real value).

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

#include "grenton_devices.h"

namespace grenton::devices
{

// What a reading holds.
enum class ReadingKind : uint8_t
{
  None = 0, // no value known (shown as „–”, JSON null)
  Binary,   // DIN / DOUT state: `value` 0 or 1
  Number,   // numeric port (supply voltage, AnalogIN / AnalogOUT, temperature, light) in its unit
};

// One port value.
struct PortReading
{
  ReadingKind kind = ReadingKind::None;
  double value = 0.0;
};

// Value of the port at `position` of `mod`: DOUT / DIN value[] (non-zero = 1); AnalogOUT level[]; the supply voltage
// and the supply AnalogIN of an ANALOG_DIN without a binding `supply_volts` (the fixed reading the objects carry,
// A-4 / N-8); any other value input level[] only while a data source reported it (reported[]).  None for a position
// out of range, an unknown type, an unreported value input or a value that is not finite.
PortReading port_reading(const OutputModule &mod, uint8_t position, double supply_volts);

// The readings of one module: its SN and one reading per port of its type (index = position in the port list).
struct ModuleReadings
{
  uint32_t sn = 0;
  uint8_t count = 0;
  PortReading port[kMaxPortsPerModule];
};

// Fills `out` from module `index` of `outputs`; false when `index` is past the last module (`out` untouched).
bool module_readings(const Outputs &outputs, uint8_t index, double supply_volts, ModuleReadings &out);

// Writes `readings` into `obj` as {"sn": <SN>, "v": [...]}: one element per port, 0 / 1 for Binary, the number for
// Number (rounded to a thousandth), null for None.
void readings_to_json(const ModuleReadings &readings, JsonObject obj);

} // namespace grenton::devices

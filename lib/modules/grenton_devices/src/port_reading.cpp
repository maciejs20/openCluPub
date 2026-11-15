// Port values of the output state (port_reading.h): which array of OutputModule holds the value of a port, the
// fixed supply reading and the JSON form of one module.  Pure logic of lib/modules/grenton_devices.

#include "port_reading.h"

#include <cmath>

namespace grenton::devices
{
namespace
{

// Resolution of a Number in the JSON form: a thousandth, finer than every catalogue unit needs (AnalogIN / OUT in
// hundredths of a volt, 1-Wire temperature 1/16 °C shown to a tenth).
constexpr double kJsonStep = 0.001;

} // namespace

// Reads the value of one port by its kind (see the header); the supply rule goes before the reported check because
// the supply voltage has no data source.
PortReading port_reading(const OutputModule &mod, uint8_t position, double supply_volts)
{
  PortReading r;
  PortView port;
  if (position >= mod.port_count || !port_at(mod.type, position, port))
  {
    return r;
  }
  if (port.kind == PortKind::In || port.kind == PortKind::Out)
  {
    r.kind = ReadingKind::Binary;
    r.value = mod.value[position] != 0 ? 1.0 : 0.0;
    return r;
  }
  double value = 0.0;
  // A port without a value channel leaves `info` at ValueKind::None, so the result needs no separate check.
  ValueInfo info;
  static_cast<void>(value_info(mod.type, position, info));
  if (port.kind == PortKind::ValueOut)
  {
    value = mod.level[position];
  }
  else if (info.kind == ValueKind::Voltage || unbound_supply_port(mod, position))
  {
    value = supply_volts;
  }
  else if (mod.reported[position])
  {
    value = mod.level[position];
  }
  else
  {
    return r;
  }
  // A value that is not finite has no JSON number and no meaning on the page: no value.
  if (!std::isfinite(value))
  {
    return r;
  }
  r.kind = ReadingKind::Number;
  r.value = value;
  return r;
}

// Copies the SN and the reading of every port of module `index`.
bool module_readings(const Outputs &outputs, uint8_t index, double supply_volts, ModuleReadings &out)
{
  // An Outputs without a module array has count 0 (grenton_devices.h), so the index check covers it.
  if (index >= outputs.count)
  {
    return false;
  }
  const OutputModule &mod = outputs.modules[index];
  out.sn = mod.sn;
  out.count = mod.port_count < kMaxPortsPerModule ? mod.port_count : static_cast<uint8_t>(kMaxPortsPerModule);
  for (uint8_t p = 0; p < out.count; ++p)
  {
    out.port[p] = port_reading(mod, p, supply_volts);
  }
  return true;
}

// {"sn": .., "v": [..]}: a Binary reading as the integer 0 / 1 and a Number rounded to kJsonStep, so the reply stays
// short (no float noise such as 0.30000000000000004 from Lua arithmetic).
void readings_to_json(const ModuleReadings &readings, JsonObject obj)
{
  obj["sn"] = readings.sn;
  JsonArray v = obj["v"].to<JsonArray>();
  // A count above the array (a caller's struct, not module_readings) is cut to the array.
  const uint8_t count = readings.count < kMaxPortsPerModule ? readings.count : static_cast<uint8_t>(kMaxPortsPerModule);
  for (uint8_t p = 0; p < count; ++p)
  {
    const PortReading &r = readings.port[p];
    if (r.kind == ReadingKind::Binary)
    {
      v.add(r.value != 0.0 ? 1 : 0);
    }
    else if (r.kind == ReadingKind::Number)
    {
      v.add(std::round(r.value / kJsonStep) * kJsonStep);
    }
    else
    {
      // None, and any other byte: no value, so the positions of the later ports stay right.
      v.add(nullptr);
    }
  }
}

} // namespace grenton::devices

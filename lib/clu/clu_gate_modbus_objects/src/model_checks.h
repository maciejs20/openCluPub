#pragma once

// Value checks shared by the GATE Modbus object models (modbus_rtu/rtu_model.cpp, modbus_slave/slave_model.cpp):
// the TransmissionSpeed list of the object XML and the whole-number range test.  Internal header of
// gate_modbus_objects; pure inline functions, no state, any thread.

#include <cmath>
#include <cstdint>

namespace gate_objects::checks
{

// TransmissionSpeed list of the XML (ModbusRTU and the slave objects share it).
constexpr std::uint32_t kSpeeds[] = {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200};

// True when `v` is a whole number within [lo, hi].
inline bool whole_in(double v, double lo, double hi)
{
  return v >= lo && v <= hi && std::floor(v) == v;
}

// True for a speed of the XML list.
inline bool speed_listed(double v)
{
  for (const std::uint32_t s : kSpeeds)
  {
    if (v == static_cast<double>(s))
    {
      return true;
    }
  }
  return false;
}

} // namespace gate_objects::checks

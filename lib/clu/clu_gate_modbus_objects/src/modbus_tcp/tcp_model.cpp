// Purpose: pure decisions of the GATE ModbusClient (205) and ModbusServer (206) objects (see tcp_model.h).
// No state; any thread.

#include "modbus_tcp/tcp_model.h"

#include <cmath>
#include <cstring>

namespace gate_objects::tcp
{

// Offset mapping inside 2-22.
int rtu_index(int index)
{
  return index >= kFirstRegisterFeature && index <= kLastClientFeature ? index + kRtuIndexOffset : -1;
}

// csv object_modbus_client_v1.xml: DeviceAddress 255, ResponseTimeout 1500; the rest as ModbusRTU.
rtu::Config client_defaults()
{
  constexpr std::uint8_t kClientDevice = 255;
  constexpr std::uint16_t kClientTimeoutMs = 1500;
  rtu::Config c;
  c.device = kClientDevice;
  c.timeout_ms = kClientTimeoutMs;
  return c;
}

// csv object_modbus_server_v1.xml: DeviceAddress 255; the rest as ModbusSlaveRTU.
slave::Config server_defaults()
{
  constexpr std::uint8_t kServerDevice = 255;
  slave::Config c;
  c.device = kServerDevice;
  return c;
}

// Copied with its terminator when it fits.
bool set_address(char (&address)[kAddressCap], const char *text)
{
  const std::size_t n = std::strlen(text);
  if (n >= kAddressCap)
  {
    return false;
  }
  std::memcpy(address, text, n + 1);
  return true;
}

// Whole numbers 1-65535.
bool set_port(std::uint16_t &port, double value)
{
  constexpr double kPortMax = 65535;
  if (std::floor(value) != value || value < 1 || value > kPortMax)
  {
    return false;
  }
  port = static_cast<std::uint16_t>(value);
  return true;
}

} // namespace gate_objects::tcp

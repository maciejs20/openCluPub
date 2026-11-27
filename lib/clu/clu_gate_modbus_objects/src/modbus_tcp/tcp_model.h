#pragma once

// Purpose: pure decisions of the GATE Modbus TCP objects ModbusClient (class 205, object_modbus_client_v1.xml) and
// ModbusServer (class 206, object_modbus_server_v1.xml), docs/gate-modbus/modbus.md 8.4, without Lua: the feature
// indices, the mapping of the ModbusClient register features onto the ModbusRTU ones (the same features, M:6039-6042),
// the client defaults, and the SocketAddress and Port features.
// No state; any thread.

#include <cstddef>
#include <cstdint>

#include "modbus_rtu/rtu_model.h"
#include "modbus_slave/slave_model.h"

namespace gate_objects::tcp
{

// ModbusClient features of object_modbus_client_v1.xml: SocketAddress 1; DeviceAddress 2 … ErrorCode 22 are the
// ModbusRTU features 5 … 25 (index + 3; 6 and 10 do not exist, like ModbusRTU 9 and 13).
inline constexpr int kSocketAddress = 1;
inline constexpr int kFirstRegisterFeature = 2;
inline constexpr int kLastClientFeature = 22;
inline constexpr int kRtuIndexOffset = 3;

// ModbusServer features of object_modbus_server_v1.xml: Port 1; DeviceAddress 2 … RawValue 11 are the ModbusSlaveRTU
// features of the same index; SetValue 0 and OnValueChange 0 as there.
inline constexpr int kPort = 1;

// Longest SocketAddress kept ("255.255.255.255:65535" has 21 characters).
inline constexpr std::size_t kAddressCap = 32;

// ModbusRTU feature index of ModbusClient feature `index`; -1 for SocketAddress and indices outside 2-22.
int rtu_index(int index);

// ModbusRTU configuration with the ModbusClient defaults of the csv: DeviceAddress 255, ResponseTimeout 1500.
rtu::Config client_defaults();

// ModbusSlaveRTU configuration with the ModbusServer defaults of the csv: DeviceAddress 255.
slave::Config server_defaults();

// Stores SocketAddress `text`; false (unchanged) for a text of kAddressCap or more characters.  The text is checked
// only when a transaction starts (an unusable one ends it with ErrorCode -6, Z-538).
bool set_address(char (&address)[kAddressCap], const char *text);

// Stores Port when `value` is an integer 1-65535; false (unchanged) otherwise (the XML gives no range, Z-538).
bool set_port(std::uint16_t &port, double value);

} // namespace gate_objects::tcp

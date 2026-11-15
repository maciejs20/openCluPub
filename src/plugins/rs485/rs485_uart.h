#pragma once

// ESP-IDF UART calls of the RS485 transport (docs/clu-plugins.md 15): driver install in RS485 half-duplex mode,
// removal, serial parameters, one write, the transmitter-empty check and one read.  Every call is non-blocking
// (zero wait) and returns the ESP-IDF result; the caller (rs485_plugin.cpp) logs it with esp_err_to_name once per
// failure.  Internal to src/plugins/rs485/; cluio task only.

#include <cstddef>
#include <cstdint>

#include <esp_err.h>

#include "modbus_bus.h"
#include "modbus_frame.h"

namespace plugins::rs485::uart
{

// Port and pins of one bus; -1 = no DE line (automatic-direction transceiver).
struct Pins
{
  int port = 1;
  int tx = -1;
  int rx = -1;
  int de = -1;
};

// Installs the driver (rings cfg::kRs485RxRingBytes / kRs485TxRingBytes in internal RAM, no event queue), sets
// `serial`, routes the pins (DE = RTS) and selects UART_MODE_RS485_HALF_DUPLEX.  On a failure the driver is
// removed again; `step` names the failed call for the log.
esp_err_t install(const Pins &p, const modbus_rtu::SerialParams &serial, const char *&step);

// Removes the driver and returns the bus' own GPIOs (not the board transceiver lines) to their reset state; the
// first failed call's result.
esp_err_t remove(const Pins &p, bool own_pins);

// Sets the fields of `serial` named by `changes` (modbus_rtu::kSetBaud / kSetParity / kSetStop).
esp_err_t apply_serial(int port, uint8_t changes, const modbus_rtu::SerialParams &serial);

// Drops what the receiver holds, then copies `frame` into the TX ring (it always fits: one frame in flight).
esp_err_t write(int port, const uint8_t *frame, std::size_t n);

// ESP_OK when the transmitter is empty, ESP_ERR_TIMEOUT while it still sends.
esp_err_t tx_done(int port);

// Reads what has arrived, at most `cap` bytes, without waiting; `got` = bytes read.
esp_err_t read(int port, uint8_t *buf, std::size_t cap, std::size_t &got);

} // namespace plugins::rs485::uart

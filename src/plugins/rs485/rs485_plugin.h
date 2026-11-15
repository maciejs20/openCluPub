#pragma once

// RS485 / Modbus RTU transport (docs/clu-plugins.md 15): internal interface between the transport and the cluio
// task.  Not API for the rest of the firmware (outside the module only plugins/plugins.h: rs485_submit, rs485_take,
// rs485_cancel, rs485_view, rs485_slave_*).
//
//   rs485_plugin.cpp - bus life cycle from the bus files (live on a board revision change), one transaction per
//                      bus through the lib/proto/modbus_rtu state machine, the request queues, the statistics
//   rs485_slave.cpp  - the GATE slave map (published by the grenton task, served by cluio) under its own lock
//   rs485_uart.cpp   - the ESP-IDF UART calls
//
// Threads: init(), step() and the slave:: functions below from the cluio task only.  Lock order: the transport lock
// and the slave map lock are never held together.

#include <cstddef>
#include <cstdint>

#include "modbus_frame.h"
#include "modbus_slave.h"

namespace plugins::rs485
{

// Creates the lock of the queues and statistics.  A bus' state (driver, queue, transaction) is allocated in PSRAM
// only while the bus is enabled.  Called once at the start of the cluio task.
void init();

// One step: applies a changed bus configuration, then at most one UART operation per bus (write a request, or read
// what arrived) and the deadline check.  Called from every cluio loop.
void step(uint32_t now_ms);

namespace slave
{

// Creates the lock of the slave map.  Called once by init().
void init();

// Wanted slave role: `active` and its `serial` format; both unchanged when the lock is busy.
void role(bool &active, modbus_rtu::SerialParams &serial);

// Serves request `frame` from the map (SlaveMap::serve); a busy lock answers Silent (the master retries).
modbus_rtu::ServeResult serve(const uint8_t *frame, std::size_t len, uint8_t *out, std::size_t cap,
                              std::size_t &out_len, uint8_t &exception);

// True when the last publish could not allocate its copy (dashboard).  Any task.
bool map_failed();

} // namespace slave

} // namespace plugins::rs485

#pragma once

// Own I2C buses of the PCF857x plugin (docs/clu-plugins.md 14.1): one TwoWire controller per enabled entry of
// /plugins/i2c.json.  Controllers: with a board I2C bus (Wire = I2C0 on the I2C pins of the board spec, board::kSpec)
// the own bus is Wire1 (I2C1, bus_max.i2c_own 1); without one (DevKitC) own bus 0 is Wire (I2C0) and own bus 1 Wire1
// (I2C1).  Every transfer runs under the bus's own mutex with a bounded wait; Wire.setTimeOut(cfg::kI2cTimeoutMs)
// bounds it on the wire.  Internal header of the plugin, not API for the rest of the firmware (that is
// plugins/plugins.h).
//
// Threads: start(), stop(), service_scan(), read(), read_reg() and write() only from the cluplug task (stop waits for
// the bus mutex, so a transfer that still holds it ends first); running(), request_scan() and scan_snapshot() from any
// task.

#include <cstddef>
#include <cstdint>

#include "bsp/i2c_bus.h"
#include "bus_config.h"

namespace plugins::own_i2c
{

// Bus index (position in /plugins/i2c.json) used by "board" in the bus helpers below.
constexpr uint8_t kBoardBus = 0xFE;

// Starts own bus `index` on its pins and clock; stops it first when it runs.  true when the controller started
// (failure logged).
bool start(uint8_t index, const board_model::I2cBus &bus);

// Stops own bus `index` (frees its pins).  Callers stop the expanders on it first.
void stop(uint8_t index);

// Ends the controller of every stopped own bus whose stop() missed the busy mutex (Z-524 m-17), so a disabled bus
// frees its pins without a later start(); a still busy mutex is tried again on the next call (cluplug task, every
// pass).
void release_stopped();

// True while own bus `index` runs.
bool running(uint8_t index);

// One read of `len` bytes from `addr` on bus `index` (kBoardBus: the board bus), waiting `lock_wait_ms` for it.
i2c_bus::Result read(uint8_t index, uint8_t addr, uint8_t *out, size_t len, uint32_t lock_wait_ms);

// One register read: the device, the register (board_model::kNoPortReg: a plain read without one), the destination
// of `len` bytes and the longest wait for the bus.
struct RegRead
{
  uint8_t addr;
  uint8_t reg;
  uint8_t *out;
  size_t len;
  uint32_t lock_wait_ms;
};

// One read of `rq` on bus `index` (kBoardBus: the board bus): the register byte, a repeated START and the read
// (TCA9554 registers, board_expander.h), waiting rq.lock_wait_ms for the bus.
i2c_bus::Result read_reg(uint8_t index, const RegRead &rq);

// One write of `len` bytes to `addr` on bus `index` (kBoardBus: the board bus).
i2c_bus::Result write(uint8_t index, uint8_t addr, const uint8_t *data, size_t len);

// Result of the last scan of an own bus (same shape as the board scan of bsp.h).
struct ScanSnapshot
{
  uint32_t seq = 0;          // finished scans since start (0 = none)
  uint32_t started_ms = 0;
  uint32_t duration_ms = 0;
  bool complete = false;     // false: the bus failed or was off, the map is partial
  uint8_t found[i2c_bus::kAddrMapBytes] = {};
};

// Asks the cluplug task for a scan of own bus `index`.  Any task.
void request_scan(uint8_t index);

// Runs a requested scan, if one waits (cluplug task, every pass; stage CluPlugI2c).
void service_scan();

// Copy of the last scan of own bus `index`.  Any task; false when out of range or the copy is busy.
bool scan_snapshot(uint8_t index, ScanSnapshot &out);

} // namespace plugins::own_i2c

#pragma once

// PCF85063 board RTC (boards with the `rtc` feature, Z-776, docs/odstepstwa.md A-110): reads and writes the time block
// over the board I2C bus (i2c_bus) and fixes Control_1 at start (Z-779).  Thin header: declarations only, built on
// every board; the source is left out without `rtc` (scripts/build/features.py) and every call sits under
// `if constexpr (board::kFeatures.rtc)`.
//
// Threads: any task (each call is one i2c_bus transaction under the bus mutex, bounded by cfg::kI2cLockWaitMs and
// cfg::kI2cTimeoutMs).  Lock order: the caller holds no lock of its own (i2c_bus is the last in every order).

#include <cstdint>

#include "bsp/i2c_bus.h"

namespace pcf85063
{

// Start check of Control_1 (0x00, Z-779): reads it and, when EXT_TEST, STOP or 12 h mode is set or CAP_SEL differs from
// the board crystal (board::kSpec.rtc_load), writes the wanted value (rtc_time::check_control1()).  `time_trusted` is
// false when the counter was stopped, in external clock test mode or in 12 h mode; the time block is then overwritten
// with rtc_time::kRefusedBlock (Z-780), so neither this boot nor a later one takes it as the system time.  Control_2
// and Offset are set to CLKOUT off, no interrupts, no offset when they differ.  Returns the bus result of the first
// failed transfer, Ok otherwise.
i2c_bus::Result init(bool &time_trusted);

// Reads the time; Ok with `epoch` (UTC) set when the chip answered with a valid time (rtc_time::decode()),
// Ok with `valid` false when it answered with an invalid one (oscillator stopped, a field out of range), the bus
// result otherwise.
i2c_bus::Result read(int64_t &epoch, bool &valid);

// Writes UTC `epoch` to the time registers with the counter stopped (STOP set, time block, STOP clear; clears the
// oscillator-stop flag): the chip then behaves as holding `epoch` + 0.5 s at the release.  The bus result.
i2c_bus::Result write(int64_t epoch);

} // namespace pcf85063

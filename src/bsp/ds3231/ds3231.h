#pragma once

// DS3231 board RTC (boards with the `rtc` feature and RtcChip::Ds3231, e.g. the KC868-A2v3; operator 2026-10-23,
// Z-791, docs/odstepstwa.md A-110): reads and writes the time block over the board I2C bus (i2c_bus) and checks
// Control/Status at start.  Same API as pcf85063.h.  Thin header: declarations only, built on every board; the source
// is left out without `rtc` (scripts/build/features.py) and every call sits under `if constexpr` on the board's RTC
// chip.
//
// Threads: any task (each call is one i2c_bus transaction under the bus mutex, bounded by cfg::kI2cLockWaitMs and
// cfg::kI2cTimeoutMs).  Lock order: the caller holds no lock of its own (i2c_bus is the last in every order).

#include <cstdint>

#include "bsp/i2c_bus.h"

namespace ds3231
{

// Start check: reads Control (0x0E), Status (0x0F) and the hours register; clears EOSC when set
// (rtc_time::ds3231::check_status()).  `time_trusted` is false when the oscillator stopped (OSF), was allowed to stop
// on the backup cell (EOSC) or the hours are in 12 h mode; the time block is then overwritten with
// rtc_time::ds3231::kRefusedBlock (Z-780 rule), so neither this boot nor a later one takes it as the system time.
// Returns the bus result of the first failed transfer, Ok otherwise.
i2c_bus::Result init(bool &time_trusted);

// Reads the time; Ok with `epoch` (UTC) set when the chip answered with a valid time (rtc_time::ds3231::decode()),
// Ok with `valid` false when it answered with an invalid one (12 h mode, century bit, a field out of range), the bus
// result otherwise.  OSF is not read here: init() already replaced an untrusted block.
i2c_bus::Result read(int64_t &epoch, bool &valid);

// Writes UTC `epoch` to the time registers (24 h mode) and then clears OSF in Status (every other Status bit kept).
// The bus result of the first failed transfer.
i2c_bus::Result write(int64_t epoch);

} // namespace ds3231

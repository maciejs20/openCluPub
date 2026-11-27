#pragma once

// SSD1306 128x64 OLED of a board with the `oled_service` feature (KC868-A2v3, Z-793): start sequence, full-frame
// writes and the final off, over the board I2C bus (i2c_bus) at board::kDisplay.oled_addr.  The command bytes and the
// page format are in lib/diag/diag_oled_service_view.  Thin header: declarations only, built on every board; the source
// is left out without `oled_service` (scripts/build/features.py) and every call sits under `if constexpr`.
//
// Threads: init() from bsp::init() (setup) and from the app loop on a key wake; draw() and off() from the app loop
// only (one owner of the panel); ok() from any task (atomic).  Every transfer is one i2c_bus transaction under the
// bus mutex, bounded by cfg::kI2cLockWaitMs and cfg::kI2cTimeoutMs; a call stops at its first failed transfer.  Lock
// order: the caller holds no lock of its own (i2c_bus is the last in every order).

#include <cstddef>
#include <cstdint>

#include "bsp/i2c_bus.h"

namespace ssd1306
{

// Bytes of one full frame in SSD1306 page order (oled_service_view::kFrameBytes).
inline constexpr std::size_t kFrameBytes = 1024;

// Sends the start sequence, clears the display RAM and switches the display on (blank).  The first transfer is the
// presence check: a missing panel answers Nack and nothing else is sent.  Returns the result of the first failed
// transfer, Ok otherwise; ok() follows it.
i2c_bus::Result init();

// Writes a full frame (`frame`: kFrameBytes in page order) into the display RAM; the bus result of the first failed
// transfer, Ok otherwise; ok() follows it.
i2c_bus::Result draw(const std::uint8_t *frame);

// Display off and charge pump off; the bus result; ok() follows it.
i2c_bus::Result off();

// True when the last transfer to the panel succeeded (false before init() and on a board without the feature).
bool ok();

} // namespace ssd1306

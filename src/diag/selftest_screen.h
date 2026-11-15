#pragma once

// Screen part of the self-test (internal to src/diag/): the CH422G and GT911 probes, the LCD driver state and the
// PSRAM load of the RGB screen.  Defined in selftest_screen.cpp, which is built only on a board with a display, so
// every call sits inside `if constexpr (board::kFeatures.display)` (rule G3 of docs/architektura.md).  `add()` is
// the shared report helper of selftest.cpp.
//
// Threads: like diag::run() - any task, not from an ISR (I2C under the bus mutex).

#include "diag/selftest.h"

namespace diag::internal
{

// Appends a check with a formatted detail to `r` and raises the overall result; ignored when the report is full.
void add(Report &r, const char *name, Result res, const char *fmt, ...) __attribute__((format(printf, 4, 5)));

// Probes the CH422G and the GT911 on the board I2C bus (bus up).  false when the GT911 did not start: the rest of
// the I2C check is skipped.
bool check_expander_touch(Report &r);

// Reports whether the RGB panel driver started.
void check_display(Report &r);

// Measures the PSRAM bandwidth the RGB screen leaves and the share it takes.
void check_lcd_copy(Report &r);

} // namespace diag::internal

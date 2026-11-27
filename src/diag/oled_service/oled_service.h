#pragma once

// SSD1306 service screen of a board with the `oled_service` feature (KC868-A2v3; operator 2026-10-23 and 2026-10-27,
// Z-793): reads the snapshots (net::status(), the firmware version, grenton::status(), bsp::status() and the
// supervisor faults), lets lib/diag/diag_oled_service_view decide the lines and when to redraw or switch off, and
// drives the panel through bsp/ssd1306.  Lit for cfg::kOledLitMs after start, then off until the board key
// (Role::Button, S2 on the KC868-A2v3, operator 2026-10-28) wakes it for another cfg::kOledLitMs.  Thin header:
// declarations only, built on every board; the source is left out without the feature (scripts/build/features.py) and
// app.cpp calls it under `if constexpr`.
//
// Threads: app loop only (loopTask, core 1, priority 1): the only task that writes frames to the panel.

#include <cstdint>

namespace oled_service
{

// One app-loop step at `now_ms` (millis() since start): refreshes every cfg::kOledRefreshMs while lit (a frame only
// when the lines changed), switches the panel off at cfg::kOledLitMs, then only samples the wake key (a press starts
// the panel again and a new lit window; a press while lit restarts the window).  Nothing at all when the
// panel did not answer at boot (bsp) or the work block got no memory.  At most one frame (about 25 ms of I2C) per call.
void step(std::uint32_t now_ms);

// True when the panel answered at boot but the screen's work block got no memory: the panel was switched off (no
// burn-in) and stays dark for this boot (Z-864, audit A6-05; /health/ready "oled").  Any task (SRAM atomic).
bool failed();

} // namespace oled_service

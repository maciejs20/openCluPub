#pragma once

// Full hardware test of openClu (Z-1016, op. 2026-12-04): started by the admin from the "Serwis" page, it pauses the
// CLU emulation, tests all free internal RAM and PSRAM with patterns, reads the whole flash, verifies the running app
// image and every partition and checks the board peripherals (I2C, RTC, Ethernet PHY, 1-Wire).  It writes no flash
// and switches no output.  The work runs in slices of the app loop (cfg::kHwtestSliceMs); the decisions live in
// lib/diag/diag_hwtest.

#include <ArduinoJson.h>

#include <cstdint>

namespace hwtest
{

// Starts a run (httpd task) and opens the test window (in_window(), plugins::note_hwtest()): false when one runs
// already or the state got no memory (`no_memory` then true).
bool request(bool &no_memory);

// One slice of a running test.  App loop only (it owns the memory blocks and the flash buffer of the run).
void step();

// Writes {state, step, progress, results[] {name, status, detail}, overall, duration_ms} into `out`; "idle" before
// the first run; false (nothing written) when the state mutex stays busy.  Any task (under the state mutex, no copy
// on the stack).
bool to_json(JsonObject out);

// True while a run goes on and for cfg::kHwtestAfterEffectMs after its end (hwtest_model::in_test_window()): the
// heap fault sys.heapLow of that window is the test's own load and is not raised (Z-1026).  Any task (atomics).
bool in_window(std::uint32_t now_ms);

// True once the internal RAM step of a run since boot took memory: the SDK's lowest free internal RAM
// (/api/memory internal_min_free) then shows the test, not the firmware, and cannot be reset (Z-1026).  Any task.
bool min_free_lowered();

} // namespace hwtest

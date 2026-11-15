#pragma once

// Purpose: asynchronous SmartPanel background manager for image decoding and color fills.
// Lives in the ui module (ui::smartpanel) to maintain downward layer dependencies.
//
// Thread safety:
//   - init() is called once during system setup.
//   - request_skin() and get_ready_buffer() are called from the ui task (Core 1, priority 4).
//   - step() is called from the app task loop (Core 1, priority 1) via ui::background_step().
//   - State synchronization uses an RTOS mutex with a timeout and generation counters.
//   - status() from any task (copy under the mutex).
//
// Image skins (Z-201): the JPEG is copied from the assets partition through the flash driver and checked against
// its CRC before decoding (a read through the cache mapping during a flash write at boot gave bad data); a failed
// load is never published as ready - it is retried up to cfg::kSmartPanelBgLoadAttempts times, every
// cfg::kSmartPanelBgRetryDelayMs, then the loader gives up for that request and status() reports the error.

// Thin header (scripts/build/features.py "smartpanel" headers): declarations only, no library include, so the UI
// built on every display board compiles it; the calls sit under `if constexpr (board::kFeatures.smartpanel)` (G3).

#include <cstdint>
#include <cstddef>

namespace ui::smartpanel
{

// Initializes the background manager state and RTOS synchronization mutex.
void init();

// Requests allocation and decoding/fill for the specified skin.
// Passing nullptr requests releasing the buffer (e.g. when entering service mode).
// Callable from the ui task.
void request_skin(const char *skin_id);

// Reads the background buffer (RGB565; nullptr when none is allocated) with its ready and requested
// generation counters.  Returns false when the state could not be read (no init or lock timeout): the outputs
// are then nullptr/0 and must not be taken as "no background".  Callable from the ui task.
bool get_ready_buffer(uint16_t *&buf, uint32_t &ready_gen, uint32_t &req_gen);

// State of the skin background load for the dashboard (/api/status "skin_bg").
struct Status
{
  char skin[16] = {};     // requested skin id, empty when released
  bool ready = false;     // the background of the request is published
  bool failed = false;    // the loader gave up on the request (error says why)
  uint8_t attempts = 0;   // load attempts of the request so far
  const char *error = "none"; // smartpanel_background::load_error_code() of the last failed attempt (a literal)
};

// Copy of the load state; a default (empty) state without init or on lock timeout.  Any task.
Status status();

// Executes pending background operations (allocations, frees, solid fills, JPEG decoding).
// Called periodically in the app task loop via ui::background_step().
void step();

} // namespace ui::smartpanel

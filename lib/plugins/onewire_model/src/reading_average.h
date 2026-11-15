#pragma once

// Value a 1-Wire bus sensor reports to its ONEW_SENSOR object (D-42, operator decision 2026-10-13): the
// average of the last valid readings, at most `window` of them (cfg::kOneWireAverageReads, 3).  The first
// reading after a start or a loss is reported alone, the next ones as the average of the readings available
// (2, then 3); a failed read adds nothing and keeps the readings, and the loss of the sensor (track_read
// Lost) clears them, so a sensor that comes back starts again from its first reading.
//
// Pure logic: callable from any task (no I/O, no shared state); one Average belongs to one task.

#include <cstdint>

#include "bus_runtime.h"

namespace onewire_model
{

// DS18B20 power-on value 85.0 °C in 1/16 °C: a hub module reports it as state 2 without a value (N-3), so it
// never goes into the average and is reported alone.
constexpr int32_t kPowerOnSixteenths = 1360;

// Largest window the structure holds (the operating window comes from the caller).
constexpr uint8_t kAverageCap = 8;

// The last valid readings of one sensor, in 1/16 °C (ring buffer).
struct Average
{
  int32_t value[kAverageCap] = {};
  uint8_t count = 0; // readings held, at most the window
  uint8_t next = 0;  // slot of the next reading
};

// Forgets every reading (sensor lost, bus stopped).
void average_reset(Average &a);

// Adds `sixteenths` and returns the average of the last min(count, `window`) readings in 1/16 °C, rounded to
// the nearest (a half away from zero).  `window` 0 is taken as 1, above kAverageCap as kAverageCap.
int32_t average_add(Average &a, int32_t sixteenths, uint8_t window);

// One read cycle of a sensor: track_read() with `ok` and `lost_after`; a valid reading `sixteenths` goes into
// the average and `reported` gets the value to report (the power-on value 85.0 is reported alone and not
// averaged); Lost clears the average.  `reported` is left unchanged
// for a failed read.  Returns the track event (Connected, Lost or None) as track_read().
TrackEvent sensor_read(Track &t, Average &a, bool ok, int32_t sixteenths, uint8_t lost_after, uint8_t window,
                       int32_t &reported);

} // namespace onewire_model

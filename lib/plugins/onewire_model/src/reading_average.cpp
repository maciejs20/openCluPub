// Average of the last valid readings of a 1-Wire bus sensor and its read-cycle step (reading_average.h, D-42).
// Pure logic, part of lib/plugins/onewire_model.

#include "reading_average.h"

namespace onewire_model
{

// Clears the count and the ring position; the values are overwritten before they are read again.
void average_reset(Average &a)
{
  a = Average{};
}

// Stores the reading in the ring, then averages the newest min(count, window) of them.
int32_t average_add(Average &a, int32_t sixteenths, uint8_t window)
{
  uint8_t w = window == 0 ? 1 : window;
  if (w > kAverageCap)
  {
    w = kAverageCap;
  }
  a.value[a.next] = sixteenths;
  a.next = static_cast<uint8_t>((a.next + 1) % kAverageCap);
  if (a.count < kAverageCap)
  {
    ++a.count;
  }
  const uint8_t n = a.count < w ? a.count : w;
  int64_t sum = 0;
  for (uint8_t i = 0; i < n; ++i)
  {
    // Walk back from the newest reading; the ring index stays in range by adding the capacity first.
    sum += a.value[(a.next + kAverageCap - 1 - i) % kAverageCap];
  }
  // Round half away from zero: a negative sum rounds down by the same half.
  const int64_t half = n / 2;
  const int64_t rounded = sum >= 0 ? (sum + half) / n : (sum - half) / n;
  return static_cast<int32_t>(rounded);
}

// Tracking first (it decides Lost), then the average: a valid reading is added (85.0 is reported alone), a loss
// clears it.
TrackEvent sensor_read(Track &t, Average &a, bool ok, int32_t sixteenths, uint8_t lost_after, uint8_t window,
                       int32_t &reported)
{
  const TrackEvent ev = track_read(t, ok, lost_after);
  if (ok && sixteenths == kPowerOnSixteenths)
  {
    reported = sixteenths;
  }
  else if (ok)
  {
    reported = average_add(a, sixteenths, window);
  }
  else if (ev == TrackEvent::Lost)
  {
    average_reset(a);
  }
  return ev;
}

} // namespace onewire_model

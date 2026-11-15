#pragma once

// TF-Bus link statistics of the panel as one TF-Bus module (docs/tfbus-spec.md §5.6): a fixed histogram of the reply
// latencies in µs (time from the receive event of a request's last byte to the transmit call) with min, avg, max and
// a percentile as a bucket upper bound, and the counters of the link.
//
// Buckets: 25 µs wide up to 5 ms (200), 1 ms wide up to 20 ms (15), then one overflow bucket (20 ms = the CLU
// time-out, spec L13).  The percentile is the upper bound of the bucket that holds it, so p99.9 is never below the
// real value by more than one bucket width; in the overflow bucket it is the largest value seen.
//
// No heap, plain values (sizeof(Stats) < 1 KB).  Threads: one writer (the `tfbus` task) owns a Stats; readers never
// touch it, they get the Summary and Counters the writer copies into the double-buffered status of src/tfbus.

#include <array>
#include <cstddef>
#include <cstdint>

namespace tfbus::stats
{

// Fine buckets: 25 µs wide, [0, 5000) µs.
constexpr uint32_t kFineStepUs = 25;
constexpr uint32_t kFineLimitUs = 5000;
constexpr std::size_t kFineBuckets = kFineLimitUs / kFineStepUs;
// Coarse buckets: 1 ms wide, [5000, 20000) µs.
constexpr uint32_t kCoarseStepUs = 1000;
constexpr uint32_t kCoarseLimitUs = 20000;
constexpr std::size_t kCoarseBuckets = (kCoarseLimitUs - kFineLimitUs) / kCoarseStepUs;
// Every bucket, the overflow bucket (>= 20000 µs) last.
constexpr std::size_t kBucketCount = kFineBuckets + kCoarseBuckets + 1;
constexpr std::size_t kOverflowBucket = kBucketCount - 1;
// percentile() argument of p99.9.
constexpr uint16_t kP999 = 999;

// Index of the bucket that holds `us`.
std::size_t bucket_of(uint32_t us) noexcept;

// Upper bound in µs of bucket `index` (exclusive: the bucket holds values below it); 0 for the overflow bucket and
// for an index past it (the overflow bucket has no bound).
uint32_t bucket_upper_us(std::size_t index) noexcept;

// The latency figures shown on the dashboard; all 0 while count is 0.
struct Summary
{
  uint32_t count = 0;
  uint32_t min_us = 0;
  uint32_t avg_us = 0;
  uint32_t max_us = 0;
  uint32_t p999_us = 0;
};

// Reply latency histogram.
class Latency
{
public:
  // Records one latency.
  void add(uint32_t us) noexcept;

  // Number of recorded latencies.
  uint32_t count() const noexcept { return count_; }
  // Smallest, largest and mean (rounded down) recorded latency; 0 while empty.
  uint32_t min_us() const noexcept { return count_ == 0 ? 0 : min_; }
  uint32_t max_us() const noexcept { return max_; }
  uint32_t avg_us() const noexcept;

  // The per-mille percentile (999 = p99.9, 1000 = the largest) as the upper bound of the bucket that holds it: the
  // first bucket where the running count reaches ceil(count × per_mille / 1000).  The overflow bucket, and any
  // bound above the largest value, gives the largest value.  0 while empty; per_mille above 1000 is taken as 1000.
  uint32_t percentile(uint16_t per_mille) const noexcept;

  // Values of one bucket (tests and diagnostics).
  uint32_t bucket(std::size_t index) const noexcept { return index < kBucketCount ? buckets_[index] : 0; }

  // The dashboard figures with p99.9.
  Summary summary() const noexcept;

  // Empty histogram.
  void reset() noexcept { *this = Latency{}; }

private:
  std::array<uint32_t, kBucketCount> buckets_{};
  uint32_t count_ = 0;
  uint32_t min_ = UINT32_MAX;
  uint32_t max_ = 0;
  uint64_t sum_ = 0;
};

// Link counters (spec §5.6).  Each wraps at 2^32.
struct Counters
{
  uint32_t frames_received = 0;    // complete master frames out of the framer
  uint32_t frames_for_us = 0;      // frames to the own address or broadcast with a handler
  uint32_t replies_sent = 0;       // frames handed to the UART
  uint32_t xor_errors = 0;         // frames the framer dropped for a wrong XOR
  uint32_t broadcast_replies = 0;  // replies to a broadcast request (FORCEASK: collision expected, not an error)
  uint32_t guard_trips = 0;        // transmit-guard trips
  uint32_t sends_refused = 0;      // frames the guard did not let out (listen only, outside the window, too long)
  uint32_t fifo_overflows = 0;     // UART FIFO overflow or receive buffer full
  uint32_t line_errors = 0;        // framing, parity and break events
  uint32_t resets = 0;             // RESET requests handled
  uint32_t stale_requests = 0;     // complete frames dropped unanswered: more bytes already waited (Z-837)
  uint32_t uart_errors = 0;        // UART writes refused or short, failed flushes of the own echo (Z-933)
  uint32_t replies_late = 0;       // replies refused because the reply window had closed (also in sends_refused)
  uint32_t tx_wait_timeouts = 0;   // TX done waits that failed within the limit; the transmission was closed
};

// Longest busy loop pass of the `tfbus` task (Z-838): the time from the end of one event wait to the next
// xQueueReceive call, in µs; an event that arrives meanwhile waits that long at most.
class LoopBusy
{
public:
  // Records one pass of `us`.
  void add(uint32_t us) noexcept { max_us_ = us > max_us_ ? us : max_us_; }
  // The longest pass recorded (0 before the first).
  uint32_t max_us() const noexcept { return max_us_; }

private:
  uint32_t max_us_ = 0;
};

// What the `tfbus` task keeps: the histogram, the counters and the longest loop pass.
struct Stats
{
  Latency latency;
  Counters counters;
  LoopBusy loop_busy;
};

}  // namespace tfbus::stats

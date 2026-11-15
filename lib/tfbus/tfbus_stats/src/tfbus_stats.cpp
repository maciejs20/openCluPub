// TF-Bus link statistics (tfbus_stats.h): bucket arithmetic of the latency histogram, its percentile and summary.
#include "tfbus_stats.h"

namespace tfbus::stats
{

// Fine bucket below 5 ms, coarse below 20 ms, else overflow.
std::size_t bucket_of(uint32_t us) noexcept
{
  if (us < kFineLimitUs)
  {
    return us / kFineStepUs;
  }
  if (us < kCoarseLimitUs)
  {
    return kFineBuckets + (us - kFineLimitUs) / kCoarseStepUs;
  }
  return kOverflowBucket;
}

// Exclusive upper bound of a fine or coarse bucket; the overflow bucket has none (0).
uint32_t bucket_upper_us(std::size_t index) noexcept
{
  if (index < kFineBuckets)
  {
    return static_cast<uint32_t>((index + 1) * kFineStepUs);
  }
  if (index < kOverflowBucket)
  {
    return static_cast<uint32_t>(kFineLimitUs + (index - kFineBuckets + 1) * kCoarseStepUs);
  }
  return 0;
}

// Counts the value in its bucket and updates min, max and the sum for the mean.
void Latency::add(uint32_t us) noexcept
{
  ++buckets_[bucket_of(us)];
  ++count_;
  sum_ += us;
  if (us < min_)
  {
    min_ = us;
  }
  if (us > max_)
  {
    max_ = us;
  }
}

// Mean rounded down; 0 while empty.
uint32_t Latency::avg_us() const noexcept
{
  return count_ == 0 ? 0 : static_cast<uint32_t>(sum_ / count_);
}

// Walks the buckets until the running count reaches the rank of the percentile.
uint32_t Latency::percentile(uint16_t per_mille) const noexcept
{
  if (count_ == 0)
  {
    return 0;
  }
  const uint64_t pm = per_mille > 1000 ? 1000 : per_mille;
  // Rank of the value: ceil(count × pm / 1000), at least the first value.
  uint64_t rank = (static_cast<uint64_t>(count_) * pm + 999) / 1000;
  if (rank == 0)
  {
    rank = 1;
  }
  uint64_t running = 0;
  for (std::size_t i = 0; i < kOverflowBucket; ++i)
  {
    running += buckets_[i];
    if (running >= rank)
    {
      const uint32_t upper = bucket_upper_us(i);
      return upper < max_ ? upper : max_;
    }
  }
  return max_;
}

// count, min, avg, max and p99.9 in one value.
Summary Latency::summary() const noexcept
{
  Summary s;
  s.count = count_;
  s.min_us = min_us();
  s.avg_us = avg_us();
  s.max_us = max_us();
  s.p999_us = percentile(kP999);
  return s;
}

}  // namespace tfbus::stats

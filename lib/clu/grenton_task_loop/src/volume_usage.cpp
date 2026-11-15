// Byte count of volumes a: and m: and of the CLU log (see volume_usage.h).  Pure logic, tested in
// test/native/clu/test_volume_usage.

#include "volume_usage.h"

namespace grenton::task_loop
{

// Takes both numbers of a directory walk; the log never counts more than the whole volume.
void VolumeUsage::recounted(std::size_t total, std::size_t log_bytes)
{
  total_ = total;
  log_ = log_bytes <= total ? log_bytes : total;
}

// Both volumes count; the log lies in a:, so it never counts more than a:.
void VolumeUsage::recounted(std::size_t a_total, std::size_t m_total, std::size_t log_bytes)
{
  total_ = a_total + m_total;
  log_ = log_bytes <= a_total ? log_bytes : a_total;
}

// The appended bytes belong to the log and to the volume.
void VolumeUsage::appended(std::size_t bytes)
{
  total_ += bytes;
  log_ += bytes;
}

// The log size leaves the volume total; the log is empty afterwards.
void VolumeUsage::log_truncated()
{
  total_ -= log_;
  log_ = 0;
}

} // namespace grenton::task_loop

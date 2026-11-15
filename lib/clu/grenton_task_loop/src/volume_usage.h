#pragma once

// Byte count of the TFTP volumes a: and m: (the store total the TFTP limit checks, since 0.2.25 with m:) and of the
// CLU log file in a: (/a/LOG.TXT), kept by the file store
// without walking the directory on every log line or status publication (Z-104).  A full walk
// (recount after a TFTP upload, a removal, forget, mount) sets both numbers; an appended log entry and
// a cleared log adjust them.  Pure state, no file system.  One owner (grenton task).

#include <cstddef>

namespace grenton::task_loop
{

class VolumeUsage
{
public:
  // Sets both numbers from a directory walk: `total` bytes of every file in a:, `log_bytes` of LOG.TXT
  // (0 when missing).
  void recounted(std::size_t total, std::size_t log_bytes);
  // Sets the numbers from a walk of both volumes: the total is `a_total` + `m_total` (TFTP writes to m: count
  // against the store limit like a:, 0.2.25), the log (in a:) at most `a_total`.
  void recounted(std::size_t a_total, std::size_t m_total, std::size_t log_bytes);
  // Adds `bytes` written to the end of LOG.TXT (entry and line end, as many as the writes took).
  void appended(std::size_t bytes);
  // LOG.TXT was cut to 0 bytes: its old size leaves the volume total.
  void log_truncated();
  // Bytes used by the store (volume a:, and m: after the three-argument recount).
  std::size_t total() const { return total_; }
  // Bytes of LOG.TXT.
  std::size_t log_bytes() const { return log_; }

private:
  std::size_t total_ = 0;
  std::size_t log_ = 0;
};

} // namespace grenton::task_loop

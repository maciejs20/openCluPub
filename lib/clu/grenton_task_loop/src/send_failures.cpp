// Failed UDP send counter of the Grenton module (send_failures.h): the burst state machine and the ENOMEM
// retry decision.

#include "send_failures.h"

#include <cerrno>
#include <limits>

namespace grenton::task_loop
{

// true only for ENOMEM with retries left (send_failures.h).  Any thread.
bool should_retry_send(int err, std::uint8_t retries_done, std::uint8_t max_retries)
{
  return err == ENOMEM && retries_done < max_retries;
}

// A failure starts a burst (FirstFailure) or extends it (None); a success ends a running burst (Recovered)
// and keeps its failure count readable until the next burst starts.
SendNote SendFailures::on_send(bool ok)
{
  if (ok)
  {
    if (!failing_)
    {
      return SendNote::None;
    }
    failing_ = false;
    return SendNote::Recovered;
  }
  if (total_ < std::numeric_limits<std::uint32_t>::max())
  {
    total_ += 1;
  }
  if (!failing_)
  {
    failing_ = true;
    burst_ = 1;
    return SendNote::FirstFailure;
  }
  if (burst_ < std::numeric_limits<std::uint32_t>::max())
  {
    burst_ += 1;
  }
  return SendNote::None;
}

} // namespace grenton::task_loop

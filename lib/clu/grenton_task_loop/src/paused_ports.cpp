// Overflow counting rule of the port queues during the CLU emulation pause (Z-1016); see paused_ports.h.

#include "paused_ports.h"

namespace grenton::task_loop
{

// See paused_ports.h.
bool counts_port_overflow(bool pause_active)
{
  return !pause_active;
}

} // namespace grenton::task_loop

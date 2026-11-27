// Start sequence decisions (openclu_start.h).

#include "openclu_start.h"

namespace net_uplink
{

// Start step of Grenton, plugins and MQTT.
StartStep start_step(bool read, bool service_decided, bool service_mode, bool started)
{
  if (started)
  {
    return StartStep::Skip;
  }
  if (!read || !service_decided)
  {
    return StartStep::Wait;
  }
  return service_mode ? StartStep::Skip : StartStep::Start;
}

// Grenton after the plugins, bounded by the wait limit.
bool grenton_may_start(bool plugins_on, bool plugins_ready, uint32_t since_ms, uint32_t now_ms, uint32_t limit_ms)
{
  return !plugins_on || plugins_ready || now_ms - since_ms >= limit_ms;
}

// The network part of the Grenton start, bounded by the wait limit.
bool grenton_net_ready(bool uplink_up, uint32_t since_ms, uint32_t now_ms, uint32_t limit_ms)
{
  return uplink_up || now_ms - since_ms >= limit_ms;
}

} // namespace net_uplink

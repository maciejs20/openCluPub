// Connection reports of one ONEW_SENSOR object.  See sensor_link.h.

#include "sensor_link.h"

namespace onewire_model
{

// Identity for a new object, connect for a disconnected one.
SensorReport sensor_value_report(const SensorLink &l)
{
  SensorReport r;
  r.ident = !l.ident_sent;
  r.connect = !l.told;
  return r;
}

// After a posted value the object is connected and identified.
void sensor_value_sent(SensorLink &l)
{
  l.alive = true;
  l.told = true;
  l.ident_sent = true;
  l.lost = false;
}

// The end of the data of a delivering source, reported once.
SensorReport sensor_end(SensorLink &l, bool lost)
{
  SensorReport r;
  if (!l.alive)
  {
    return r;
  }
  r.disconnect = l.told;
  l.alive = false;
  l.told = false;
  l.lost = lost;
  return r;
}

// A new object: disconnected, no identity.
void sensor_reset(SensorLink &l)
{
  l.told = false;
  l.ident_sent = false;
}

// Only a delivering source hands its value over again.
bool sensor_replay(const SensorLink &l)
{
  return l.alive;
}

} // namespace onewire_model

// 1-Wire hub module model (see hub_report.h): DIGITAL_IN_FM 1.1.4 and ANALOG_DIN 1.2.13 report rules.

#include "hub_report.h"

#include <cstdint>
#include <cstdlib>

namespace grenton::value_events
{
namespace
{

// DFM after FORCEASK: last value 0x8000, last state 3 (never sent).
constexpr std::int16_t kDfmNoValue = INT16_MIN;
constexpr std::uint8_t kDfmNoState = 3;
// DFM sends a value only when it moved more than 9 hundredths (`> 9`).
constexpr int kDfmMinStep = 9;
// The hub's states (0 read failed, 1 valid, 2 power-on value).
constexpr std::uint8_t kStateFailed = 0;
constexpr std::uint8_t kStateValid = 1;
constexpr std::uint8_t kStatePowerOn = 2;

// Starts the sensor from the hub's reset when it is new or its hub type changed.
void ensure_started(HubSensor &sensor, HubKind kind)
{
  if (!sensor.started || sensor.kind != kind)
  {
    hub_reset(sensor, kind);
  }
}

// Appends the state record when the state changed.
void add_state(HubSensor &sensor, std::uint8_t state, HubReport &out)
{
  if (state != sensor.last_state)
  {
    sensor.last_state = state;
    out.state_record = true;
    out.state = state;
  }
}

// Appends the value record of `r` and remembers it.
void add_value(HubSensor &sensor, std::int16_t r, HubReport &out)
{
  sensor.last_r = r;
  out.value_record = true;
  // C division truncates toward zero like the module's __divsi3.
  out.tenths = static_cast<std::int16_t>(r / 10);
}

} // namespace

// DFM: last value 0x8000 and state 3; ANA: value 0.0 and state 0.
void hub_reset(HubSensor &sensor, HubKind kind)
{
  sensor.kind = kind;
  sensor.started = true;
  if (kind == HubKind::DigitalInFm)
  {
    sensor.last_r = kDfmNoValue;
    sensor.last_state = kDfmNoState;
    return;
  }
  sensor.last_r = 0;
  sensor.last_state = kStateFailed;
}

// Value record by the hub's rule, then the state record.
HubReport hub_reading(HubSensor &sensor, HubKind kind, std::int32_t hundredths)
{
  ensure_started(sensor, kind);
  HubReport out;
  // The hub holds the reading as int16.
  const auto r = static_cast<std::int16_t>(hundredths);
  const std::uint8_t state = hundredths == kHubPowerOnHundredths ? kStatePowerOn : kStateValid;
  if (kind == HubKind::DigitalInFm)
  {
    const auto diff = static_cast<std::int16_t>(sensor.last_r - r);
    if (state == kStateValid && std::abs(static_cast<int>(diff)) > kDfmMinStep)
    {
      add_value(sensor, r, out);
    }
  }
  else if (r != sensor.last_r)
  {
    add_value(sensor, r, out);
  }
  add_state(sensor, state, out);
  return out;
}

// State 0 on a change; the last value stays for the return.
HubReport hub_lost(HubSensor &sensor, HubKind kind)
{
  ensure_started(sensor, kind);
  HubReport out;
  add_state(sensor, kStateFailed, out);
  return out;
}

} // namespace grenton::value_events

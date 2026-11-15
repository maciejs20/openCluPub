#pragma once

// 1-Wire hub module model: which records a hub module sends to the CLU for one DS18B20 sensor, per hub type
// (operator 2026-10-14, N-3/N-4).  The panel has no hub module, so the ONEW_SENSOR objects get the records this
// model makes from the readings of the panel's bus (A-43 timing) or of an MQTT channel:
//   - DIGITAL_IN_FM 1.1.4 (stand-in for DIGITAL_INPUT_MINI_FM, docs/module-firmware/reference/digital-in-fm.md,
//     onewire.c `ow_ds18b20_state` 0x3040, `ow_ds18b20_changed` 0x3058, `ow_ds18b20_force` 0x30a8): state 2 for
//     exactly 85.00 degrees, else 1; a value record only in state 1 and when the reading moved more than 0.09
//     degree (`|(int16)(last − r)| > 9` in hundredths) from the last value record; the value is r / 10 truncated;
//     the value record goes before the state record; FORCEASK (a CLU start) clears the last value (0x8000) and the
//     last state (3, never sent).
//   - ANALOG_DIN 1.2.13 (analog-din.md 3.4): state 2 for 85.0 degrees, else 1, initial state 0; a value record on
//     any change of the reading (1/16 degree), also in state 2 (850 is sent; the CLU drops it); no record for a
//     first reading of exactly 0.0 (initial value); the module resets with the CLU start (Reset broadcast).  The
//     module sends value and state in separate STATUS replies; this model returns the value first (the order the
//     module uses for two of its three reply phases).
// A lost sensor gives a state 0 record when the last state was not 0; the last value is kept.
//
// Pure logic: no Lua, no hardware; the caller owns the HubSensor (grenton task).

#include <cstdint>

namespace grenton::value_events
{

// Hub module type of a sensor.
enum class HubKind : std::uint8_t
{
  DigitalInFm, // DIGITAL_INPUT_MINI_FM (DIGITAL_IN_FM 1.1.4 rules)
  AnalogDin,   // ANALOG_DIN 1.2.13
};

// Reading of exactly 85.00 degrees in hundredths: the DS18B20 power-on value (state 2).
inline constexpr std::int32_t kHubPowerOnHundredths = 8500;

// Report state of one sensor in its hub module.
struct HubSensor
{
  std::int16_t last_r = 0;
  std::uint8_t last_state = 0;
  HubKind kind = HubKind::DigitalInFm;
  // False until the first record of the current script: hub_reading/hub_lost then start from the hub's reset.
  bool started = false;
};

// Records for the CLU from one event, value record first.
struct HubReport
{
  bool value_record = false;
  std::int16_t tenths = 0;
  bool state_record = false;
  std::uint8_t state = 0;
};

// The hub's state after a CLU start (DFM FORCEASK, ANA reset) for `kind`.
void hub_reset(HubSensor &sensor, HubKind kind);
// A valid reading `hundredths` (the hub's `raw16 * 6 + raw16 / 4`) of a sensor on a `kind` hub.  A sensor not
// started yet, or moved to another hub type, starts from hub_reset().
HubReport hub_reading(HubSensor &sensor, HubKind kind, std::int32_t hundredths);
// The sensor no longer answers (read failed): a state 0 record when the last state was not 0.
HubReport hub_lost(HubSensor &sensor, HubKind kind);

} // namespace grenton::value_events

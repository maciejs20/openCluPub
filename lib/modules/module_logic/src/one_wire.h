#pragma once

// Purpose: CLU behaviour of the ONEW_SENSOR object (class 23, l1WireClass) and of its hub module without Lua: the
// feature map (Value, Threshold, MinValue, MaxValue, Status, the serial numbers), the report of a 1-Wire data source
// (identity, loss, reading) passed through the model of the hub module (value_events hub_report.h, N-3/N-4) and the
// sensor limit of a hub.  The hub of the KC868-A8 fixed set is the DIGITAL_INPUT_MINI_FM (Z-702); its DIN inputs are
// io8.h (the same CLU DIN class).  The fields live in a value_events::OneWire and a HubSensor owned by the engine.
// Threads: the grenton task only (and a native test).  Invariant: the fields hold tenths of a degree.

#include "feature_host.h"
#include "hub_report.h"
#include "value_events.h"

#include <cstdint>

namespace module_logic::one_wire
{

// Class number of ONEW_SENSOR (module_one_wire_fv03_28.h; l1WireClass_New, dump:270017-270020).
constexpr int kClass = 23;
// Feature indexes (module_one_wire_fv03_28.h; l1WireClass_Properties dump:30955-30962).
constexpr int kValue = 0;
constexpr int kThreshold = 1;
constexpr int kMinValue = 2;
constexpr int kMaxValue = 3;
constexpr int kStatus = 4;
constexpr int kHubSerialNumber = 5;
constexpr int kSensorSerialNumber = 6;

// How a set of a feature behaves.
enum class Access : std::uint8_t
{
  None,     // not a field (StatisticState): the engine keeps a plain cell
  ReadOnly, // Value, Status, the serial numbers: the CLU takes nothing
  Writable, // Threshold, MinValue, MaxValue (degrees)
};

// Type of a feature read.
enum class ValueType : std::uint8_t
{
  None,    // not a field: the engine reads its cell
  Nil,     // Value without a temperature
  Number,  // degrees
  Integer, // Status, the serial numbers
};

// One feature read.
struct Value
{
  ValueType type = ValueType::None;
  double number = 0;
  std::int64_t integer = 0;
};

// One report of a 1-Wire data source (the bus plugin or an MQTT channel) for the sensor object.
struct Report
{
  bool has_ident = false; // identity report first (vector 7)
  std::uint32_t hub_sn = 0;
  std::uint64_t sensor_sn = 0; // 48-bit sensor serial (Z-1004)
  bool lost = false;      // the source lost the sensor (read failed)
  bool has_value = false; // reading in hundredths of a degree (the hub's raw16 * 6 + raw16 / 4)
  std::int32_t hundredths = 0;
  // Type of the sensor's hub module: its report rules (N-3, N-4).
  grenton::value_events::HubKind hub_kind = grenton::value_events::HubKind::DigitalInFm;
};

// Access of feature `feature`.
Access feature_access(int feature);
// Value of feature `feature`.
Value get_feature(const grenton::value_events::OneWire &fields, int feature);
// Stores `degrees` into a Writable feature; other features unchanged.
void set_feature(grenton::value_events::OneWire &fields, int feature, double degrees);
// Applies `report` to the sensor of `slot`: the identity first, then the hub records of the loss and of the reading
// (a value record as the reading, vectors 1/2, before a state record, vector 9), each raised on `slot`.
void apply_report(FeatureHost &host, int slot, grenton::value_events::OneWire &fields,
                  grenton::value_events::HubSensor &hub, const Report &report);
// True when a hub that carries `sensors_on_hub` sensors takes one more under the board limit `limit`
// (board::kLimits.sensors_per_hub, 20 on the boards with the CLU modules).
bool hub_accepts(std::uint8_t sensors_on_hub, std::uint8_t limit);

} // namespace module_logic::one_wire

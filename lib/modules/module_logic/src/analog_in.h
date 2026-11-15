#pragma once

// Purpose: CLU behaviour of the AnalogIN object (class 12, lAnalogINClass) without Lua: the PowerSupplyVoltage of
// IO_MODULE_DIN_8 and DIGITAL_INPUT_MINI_FM (the same CLU class, dump:269960-269963) and the AnalogIN of ANALOG_DIN.
// The fields live in a grenton::value_events::AnalogIn owned by the engine; this file maps the feature indexes and
// methods onto them and raises the events of a module report through a FeatureHost.
// Threads: the grenton task only (and a native test).  Invariant: the fields hold volts (lib/modules/value_events).

#include "feature_host.h"
#include "value_events.h"

#include <cstdint>

namespace module_logic::analog_in
{

// Class number of AnalogIN / PowerSupplyVoltage.
constexpr int kClass = 12;
// Feature indexes (module_2_0_ANALOG_DIN_fv01_02.h, the order of lAnalogINClass_Properties, dump:30995-31002).
constexpr int kValue = 0;
constexpr int kValuePercent = 1;
constexpr int kScale = 2;
constexpr int kSensitivity = 3;
constexpr int kRawValue = 4;
constexpr int kMinValue = 5;
constexpr int kMaxValue = 6;

// How a set of a feature behaves.
enum class Access : std::uint8_t
{
  None,     // not a field of AnalogIN: the engine keeps a plain cell
  ReadOnly, // Value, Value%, RawValue: the CLU returns nil and keeps the field (TF-Bus 2.0 branch)
  Writable, // Scale, Sensitivity, MinValue, MaxValue
};

// Access of feature `feature`.
Access feature_access(int feature);
// Stores `value` into a Writable feature (MinValue only below max, MaxValue only above min); other features unchanged.
void set_feature(grenton::value_events::AnalogIn &fields, int feature, double value);
// Value of feature `feature` (Value scaled, Value% of max, the raw fields); false for a feature without a field.
bool get_feature(const grenton::value_events::AnalogIn &fields, int feature, double &value);
// Feature set by method `method` of lAnalogINClass_Methods (SetScale, SetSensitivity, SetInertia, SetMin, SetMax);
// -1 for SetInertia (no effect on TF-Bus 2.0) and for an unknown method.
int method_feature(int method);
// Module report of the voltage in hundredths of a volt (lAnalogINClass_Isr): the fields change and the events of
// the change are raised on `slot`.
void report(FeatureHost &host, int slot, grenton::value_events::AnalogIn &fields, std::uint32_t hundredths);

} // namespace module_logic::analog_in

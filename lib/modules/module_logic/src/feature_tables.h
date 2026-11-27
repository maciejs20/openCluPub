#pragma once

// Purpose: the feature tables of the module element classes as the CLU has them, shared by both engines (the Lua
// adapters of modules_objects register them as class tables, the static engine of src/grenton/lite/ sizes and types
// its feature cells from them): the OM interface XML features (lib/clu/clu_xml_tables; the native test
// test_feature_tables compares every copied row with it) plus the hidden class features of the CLU property tables
// that the XML lacks.  Data only (constexpr, in flash); any task.

#include "module_2_0_ANALOG_DIN_fv01_02.h"
#include "module_2_0_DIGITAL_INPUT_MINI_FM_fv01_02.h"
#include "module_2_0_IO_MODULE_DIN_8_fv02_02.h"
#include "xml_types.h"

#include <cstddef>

namespace module_logic::tables
{

namespace xml_ana = grenton::gen::module_2_0_ANALOG_DIN_fv01_02;
namespace xml_io8 = grenton::gen::module_2_0_IO_MODULE_DIN_8_fv02_02;
namespace xml_mini = grenton::gen::module_2_0_DIGITAL_INPUT_MINI_FM_fv01_02;

// DOUT (class 4): the IO_MODULE_DIN_8 XML features (kFw0Obj0Features) plus the hidden class features of
// lDoutClass_Properties (dump 0x206d8): 3 VoltageType, 4 VoltageValue, 5 Power, 7 Overload, 8 Frequency.
inline constexpr grenton::gen::XmlFeature kDoutFeatures[] = {
    {0, "Value", "num", "bool", nullptr, true, true},
    {6, "DistributedLogicGroup", "num", nullptr, "0-10000", true, true},
    {1, "StatisticState", "num", "number", nullptr, true, true},
    {2, "Load", "num", "W", "0-60000", true, true},
    {3, "VoltageType", "num", nullptr, nullptr, true, true},
    {4, "VoltageValue", "num", "V", nullptr, true, true},
    {5, "Power", "num", "W", nullptr, true, false},
    {7, "Overload", "num", "W", nullptr, true, true},
    {8, "Frequency", "num", "Hz", nullptr, true, false},
};
inline constexpr std::size_t kDoutFeatureCount = sizeof kDoutFeatures / sizeof kDoutFeatures[0];
static_assert(xml_io8::kFw0Obj0FeaturesCount == 4, "DOUT XML table changed: update kDoutFeatures");

// DIN (class 3): the XML features (kFw0Obj1Features, the same in DIGITAL_INPUT_MINI_FM) plus the hidden InputType
// (index 7, lDinClass_input_type N:112623).
inline constexpr grenton::gen::XmlFeature kDinFeatures[] = {
    {1, "Inertion", "num", "ms", "0-500", true, true},
    {2, "HoldDelay", "num", "ms", "100-5000", true, true},
    {3, "HoldInterval", "num", "ms", "100-2000", true, true},
    {0, "Value", "num", "bool", "0-1", true, false},
    {6, "DistributedLogicGroup", "num", nullptr, "0-10000", true, true},
    {4, "StatisticState", "num", "number", nullptr, true, true},
    {5, "Load", "num", "W", "0-60000", true, true},
    {7, "InputType", "num", nullptr, nullptr, true, true},
};
inline constexpr std::size_t kDinFeatureCount = sizeof kDinFeatures / sizeof kDinFeatures[0];
static_assert(xml_io8::kFw0Obj1FeaturesCount == 7, "DIN XML table changed: update kDinFeatures");
static_assert(xml_mini::kFw0Obj0FeaturesCount == 7, "MINI DIN XML table changed: update kDinFeatures");

// ANALOG_DIN AnalogIN (class 12): XML kFw0Obj1Features plus the hidden lAnalogINClass_Properties indexes 7
// StatisticState and 8 Load (dump 0x1f950; stored cells, A-6).
inline constexpr grenton::gen::XmlFeature kAinFeatures[] = {
    {4, "RawValue", "num", "V", "0-10", true, false},
    {0, "Value", "num", "V", "0-100000", true, false},
    {1, "Value%", "num", "%", "0-1000000", true, false},
    {2, "Scale", "num", "-", "0-10000", true, true},
    {3, "Sensitivity", "num", "V", "0-10", true, true},
    {5, "MinValue", "num", "scaled", nullptr, true, true},
    {6, "MaxValue", "num", "scaled", nullptr, true, true},
    {7, "StatisticState", "num", "number", nullptr, true, true},
    {8, "Load", "num", "W", nullptr, true, true},
};
inline constexpr std::size_t kAinFeatureCount = sizeof kAinFeatures / sizeof kAinFeatures[0];
static_assert(xml_ana::kFw0Obj1FeaturesCount == 7, "AnalogIN XML table changed: update kAinFeatures");

// ANALOG_DIN AnalogOUT (class 13): XML kFw0Obj0Features plus the hidden 6 StatisticState, 7 Load.
inline constexpr grenton::gen::XmlFeature kAoutFeatures[] = {
    {0, "Value", "num", "V", "0-10", true, true},
    {1, "ScaledValue", "num", "-", "0-100000", true, false},
    {2, "Scale", "num", "-", "0-10000", true, true},
    {3, "Ramp", "num", "ms", "0-15000", true, true},
    {4, "MinValue", "num", "V", "0-10", true, true},
    {5, "MaxValue", "num", "V", "0-10", true, true},
    {6, "StatisticState", "num", "number", nullptr, true, true},
    {7, "Load", "num", "W", nullptr, true, true},
};
inline constexpr std::size_t kAoutFeatureCount = sizeof kAoutFeatures / sizeof kAoutFeatures[0];
static_assert(xml_ana::kFw0Obj0FeaturesCount == 6, "AnalogOUT XML table changed: update kAoutFeatures");

// IO_MODULE_DIN_8 PowerSupplyVoltage (class 12): XML kFw0Obj2Features plus 2 Scale, 4 RawValue, 7 StatisticState,
// 8 Load.
inline constexpr grenton::gen::XmlFeature kIo8VoltageFeatures[] = {
    {0, "Value", "num", "V", "0-24", true, false},
    {1, "Value%", "num", "%", "0-1000000", true, false},
    {3, "Sensitivity", "num", "V", "0-10", true, true},
    {5, "MinValue", "num", "V", nullptr, true, true},
    {6, "MaxValue", "num", "V", nullptr, true, true},
    {2, "Scale", "num", "-", nullptr, true, true},
    {4, "RawValue", "num", "V", nullptr, true, false},
    {7, "StatisticState", "num", "number", nullptr, true, true},
    {8, "Load", "num", "W", nullptr, true, true},
};
inline constexpr std::size_t kIo8VoltageFeatureCount = sizeof kIo8VoltageFeatures / sizeof kIo8VoltageFeatures[0];
static_assert(xml_io8::kFw0Obj2FeaturesCount == 5, "IO8 voltage XML table changed: update kIo8VoltageFeatures");

// DIGITAL_INPUT_MINI_FM PowerSupplyVoltage (class 12): XML kFw0Obj1Features plus the same hidden indexes.
inline constexpr grenton::gen::XmlFeature kMiniVoltageFeatures[] = {
    {0, "Value", "num", "V", "0-24", true, false},
    {1, "Value%", "num", "%", "0-1000000", true, false},
    {3, "Sensitivity", "num", "V", "0-10", true, true},
    {5, "MinValue", "num", "scaled", nullptr, true, true},
    {6, "MaxValue", "num", "scaled", nullptr, true, true},
    {2, "Scale", "num", "-", nullptr, true, true},
    {4, "RawValue", "num", "V", nullptr, true, false},
    {7, "StatisticState", "num", "number", nullptr, true, true},
    {8, "Load", "num", "W", nullptr, true, true},
};
inline constexpr std::size_t kMiniVoltageFeatureCount = sizeof kMiniVoltageFeatures / sizeof kMiniVoltageFeatures[0];
static_assert(xml_mini::kFw0Obj1FeaturesCount == 5, "MINI voltage XML table changed: update kMiniVoltageFeatures");

// Module object (class 2, lModuleClass_Properties dump:33313: one entry, lModuleClass_Connected; lModuleClass_Methods
// is empty).  The class has no OM XML of its own (D-16 exception).  The cell keeps 1/0; a read gives a boolean like
// lua_pushboolean in lModuleClass_Connected (dump:276370).
inline constexpr grenton::gen::XmlFeature kModuleFeatures[] = {
    {0, "Connected", "num", "", "", true, false},
};
inline constexpr std::size_t kModuleFeatureCount = sizeof kModuleFeatures / sizeof kModuleFeatures[0];
inline constexpr int kModuleConnected = 0;

} // namespace module_logic::tables

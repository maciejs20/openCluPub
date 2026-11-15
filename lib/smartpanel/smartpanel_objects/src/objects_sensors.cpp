// PANELSENSTEMP (20) and PANELSENSLIGHT (21) Lua integration, like lSensClass of CLU 5.15.24 (one class for
// both objects: both answer properties 0-9 and method 0, whatever their XML lists) and the SmartPanel 7.0.6
// sampling stage that produces the reports (build/spec-smartpanel-objects.md S1-S4).
//
// - Memory: one SensorObject per sensor, created at OBJECT:new (construct_sensor) and freed on script reload
//   (on-demand rule, operator 2026-10-13).  Without memory the object answers from the host cells (nil / XML
//   cells) and receives no reports.
// - Setters / getters: write_results / push_results for 0-9 with the CLU conversions (pure functions in
//   lib/smartpanel/smartpanel_sensor); Lua errors from luaL_checknumber like the CLU.
// - Calibration (6) of either object reaches the one module-wide calibration byte (s_module_calibration) that the
//   temperature stage adds; 7, 8 and method 0 are TF-Bus 2.0 requests the 7.0.6 module ignores (CLU state only).
// - Seed: the last value a bound source gave before a script reload (seed_sensor_input) is the start value of the
//   new objects, like a real module that keeps measuring across the CLU reload (A-12, 0.3.41).
// - Reports: the injected value (set_sensor_value, A-12 filler 21.0 °C / 0 % until a source reports) is sampled on
//   every 100 ms tick (tick_sensors, called from the SmartPanel plugin tick); a module report goes through the CLU
//   report rule and raises OnOutOfRange / event 4 / OnValueChange(float) / OnValueRise / OnValueLower.
//
// All functions run on the grenton task only.

#include "objects_sensors.h"

#include <climits>
#include <cstdlib>

#include "lua.hpp"

#include "class_catalog.h"
#include "object_table.h"

#include "smartpanel_sensor.h"

namespace smartpanel
{
namespace
{

// lSensClass property indexes (IMG 0x22508, the same table for both classes).
constexpr int kPropValue = 0;
constexpr int kPropThreshold = 1;
constexpr int kPropSensitivity = 2;
constexpr int kPropMinValue = 3;
constexpr int kPropMaxValue = 4;
constexpr int kPropCalibThreshold = 5;
constexpr int kPropCalibration = 6;
constexpr int kPropHeight = 7;
constexpr int kPropCalibration2 = 8;
constexpr int kPropStatistic = 9;
// Method 0 (hidden recalibrate) is the only entry of the method table (IMG 0x22500).
constexpr int kMethodRecalibrate = 0;
// Maximum sensor objects visited per tick: one SmartPanel per controller (I-8) has one of each class.
constexpr int kMaxSensorsPerClass = 4;
// A-12 filler of a port without a source: 21.0 °C for the temperature, 0 % for the light.
constexpr double kTempFiller = 21.0;
constexpr double kLightFiller = 0.0;

// Start value per class (index 0 temperature, 1 light) set by seed_sensor_input; kept across reset_sensor_state.
struct SensorSeed
{
  bool has_value = false;
  double value = 0;
};
SensorSeed s_seed[2];

// Seed index of `class_id`: 0 temperature, 1 light, -1 another class.
int seed_index(int class_id)
{
  if (class_id == kClassSensTemp)
  {
    return 0;
  }
  return class_id == kClassSensLight ? 1 : -1;
}

// Sensor objects, keyed by the Vm slot; created at OBJECT:new, freed on reload.
object_table::ObjectTable<SensorObject> s_sensors{"panel_sensor",
                                                   static_cast<std::size_t>(grenton::runtime::kVmSlotCap)};

// Module-wide temperature calibration byte (module cfg_temp_calibration): written by Calibration (6) of either
// object; reset with the script (hipoteza Z-207: the module keeps it until the CLU sends a new one).
std::int8_t s_module_calibration = 0;

// Sensor object of `slot`, or nullptr (out of range / no memory at OBJECT:new).  Never allocates.
SensorObject *sensor_at(int slot)
{
  if (slot < 0 || slot >= grenton::runtime::kVmSlotCap)
  {
    return nullptr;
  }
  return s_sensors.find(slot);
}

// OBJECT:new of PANELSENSTEMP / PANELSENSLIGHT: creates the CLU fields with their defaults and the module stage
// fed with the seed of the class (the source value held across the reload), else the A-12 filler.
void construct_sensor(lua_State *state, int slot)
{
  SensorObject *obj = s_sensors.find_or_create(slot);
  if (obj != nullptr)
  {
    const bool temp = grenton::runtime::slot_class(state, slot) == kClassSensTemp;
    const SensorSeed &seed = s_seed[temp ? 0 : 1];
    obj->module.input = seed.has_value ? seed.value : (temp ? kTempFiller : kLightFiller);
  }
}

// Stores StatisticState like a generic number cell (A-6: stored only): integer kept as integer, other numbers as
// float, a value of another type changes nothing.
void store_statistic(lua_State *state, SensorCluState &clu)
{
  if (lua_isnumber(state, 3))
  {
    clu.statistic_is_int = lua_isinteger(state, 3) != 0;
    clu.statistic = clu.statistic_is_int ? static_cast<double>(lua_tointeger(state, 3)) : lua_tonumber(state, 3);
  }
}

// Applies a checked number `v` to property `index` of `clu`.  Returns false for an index without a numeric
// setter (Value, StatisticState, out of the table).
bool apply_numeric_set(SensorCluState &clu, int index, double v)
{
  switch (index)
  {
  case kPropThreshold:
    clu.threshold = sensor_tenths_from_set(v);
    return true;
  case kPropSensitivity:
    clu.sensitivity = sensor_sensitivity_from_set(v);
    return true;
  case kPropMinValue:
    clu.min_value = sensor_tenths_from_set(v);
    return true;
  case kPropMaxValue:
    clu.max_value = sensor_tenths_from_set(v);
    return true;
  case kPropCalibThreshold:
    sensor_set_calib_threshold(clu, v);
    return true;
  case kPropCalibration:
    clu.calibration = sensor_calibration_from_set(v);
    s_module_calibration = sensor_module_calibration(clu.calibration);
    return true;
  case kPropHeight:
    clu.height = sensor_height_from_set(v);
    return true;
  case kPropCalibration2:
    // Same field as 6, but a TF-Bus 2.0 request the 7.0.6 module does not answer: the module byte stays.
    clu.calibration = sensor_calibration_from_set(v);
    return true;
  default:
    return false;
  }
}

// obj:set(index, v) of a sensor: Value -> nil, nothing stored; 1-8 -> luaL_checknumber (Lua error otherwise) and
// the CLU conversion, nil; 9 -> stored only, nil.  -1 = not handled (no object memory, or an index outside the
// class table: the host answers nil).
int write_sensor(lua_State *state, int index)
{
  SensorObject *obj = sensor_at(grenton::runtime::self_slot(state));
  if (obj == nullptr || index < kPropValue || index > kPropStatistic)
  {
    return -1;
  }
  if (index == kPropStatistic)
  {
    store_statistic(state, obj->clu);
  }
  else if (index != kPropValue)
  {
    apply_numeric_set(obj->clu, index, luaL_checknumber(state, 3));
  }
  lua_pushnil(state);
  return 1;
}

// obj:get(index) of a sensor with the CLU types: tenths fields as floats (0.0 for raw 0), Sensitivity and height
// as integers, Calibration as float, StatisticState as stored.  -1 = not handled.
int read_sensor(lua_State *state, int index)
{
  const SensorObject *obj = sensor_at(grenton::runtime::self_slot(state));
  if (obj == nullptr)
  {
    return -1;
  }
  const SensorCluState &clu = obj->clu;
  switch (index)
  {
  case kPropValue:
    lua_pushnumber(state, sensor_tenths_get(clu.value));
    return 1;
  case kPropThreshold:
    lua_pushnumber(state, sensor_tenths_get(clu.threshold));
    return 1;
  case kPropSensitivity:
    lua_pushinteger(state, static_cast<lua_Integer>(clu.sensitivity));
    return 1;
  case kPropMinValue:
    lua_pushnumber(state, sensor_tenths_get(clu.min_value));
    return 1;
  case kPropMaxValue:
    lua_pushnumber(state, sensor_tenths_get(clu.max_value));
    return 1;
  case kPropCalibThreshold:
    // No zero test in this getter (IMG 0xa0868); the result is the same for 0.
    lua_pushnumber(state, sensor_tenths_get(clu.calib_threshold));
    return 1;
  case kPropCalibration:
  case kPropCalibration2:
    lua_pushnumber(state, sensor_calibration_get(clu.calibration));
    return 1;
  case kPropHeight:
    lua_pushinteger(state, static_cast<lua_Integer>(clu.height));
    return 1;
  case kPropStatistic:
    if (clu.statistic_is_int)
    {
      lua_pushinteger(state, static_cast<lua_Integer>(clu.statistic));
    }
    else
    {
      lua_pushnumber(state, clu.statistic);
    }
    return 1;
  default:
    return -1;
  }
}

// obj:execute(method, v): method 0 (hidden recalibrate) checks its number and answers nil – the TF-Bus 2.0 request
// it sends is ignored by the 7.0.6 module; any other method answers nil.
int execute_sensor(lua_State *state)
{
  const auto method = static_cast<std::uint8_t>(luaL_checkinteger(state, 2));
  if (method == kMethodRecalibrate)
  {
    luaL_checknumber(state, 3);
  }
  lua_pushnil(state);
  return 1;
}

// Raises the events of one CLU report plan on `slot` in order.
void raise_plan(lua_State *state, int slot, const SensorReportPlan &plan)
{
  for (std::uint8_t i = 0; i < plan.count; ++i)
  {
    const SensorStep &step = plan.steps[i];
    const int event = static_cast<int>(step.event);
    if (step.event == SensorEventId::ValueChange)
    {
      grenton::runtime::raise_event_with_number(state, slot, event, step.arg);
    }
    else
    {
      grenton::runtime::raise_event(state, slot, event);
    }
  }
}

// Advances the module stage of every sensor object of `class_id` by one tick; a report goes to the CLU rule.
void tick_class(lua_State *state, int class_id)
{
  int slots[kMaxSensorsPerClass];
  const int count = grenton::runtime::collect_class_slots(state, class_id, slots, kMaxSensorsPerClass);
  for (int i = 0; i < count; ++i)
  {
    SensorObject *obj = sensor_at(slots[i]);
    if (obj == nullptr)
    {
      continue;
    }
    const std::uint16_t sample = class_id == kClassSensTemp
                                     ? sensor_temp_sample(obj->module.input, s_module_calibration)
                                     : sensor_light_sample(obj->module.input);
    const SensorModuleTick tick = sensor_module_tick(obj->module, sample, obj->clu.sensitivity, obj->clu.threshold);
    if (tick.report)
    {
      raise_plan(state, slots[i], sensor_clu_report(obj->clu, tick.value));
    }
  }
}

} // namespace

// Injects the measured quantity of the sensor at `slot` (°C or %); the next ticks sample it.
void set_sensor_value(lua_State * /*state*/, int slot, int /*class_id*/, double value)
{
  SensorObject *obj = sensor_at(slot);
  if (obj != nullptr)
  {
    obj->module.input = value;
  }
}

// One 100 ms step of the module stage of both sensor classes.
void tick_sensors(lua_State *state)
{
  tick_class(state, kClassSensTemp);
  tick_class(state, kClassSensLight);
}

// Keeps the start value of `class_id` for the objects of the next script (see the header).
void seed_sensor_input(int class_id, bool has_value, double value)
{
  const int index = seed_index(class_id);
  if (index >= 0)
  {
    s_seed[index] = SensorSeed{has_value, value};
  }
}

// Frees every sensor object and resets the module calibration (new script); the seeds stay.
void reset_sensor_state()
{
  s_sensors.clear();
  s_module_calibration = 0;
}

// Wires the sensor callbacks (the same for both classes).
void configure_sensor_plugin(grenton::runtime::ClassPlugin &plugin)
{
  plugin.construct = &construct_sensor;
  plugin.write_results = &write_sensor;
  plugin.push_results = &read_sensor;
  plugin.execute = &execute_sensor;
}

} // namespace smartpanel

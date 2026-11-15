// PANELSENSTEMP (20) and PANELSENSLIGHT (21) logic, pure (no hardware, no Lua, no OS).
//
// Two halves, as on the real installation:
//   - CLU side (lSensClass of CLU 5.15.24, one class for both objects): the stored fields with the CLU types and
//     defaults, the exact setter / getter conversions and the report rule of the ISR that decides the events
//     (build/spec-smartpanel-objects.md S1-S3).
//   - Module side (SmartPanel 7.0.6 io_task / sensor code): sampling every 100 ms, averaging over the period sent
//     by the CLU (Sensitivity), calibration and clamp of the temperature, and the module threshold that decides
//     when a report goes to the CLU (S4).  The panel has no sensor, so the measured quantity is injected.
//
// The caller (lib/smartpanel/smartpanel_objects/src/objects_sensors.cpp) owns the memory: one SensorObject per
// sensor object, created at OBJECT:new.  Not thread-safe; the grenton task uses it.

#pragma once

#include <cstddef>
#include <cstdint>

namespace smartpanel
{

// Module sampling step (SmartPanel io_task, 100 ms) – the same as the CLU timer step.
constexpr std::uint32_t kSensorTimerStepMs = 100u;

// CLU fields of one sensor object (lSensClass init, IMG 0xa0c98): tenths fields are uint32.
struct SensorCluState
{
  std::uint32_t value = 0;            // Value (tenths), last module report
  std::uint32_t prev = 0;             // value of the last OnValueChange
  std::uint32_t calib_threshold = 1;  // hidden property 5 (tenths)
  std::uint32_t threshold = 10;       // Threshold (tenths)
  std::uint32_t sensitivity = 100;    // Sensitivity (ms)
  std::uint32_t min_value = 0;        // MinValue (tenths)
  std::uint32_t max_value = 60000;    // MaxValue (tenths)
  float calibration = 0.0f;           // Calibration x 10 (properties 6 and 8 share it)
  std::uint16_t height = 0;           // hidden property 7
  bool out_of_range = false;          // flag set by OnOutOfRange, cleared by event 4
  // StatisticState (9): stored only (A-6); kept like a generic number cell (integer or float as given).
  bool statistic_is_int = true;
  double statistic = 0.0;
};

// Module side of one sensor (SmartPanel 7.0.6 sampling / averaging / report threshold).
struct SensorModuleState
{
  double input = 0.0;              // injected measured quantity (°C or %), the A-12 filler until a source reports
  std::uint32_t acc_ms = 0;        // sampling accumulator (ms) of the running period
  std::uint32_t sum = 0;           // sum of the samples of the running period (tenths)
  std::uint16_t count = 0;         // number of samples of the running period
  std::uint16_t last_reported = 0; // last average sent to the CLU (hipoteza Z-207: starts at 0)
};

// One sensor object: CLU fields plus the module stage.
struct SensorObject
{
  SensorCluState clu;
  SensorModuleState module;
};

// --- CLU setters (S2) -------------------------------------------------------------------------------------------

// Threshold / MinValue / MaxValue / CalibTreshold set: raw = vcvt.u32((float)v * 10.0f) (float multiply).
std::uint32_t sensor_tenths_from_set(double v);
// Sensitivity set: d2uiz, below 100 -> 100, then 25600 and above -> 25500.
std::uint32_t sensor_sensitivity_from_set(double v);
// Calibration (6 and 8) set: (float)(v * 10.0) (double multiply), >= 100.00001f -> 100, < -100 -> -100.
float sensor_calibration_from_set(double v);
// Calibration value the CLU sends to the module (property 6 only): (int8)vcvt.s32(c).
std::int8_t sensor_module_calibration(float calibration_x10);
// Hidden height (7) set: (uint16)(int16)d2iz(v).
std::uint16_t sensor_height_from_set(double v);
// Hidden CalibTreshold (5) set: stored only while the current field is not 0 (a 0 sticks).
void sensor_set_calib_threshold(SensorCluState &s, double v);

// --- CLU getters (S2) -------------------------------------------------------------------------------------------

// Value / Threshold / MinValue / MaxValue get: 0.0 for raw 0, else (double)(float)(raw / 10.0).
double sensor_tenths_get(std::uint32_t raw);
// Calibration (6 and 8) get: (double)(c / 10.0f) (float divide).
double sensor_calibration_get(float calibration_x10);

// --- CLU report rule (S3) ---------------------------------------------------------------------------------------

// Lua events of a sensor (XML kFw0Obj2Events / kFw0Obj3Events plus the hidden event 4).
enum class SensorEventId : std::uint8_t
{
  ValueChange = 0, // OnValueChange, float argument Value / 10
  ValueRise = 1,   // OnValueRise
  ValueLower = 2,  // OnValueLower
  OutOfRange = 3,  // OnOutOfRange
  InRange = 4,     // event 4: return into [MinValue, MaxValue] (not in the XML, reachable with add_event(4, fn))
};

// One event to raise; `arg` is used only by ValueChange.
struct SensorStep
{
  SensorEventId event = SensorEventId::ValueChange;
  double arg = 0.0;
};

// Events of one module report in the order the CLU raises them (at most 3: range, change, direction).
struct SensorReportPlan
{
  SensorStep steps[3];
  std::uint8_t count = 0;
};

// Applies one module report `report` (tenths) to the CLU fields like the lSensClass ISR (IMG 0xa0d8c-0xa0ebc):
// an equal value changes nothing; otherwise Value is stored, the unsigned range test raises OutOfRange on every
// changed report outside the range or event 4 on the return, and |report - prev| >= Threshold raises
// OnValueChange(Value / 10 as float) then OnValueRise / OnValueLower and moves prev.
SensorReportPlan sensor_clu_report(SensorCluState &s, std::uint32_t report);

// --- Module stage (S4) ------------------------------------------------------------------------------------------

// Temperature sample in tenths: vcvt.s32(temp * 10.0f) + calibration; a negative 16-bit result gives 0.
std::uint16_t sensor_temp_sample(double temp_c, std::int8_t calibration);
// Light sample in tenths: the percent clamped to 0..100.0, tenths 0..1000.
std::uint16_t sensor_light_sample(double percent);

// Result of one module tick.
struct SensorModuleTick
{
  bool report = false;       // a report goes to the CLU
  std::uint16_t value = 0;   // the reported average (tenths)
};

// Advances the module stage by one 100 ms tick with the current `sample` (tenths), the CLU Sensitivity and
// Threshold (the values the CLU sends in its 0x16 configuration).  Period p = ((sensitivity / 100) & 0xFF) x 100 ms:
// samples are added while the accumulator is <= p, the next tick computes the integer average instead, resets the
// period and reports when |average - last reported| >= (uint16)threshold.
SensorModuleTick sensor_module_tick(SensorModuleState &m, std::uint16_t sample, std::uint32_t sensitivity,
                                    std::uint32_t threshold);

} // namespace smartpanel

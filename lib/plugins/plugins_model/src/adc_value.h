#pragma once

// ADC value channel of the ESP32 plugin as an ANALOG_DIN AnalogIN source (docs/clu-plugins.md 4.2, 4.4): the
// terminal voltage from the calibrated ADC voltage and the channel scale, the quantisation onto the 10-bit grid of
// the bound module input with the module's own formula and calibration table, the ports a value channel may be
// bound to and the range check of such a binding.
//
// Module behaviour (docs/module-firmware/reference/analog-din.md 3.1): every ≈101 ms one 10-bit conversion per
// input, no averaging; v = raw × scale / 1024 (AIN1–4 scale 1001, AIN5–6 scale 501), then the calibration of the
// input group:
//   v = 0       -> 0
//   v 1–50      -> v + 3          (AIN5–6: v + 2)
//   v 51–100    -> v + 4·v/100    (AIN5–6: v + 3·v/100)
//   v > 100     -> v + 5·v/1001   (AIN5–6: v + 5·v/501)
// rounded half away from zero, unit 0.01 V; full scale AIN1–4 1005 (10.05 V), AIN5–6 505 (5.05 V).  AIN7 is the
// module supply (fixed 24.0 V on the panel, A-4) and never takes a channel.  v is the integer quotient
// raw × scale / 1024 (truncated): only that gives the documented full scale 505 of AIN5–6 (1023 × 501 / 1024 =
// 500.5; 500 -> 504.99 -> 505, while 500.5 -> 505.5 -> 506); the corrections are kept as fractions until the one
// final rounding.
//
// Range rule of a binding (range_mismatch): with R = the channel's terminal full scale (scale_mv, or 3300 mV for a
// direct pin) and F = the port's full scale (10050 / 5050 mV), the binding does not fit when R > F (the channel can
// exceed the port; the top is clipped at 1023) or 2·R < F (the channel uses under half of the port's range).
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <cstdint>

#include "channel_binding.h"

namespace plugins
{

// Sampling period of the module's inputs in ms (analog-din.md 3.1: "every > 100 ms (≈101 ms)").
constexpr uint32_t kAdcValuePeriodMs = 101;

// ADC voltage at full scale of a direct pin channel (scale_mv 0): 3300 mV.
constexpr uint32_t kAdcDirectFullScaleMv = 3300;

// Highest code of the module's 10-bit conversion.
constexpr uint16_t kAinRawMax = 1023;

// Number of ANALOG_DIN inputs a value channel may feed (AIN1–AIN6, ports ain0..ain5).
constexpr uint8_t kAinBindableCount = 6;

// Input group of ANALOG_DIN: its scale and calibration table.
enum class AinGroup : uint8_t
{
  Ten = 0, // AIN1–4: scale 1001, 0–10.05 V
  Five,    // AIN5–6: scale 501, 0–5.05 V
};

// Group of AnalogIN index `ain` (0-based: 0..3 -> Ten, 4..5 -> Five).  The caller checks ain < kAinBindableCount.
AinGroup ain_group(uint8_t ain);

// Scale of a group (1001 / 501): v = raw × scale / 1024 in 0.01 V.
uint16_t ain_scale(AinGroup g);

// Full scale of a group in mV (10050 / 5050).
uint32_t ain_full_scale_mv(AinGroup g);

// Nominal range of a group in V for the texts (10 / 5).
uint8_t ain_nominal_v(AinGroup g);

// Calibration of the module on v given as the fraction `num` / `den` in 0.01 V (den > 0), rounded half away from
// zero.  Returns the reported value in 0.01 V.
int32_t ain_calibrate(int64_t num, int64_t den, AinGroup g);

// Value the module reports for the 10-bit code `raw10` (clamped to 0..1023): calibrate(raw10 × scale / 1024,
// truncated).
int32_t ain_module_value(uint16_t raw10, AinGroup g);

// Terminal voltage in mV of a channel from the calibrated ADC voltage `adc_mv`: `adc_mv` itself for scale 0
// (direct pin), otherwise adc_mv × scale_mv / 3300 rounded to the nearest mV.
uint32_t adc_terminal_mv(uint32_t adc_mv, uint32_t scale_mv);

// 10-bit code the module's converter would give for terminal voltage `terminal_mv` on an input of group `g`:
// clamp(floor(mV / 10 × 1024 / scale), 0, 1023).
uint16_t ain_quantise(uint32_t terminal_mv, AinGroup g);

// The whole chain: calibrated ADC mV and the channel scale -> the value of the bound input in 0.01 V.
int32_t adc_value_hundredths(uint32_t adc_mv, uint32_t scale_mv, AinGroup g);

// Terminal full scale of a channel in mV: scale_mv, or 3300 for a direct pin (scale_mv 0).
uint32_t adc_channel_range_mv(uint32_t scale_mv);

// True when a channel of terminal full scale `channel_mv` does not fit an input of group `g` (rule above).
bool ain_range_mismatch(uint32_t channel_mv, AinGroup g);

// Bindable inputs a channel of terminal full scale `channel_mv` fits: bit n = ain<n> (n < kAinBindableCount).
uint8_t ain_fit_mask(uint32_t channel_mv);

// A module port as a value channel sees it: the AnalogIN index of a bindable port.
struct AinPort
{
  bool bindable = false; // ANALOG_DIN ain0..ain5
  uint8_t ain = 0;       // 0-based AnalogIN index (ain0 = AIN1)
};

// Port `port_id` of a module of type `type_name`: bindable for "ANALOG_DIN" ports "ain0".."ain5"; "ain6" (AIN7, the
// supply) and every other port or type are not.  nullptr arguments are not bindable.
AinPort ain_port(const char *type_name, const char *port_id);

// Ranges of a value binding for the dashboard (range_mismatch): nominal V of the port and the channel's mV.
struct AinBindingRange
{
  uint8_t port_v = 0;
  uint32_t channel_mv = 0;
};

// Binding check of a value channel with scale `scale_mv` to port `port_id` of type `type_name`: KindMismatch for a
// port that is not bindable, RangeMismatch when the ranges do not fit (`out` filled), None otherwise.
BindingIssue adc_value_binding_issue(const char *type_name, const char *port_id, uint32_t scale_mv,
                                     AinBindingRange &out);

} // namespace plugins

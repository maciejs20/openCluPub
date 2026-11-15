#pragma once

// ADC calibration of the ESP32 value channels (docs/clu-plugins.md 4.2): turns a raw ADC1 reading of analogRead()
// (12 bit, attenuation 12 dB – the Arduino defaults) into millivolts with the chip's ESP-IDF calibration scheme
// (curve fitting on the ESP32-S3, line fitting on the classic ESP32).  The raw value comes from analogRead(), which
// is adc_oneshot_read() on the unit handle the Arduino core owns: ESP-IDF allows one oneshot handle per unit, and
// the threshold channels and the pin samples already read ADC1 through it.  The calibration handle is independent
// of that handle and is created once, on the first conversion.
//
// Threads: cluplug task only (the value channels are read there).  The handle is created once and kept.

#include <cstdint>

namespace plugins::adc_cal
{

// Converts raw reading `raw` (0..4095) of ADC1 into millivolts at the pin.  False when the calibration scheme could
// not be created or the conversion failed (each IDF error is logged once); `mv` is then unchanged.
bool raw_to_mv(int raw, uint32_t &mv);

} // namespace plugins::adc_cal

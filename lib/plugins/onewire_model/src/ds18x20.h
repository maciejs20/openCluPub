#pragma once

// DS18B20 / DS1822 and DS18S20 thermometers without hardware (docs/clu-plugins.md 13): the 9-byte
// scratchpad (CRC, resolution, temperature register), the conversion to 1/16 °C and to the 1/10 °C of the
// CLU sensor object, and the conversion time of a resolution.
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <cstdint>

#include "onewire_proto.h"

namespace onewire_model
{

// Bytes of the scratchpad (8 data bytes and the CRC).
constexpr int kScratchpadLen = 9;

// Longest conversion (12 bits, DS18S20 always): the data sheets' tCONV maximum.
constexpr uint32_t kConversionMaxMs = 750;

// Result of a scratchpad read.
enum class ReadError : uint8_t
{
  Ok = 0,
  NoResponse,   // all bytes 0xFF: nobody answered the match ROM (sensor removed)
  AllZero,      // all bytes 0: a shorted bus or a device holding the line low
  Crc,          // byte 8 is not the CRC8 of bytes 0-7 (noise on the line)
  Unsupported,  // the family is not a thermometer of this file
};

// One reading.
struct Reading
{
  int32_t sixteenths = 0; // temperature in 1/16 °C
  uint8_t bits = 12;      // resolution of the conversion (9-12; DS18S20 reports 12 with COUNT_REMAIN)
};

// Checks and converts a scratchpad of a sensor of `family`.
// DS18B20: the 16-bit temperature register in 1/16 °C; the configuration register (byte 4, bits 5-6)
// gives 9-12 bits and the undefined low bits of a lower resolution are cleared (data sheet "Temperature
// Register Format").  DS18S20: the half-degree register with the extended resolution of the data sheet,
// TEMP_READ - 0.25 + (COUNT_PER_C - COUNT_REMAIN) / COUNT_PER_C with TEMP_READ the register without its
// 0.5 bit; with COUNT_PER_C other than 16 the half-degree value is kept (9 bits).
ReadError parse_scratchpad(Family family, const uint8_t (&sp)[kScratchpadLen], Reading &out);

// 1/16 °C to the 1/10 °C of the CLU sensor report, rounded half away from zero (25.0625 -> 251,
// -25.0625 -> -251).
int16_t to_tenths(int32_t sixteenths);

// 1/16 °C to the hundredths a 1-Wire hub module computes (DIGITAL_IN_FM `ow_ds18b20_poll` 0x30b8:
// raw * 6 + raw / 4, C division toward zero, so -1 → -6, -3 → -18); the hub model (value_events hub_report.h)
// works on them.
int32_t hub_hundredths(int32_t sixteenths);

// Conversion time of a resolution: 9 bits 94 ms, 10 bits 188 ms, 11 bits 375 ms, 12 bits (and anything
// else) 750 ms (DS18B20 data sheet, tCONV maximum).
uint32_t conversion_ms(uint8_t bits);

// API text of a read error ("ok", "no_response", "all_zero", "crc", "unsupported"; docs/api.md).
const char *read_error_name(ReadError e);

} // namespace onewire_model

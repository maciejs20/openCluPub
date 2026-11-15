#pragma once

// Per-sensor correction of the 1-Wire thermometers (operator 2026-10-19, docs/odstepstwa.md): y = a * x + b for the
// sensors listed in `/plugins/onewire-cal.json`, applied by the 1-Wire plugin before the value reaches the ONE_WIRE
// module objects, the MQTT temperatures and the web page.  A sensor not in the table, or whose entry is switched
// off, passes through unchanged.  The real CLU has no such correction.
//
// File (and PUT body of /api/plugins/onewire/calibration with the same "items"; docs/api.md):
//   {"type":"onewire-cal","schema":1,"items":[{"id":"2865f502612206c6","a":0.984573,"b":1.093883,"enabled":true}]}
// `id` is the thermometer ROM in the text form of the bus table (16 hex digits, family first, valid CRC), `a` the
// slope (kCalAMin..kCalAMax), `b` the offset in °C (kCalBMin..kCalBMax), `enabled` whether the entry is applied.
// The table holds at most the board's sensor limit (the caller's `cap`); the caller owns its storage.
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

#include "onewire_proto.h"

namespace onewire_model
{

// Type and schema of the file.
inline constexpr char kCalType[] = "onewire-cal";
constexpr uint16_t kCalSchema = 1;

// Ranges of the coefficients, both bounds accepted.  A DS18B20 is within ±0.5 °C from -10 to +85 °C and ±2 °C over
// its whole range (data sheet); the measured corrections of the operator's ten sensors are a 0.964..1.095 and
// b -1.93..+1.56 °C.  A slope off by up to 50 % and an offset of up to 10 °C (five times the full-range error) leave
// room for any real sensor, while a typing error (a = 10, b in tenths) is refused.
constexpr float kCalAMin = 0.5f;
constexpr float kCalAMax = 1.5f;
constexpr float kCalBMin = -10.0f;
constexpr float kCalBMax = 10.0f;

// Decimals the file keeps of a coefficient (the operator's values have six).
constexpr int kCalDecimals = 6;

// One entry of the table.
struct CalEntry
{
  Rom rom;
  float a = 1.0f;
  float b = 0.0f;
  bool enabled = false;
};

// Coefficients a sensor uses: `on` false = no entry or its entry off (the value passes through).
struct Coeff
{
  bool on = false;
  float a = 1.0f;
  float b = 0.0f;
};

// Value of a reading after the correction, in the two units the plugin hands on.
struct Corrected
{
  int32_t hundredths = 0; // value posted to the ONE_WIRE module objects (the hub model's unit)
  int16_t tenths = 0;     // value of the web page and the MQTT temperatures
};

// Result of parse_calibration().
enum class CalError : uint8_t
{
  Ok = 0,
  NotObject,  // the document is not a JSON object
  WrongType,  // "type" is not "onewire-cal"
  Schema,     // "schema" is not 1
  Items,      // "items" missing or not an array
  TooMany,    // more entries than the table holds
  Item,       // an entry is not an object
  Id,         // "id" missing, not 16 hex digits, a bad CRC or not a thermometer family
  Duplicate,  // the same id twice
  A,          // "a" missing, not a number or out of range
  B,          // "b" missing, not a number or out of range
  Enabled,    // "enabled" missing or not a bool
};

// Error and the entry it concerns (valid for the entry errors).
struct CalResult
{
  CalError error = CalError::Ok;
  uint8_t index = 0;
};

// Longest text of one written entry, its separator included: 52 B of keys and punctuation, the 16 ROM digits
// counted there, "1.500000" for a and "-10.000000" for b.
constexpr std::size_t kCalEntryTextMax = 70;
// Text around the entries: {"type":"onewire-cal","schema":1,"items":[ and ]} plus the terminating NUL.
constexpr std::size_t kCalFrameTextMax = 45;

// Buffer that write_calibration() needs for `cap` entries.
constexpr std::size_t cal_text_max(std::size_t cap)
{
  return kCalFrameTextMax + cap * kCalEntryTextMax;
}

// Parses the file `in` into `out` (room for `cap` entries); `count` = entries read.  On an error `out` and `count`
// hold what was read before it (the caller keeps its old table).
CalResult parse_calibration(JsonVariantConst in, CalEntry *out, uint8_t cap, uint8_t &count);

// Writes the file text of `count` entries into `buf` (`cap` bytes, NUL-terminated); returns its length, 0 when it
// does not fit.
std::size_t write_calibration(const CalEntry *entries, uint8_t count, char *buf, std::size_t cap);

// True when `v` is a finite number within [lo, hi].
bool cal_in_range(float v, float lo, float hi);

// Coefficients of `rom` in the table (`count` entries; `entries` may be nullptr with count 0).
Coeff cal_lookup(const CalEntry *entries, uint8_t count, const Rom &rom);

// `sixteenths` (the averaged reading in 1/16 °C) with `c` applied: off = the unchanged conversions (hub_hundredths,
// to_tenths); on = a * t + b rounded half away from zero to 1/100 and to 1/10 °C.
Corrected cal_apply(const Coeff &c, int32_t sixteenths);

// True when a reading corrected with `next` can differ from one corrected with `prev`: switched on or off, or other
// coefficients while on (the coefficients of an entry that is off do not matter).
bool cal_differs(const Coeff &prev, const Coeff &next);

// True when the tables `a` (`na` entries) and `b` (`nb`) would write the same file: the same count and, entry by entry
// in order, the same ROM, switch and coefficients at the kCalDecimals the file keeps.  Decides whether a settings
// restore rewrites /plugins/onewire-cal.json.  nullptr is allowed with a count of 0.
bool cal_tables_equal(const CalEntry *a, uint8_t na, const CalEntry *b, uint8_t nb);

// Polish text of an error for the API.
const char *cal_error_text(CalError error);

// API field of an error ("items", "items[2].a"...) into `out` (`cap` bytes); empty for NotObject.
void cal_error_field(const CalResult &r, char *out, std::size_t cap);

} // namespace onewire_model

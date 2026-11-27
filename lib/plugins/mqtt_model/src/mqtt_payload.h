#pragma once

// Payload of an MQTT input channel -> value of a module port (docs/clu-plugins.md 12.4).
//
// Without a field path the whole payload is the value; with one ("temperature", "sensor.temp") the
// payload must be a JSON object and the value is the field the path names (each name one object
// level).  The value is then read by the target of the bound port:
//   Binary (a DIN port): JSON true / false, the numbers 0 and 1 (also 0.0, 1.0), and the texts
//          "0", "1", "true", "false" (a quoted string or a bare payload).  Anything else: NotBinary.
//   Number (a value port): a JSON number or a text that is a whole decimal number ("23.5", "-4",
//          "1e2"; not hexadecimal "0x10", not "inf" or "nan"), finite, within [min, max] of the port
//          (devices::value_info: temperature -55..125
//          for ONEW_SENSOR, 0..45 for PANELSENSTEMP, light 0..100 for PANELSENSLIGHT, 0..10 V for
//          AnalogIN).  A bool or other text: NotNumber; outside the range: OutOfRange.
//   BinaryGesture (a bound binary input, mqtt_gesture.h): the Binary forms, and the gesture texts "click", "short",
//          "long", "hold:<s>" (a quoted string or a bare payload; <s> 1..range.max seconds).  Anything else: NotBinary.
// A bare payload (no field path) may end with spaces, tabs or a line end ("33\n", "1\r\n" from command-line
// tools); they are ignored.  Leading white space is still refused.
// A rejected payload changes nothing; the caller counts the error (dashboard).
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <ArduinoJson.h>

#include "mqtt_gesture.h"

#include <cstddef>
#include <cstdint>

namespace mqtt_model
{

// What the bound port takes.
enum class Target : uint8_t
{
  Binary = 0, // DIN port
  Number,     // value port (AnalogIN, ONEW_SENSOR, PANELSENSTEMP, PANELSENSLIGHT)
  BinaryGesture, // a bound binary input: levels and press gestures
};

enum class DecodeError : uint8_t
{
  Ok = 0,
  Empty,        // no payload
  TooLong,      // longer than the caller's payload limit
  NotJson,      // a field path is set but the payload is not a JSON object
  FieldMissing, // the path names no value of the object (or crosses a non-object)
  NotBinary,    // not one of the binary forms
  NotNumber,    // not a number
  OutOfRange,   // a number outside [min, max]
  GestureBusy,  // a gesture found the channel's gesture queue full (counted like a rejected payload)
};

// Decoded value: `binary` for Target::Binary, `number` for Target::Number; for Target::BinaryGesture either `binary`
// (gesture None) or the gesture `gesture` with its hold seconds `hold_s`.
struct Decoded
{
  bool binary = false;
  double number = 0;
  GestureKind gesture = GestureKind::None;
  uint16_t hold_s = 0;
};

// Range of a value port (ignored for Target::Binary; for Target::BinaryGesture `max` is the longest hold in seconds).
struct Range
{
  double min = 0;
  double max = 0;
};

// Decodes `len` bytes of `data` (not NUL-terminated) for `target`.  `field` is the channel's path
// ("" = the whole payload).  `max_len` is the payload limit (cfg::kMqttPayloadMax); `alloc` the JSON
// allocator (nullptr = the default heap).  Returns Ok and fills `out`, or the error and leaves `out`
// unchanged.
DecodeError decode_payload(const char *data, std::size_t len, const char *field, Target target, Range range,
                           std::size_t max_len, ArduinoJson::Allocator *alloc, Decoded &out);

// API text of an error ("ok", "empty", "too_long", "not_json", "field_missing", "not_binary",
// "not_number", "out_of_range", "gesture_busy").
const char *decode_error_name(DecodeError error);

} // namespace mqtt_model

// Field-filtered parsing of beWave hub state payloads (docs/gate-alarm/alarm.md 6.3, 2.2-2.4, 3.2). Only the fields
// openClu uses are read; every field records whether it was present, so an absent field never reads as 0. The `sn`
// is copied as the raw digit string of the payload text, never through a number (the hub sends 64-bit values that
// a double would round again). Pure functions, no state, any task.
#pragma once

#include "bewave_topic.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace bewave_map
{

// Result of parsing one payload.
enum class ParseResult : std::uint8_t
{
  Ok,        // a JSON object; Record filled
  Empty,     // zero-length payload (MQTT deletion of a retained message)
  Malformed, // not a JSON object
};

// A 0/1 field that also accepts false/true; any other value is Unknown.
enum class Bit : std::uint8_t
{
  Absent,
  Off,
  On,
  Unknown,
};

// Fields of one state message; std::nullopt = absent in the payload.
struct Record
{
  std::optional<std::string> name;
  std::optional<std::string> type;
  std::optional<std::string> sn; // raw digit text
  Bit violation = Bit::Absent;
  std::optional<std::string> input_state;
  Bit on_off = Bit::Absent;
  std::optional<std::string> arming_status;
  std::optional<std::string> alarm_status;
  std::optional<std::int32_t> battery;
  std::optional<std::int32_t> signal;
  std::optional<float> temperature; // number or numeric text
  std::optional<std::int32_t> alarm_detected;
  std::optional<std::string> fw_version;
  std::optional<std::string> mac;
  // Profile only (alarm.md 2.2 page fields, 3.6 default flag).
  std::optional<std::int32_t> is_default;
  std::optional<std::int32_t> entry_time;
  std::optional<std::int32_t> exit_time;
  std::optional<std::int32_t> exit_time_counting;
  std::optional<std::int32_t> arm_with_bypasses;
};

// Parses `payload` of a topic of `kind` into `out` (reset first). Profile fields are read only for Profile.
ParseResult parse(TopicKind kind, std::string_view payload, Record &out);

// Returns the raw digit text of the top-level-looking `"sn":` key (optional quotes) or nullopt when absent or not
// digits. Scans the text, so no numeric conversion ever touches the value.
std::optional<std::string> raw_sn(std::string_view payload);

} // namespace bewave_map

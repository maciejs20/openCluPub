#pragma once

// Plugin instance file `/plugins/<id>.json` (docs/clu-plugins.md 4.7): the common fields `type`,
// `name`, `schema` and `board`, and the classification of a file found in the plugin directory.
// A file with an unknown type is not deleted: the plugin stays on the list as "unknown type" with a
// warning on the dashboard.
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

namespace plugins
{

// Schema version of the ESP32 plugin file (the only one known).
constexpr uint16_t kEsp32Schema = 1;

// Longest plugin name in a file.
constexpr std::size_t kInstanceNameMax = 32;

enum class InstanceFileError : uint8_t
{
  Ok = 0,
  MissingType,   // no "type"
  MissingName,   // no "name"
  MissingSchema, // no "schema"
  MissingBoard,  // no "board"
  WrongBoard,    // configuration made for another board
  UnknownSchema, // unknown schema version
  NameTooLong,   // name longer than kInstanceNameMax
};

struct InstanceFileView
{
  const char *type = nullptr;  // "esp32"
  const char *name = nullptr;  // name given by the operator
  uint16_t schema = 0;         // schema version
  const char *board = nullptr; // board id
};

// Checks the common fields of a parsed file.  `board_id` is the expected board id
// (e.g. "waveshare-s3-lcd43").  Returns Ok also for a type this firmware does not know: whether the
// type exists is decided by classify_instance_file() or the caller.
InstanceFileError validate_instance_file(
    const char *type, const char *name,
    uint16_t schema, const char *board,
    const char *board_id);

// What a file of the plugin directory is, as the plugin list shows it.
enum class InstanceIssue : uint8_t
{
  Ok = 0,      // known type, valid common fields
  NotObject,   // not a JSON object (or not JSON at all: the caller passes a null variant)
  Invalid,     // a common field is missing or of the wrong type, or the name is too long
  UnknownType, // a type this firmware does not have (e.g. after a firmware change)
  OtherBoard,  // made for another board
  BadSchema,   // a schema version the type does not know
};

// Classifies a parsed file.  `known_types` / `type_count` is the type registry of the firmware.
InstanceIssue classify_instance_file(JsonVariantConst root, const char *board_id, const char *const *known_types,
                                     std::size_t type_count);

// API text of a file issue of a plugin file that is not used ("ok", "not_json", "invalid",
// "unknown_type", "other_board", "bad_schema"; docs/api.md).
const char *instance_issue_name(InstanceIssue issue);

} // namespace plugins

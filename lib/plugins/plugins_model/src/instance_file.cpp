// Plugin instance file: check of the common fields and classification of a file found in the plugin
// directory (docs/clu-plugins.md 4.7).  Part of lib/plugins/plugins_model; pure logic.

#include "instance_file.h"

#include <cstring>

namespace plugins
{

// Order of the checks: required fields first, then the board, then the schema.
InstanceFileError validate_instance_file(
    const char *type, const char *name,
    uint16_t schema, const char *board,
    const char *board_id)
{
  if (type == nullptr || type[0] == '\0')
  {
    return InstanceFileError::MissingType;
  }
  if (name == nullptr || name[0] == '\0')
  {
    return InstanceFileError::MissingName;
  }
  if (std::strlen(name) > kInstanceNameMax)
  {
    return InstanceFileError::NameTooLong;
  }
  if (schema == 0)
  {
    return InstanceFileError::MissingSchema;
  }
  if (board == nullptr || board[0] == '\0')
  {
    return InstanceFileError::MissingBoard;
  }
  if (board_id != nullptr && std::strcmp(board, board_id) != 0)
  {
    return InstanceFileError::WrongBoard;
  }
  if (schema != kEsp32Schema)
  {
    return InstanceFileError::UnknownSchema;
  }
  return InstanceFileError::Ok;
}

// The type is checked before the board and the schema: a file of an unknown type is reported as
// such, whatever its other fields say.
InstanceIssue classify_instance_file(JsonVariantConst root, const char *board_id, const char *const *known_types,
                                     std::size_t type_count)
{
  if (!root.is<JsonObjectConst>())
  {
    return InstanceIssue::NotObject;
  }
  const char *type = root["type"].is<const char *>() ? root["type"].as<const char *>() : nullptr;
  const char *name = root["name"].is<const char *>() ? root["name"].as<const char *>() : nullptr;
  const char *board = root["board"].is<const char *>() ? root["board"].as<const char *>() : nullptr;
  const uint16_t schema = root["schema"].is<uint16_t>() ? root["schema"].as<uint16_t>() : 0;
  if (type == nullptr || type[0] == '\0')
  {
    return InstanceIssue::Invalid;
  }
  bool known = false;
  for (std::size_t i = 0; i < type_count; ++i)
  {
    known = known || std::strcmp(known_types[i], type) == 0;
  }
  if (!known)
  {
    return InstanceIssue::UnknownType;
  }
  switch (validate_instance_file(type, name, schema, board, board_id))
  {
  case InstanceFileError::Ok: return InstanceIssue::Ok;
  case InstanceFileError::WrongBoard: return InstanceIssue::OtherBoard;
  case InstanceFileError::UnknownSchema: return InstanceIssue::BadSchema;
  default: return InstanceIssue::Invalid;
  }
}

// Fixed API text of each issue.
const char *instance_issue_name(InstanceIssue issue)
{
  switch (issue)
  {
  case InstanceIssue::Ok: return "ok";
  case InstanceIssue::NotObject: return "not_json";
  case InstanceIssue::Invalid: return "invalid";
  case InstanceIssue::UnknownType: return "unknown_type";
  case InstanceIssue::OtherBoard: return "other_board";
  case InstanceIssue::BadSchema: return "bad_schema";
  }
  return "invalid";
}

} // namespace plugins

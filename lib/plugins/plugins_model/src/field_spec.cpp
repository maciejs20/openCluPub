// FieldSpec logic (docs/clu-plugins.md 4.2): validation of one value, visibility condition, parsing
// and writing of a configuration object, and the description for the web form.  Part of
// lib/plugins/plugins_model; pure logic.

#include "field_spec.h"

#include <cstring>

namespace plugins
{
namespace
{

// API text of a field type.
const char *type_text(FieldType type)
{
  switch (type)
  {
  case FieldType::Bool: return "bool";
  case FieldType::Int: return "int";
  case FieldType::Enum: return "enum";
  case FieldType::Gpio: return "gpio";
  }
  return "?";
}

// Converts one JSON value to the int32_t form of `spec`.  Returns Ok and sets `out`, or BadType /
// BadEnum when the JSON type or the enum text does not fit.
FieldValidError convert(const FieldSpec &spec, JsonVariantConst v, int32_t &out)
{
  switch (spec.type)
  {
  case FieldType::Bool:
    if (!v.is<bool>())
    {
      return FieldValidError::BadType;
    }
    out = v.as<bool>() ? 1 : 0;
    return FieldValidError::Ok;
  case FieldType::Int:
  case FieldType::Gpio:
    // A float or a number outside int32_t is not an integer of this field.
    if (!v.is<int32_t>())
    {
      return FieldValidError::BadType;
    }
    out = v.as<int32_t>();
    return FieldValidError::Ok;
  case FieldType::Enum:
  {
    if (!v.is<const char *>())
    {
      return FieldValidError::BadType;
    }
    const int idx = enum_index(spec, v.as<const char *>());
    if (idx < 0)
    {
      return FieldValidError::BadEnum;
    }
    out = idx;
    return FieldValidError::Ok;
  }
  }
  return FieldValidError::BadType;
}

} // namespace

// Checks one converted value against the type and range of `spec`.
FieldValidError validate_field(const FieldSpec &spec, int32_t value)
{
  switch (spec.type)
  {
  case FieldType::Bool:
    return (value == 0 || value == 1) ? FieldValidError::Ok : FieldValidError::OutOfRange;

  case FieldType::Int:
    return (value < spec.min_val || value > spec.max_val) ? FieldValidError::OutOfRange : FieldValidError::Ok;

  case FieldType::Enum:
    if (spec.enum_values == nullptr || value < 0)
    {
      return FieldValidError::BadEnum;
    }
    for (int32_t idx = 0; spec.enum_values[idx] != nullptr; ++idx)
    {
      if (idx == value)
      {
        return FieldValidError::Ok;
      }
    }
    return FieldValidError::BadEnum;

  case FieldType::Gpio:
    return value < 0 ? FieldValidError::NotGpio : FieldValidError::Ok;
  }
  return FieldValidError::Ok;
}

// Linear search by id; descriptions are a few fields long.
int find_field(const FieldSpec *fields, std::size_t count, const char *id)
{
  if (id == nullptr)
  {
    return -1;
  }
  for (std::size_t i = 0; i < count; ++i)
  {
    if (std::strcmp(fields[i].id, id) == 0)
    {
      return static_cast<int>(i);
    }
  }
  return -1;
}

// Linear search in the nullptr-terminated enum list.
int enum_index(const FieldSpec &spec, const char *text)
{
  if (spec.type != FieldType::Enum || spec.enum_values == nullptr || text == nullptr)
  {
    return -1;
  }
  for (int i = 0; spec.enum_values[i] != nullptr; ++i)
  {
    if (std::strcmp(spec.enum_values[i], text) == 0)
    {
      return i;
    }
  }
  return -1;
}

// The condition names another field of the same description by id; the named field must itself be visible, so a
// chain (scale_mv -> value -> mode) hides a whole branch.  The walk is bounded by `count` (a cycle in a
// description ends hidden instead of looping).
bool field_visible(const FieldSpec *fields, std::size_t count, std::size_t index, const int32_t *values)
{
  std::size_t at = index;
  for (std::size_t depth = 0; depth <= count; ++depth)
  {
    const VisibleWhen &cond = fields[at].visible_when;
    if (cond.field == nullptr)
    {
      return true;
    }
    const int other = find_field(fields, count, cond.field);
    if (other < 0 || values[other] != cond.value)
    {
      return false;
    }
    at = static_cast<std::size_t>(other);
  }
  return false;
}

// Copies the default of every field.
void field_defaults(const FieldSpec *fields, std::size_t count, int32_t *values)
{
  for (std::size_t i = 0; i < count; ++i)
  {
    values[i] = fields[i].default_val;
  }
}

// Works on a local copy so a rejected object leaves `values` as it was.
FieldParseResult parse_fields(JsonObjectConst in, const FieldSpec *fields, std::size_t count, int32_t *values)
{
  FieldParseResult res;
  if (count > kFieldMax)
  {
    res.error = FieldValidError::Unknown;
    return res;
  }
  int32_t work[kFieldMax] = {};
  std::memcpy(work, values, count * sizeof(int32_t));

  // Stage 1: every key must be a field with a value of its type.
  for (JsonPairConst kv : in)
  {
    const int idx = find_field(fields, count, kv.key().c_str());
    if (idx < 0)
    {
      res.error = FieldValidError::Unknown;
      return res;
    }
    const FieldValidError err = convert(fields[idx], kv.value(), work[idx]);
    if (err != FieldValidError::Ok)
    {
      res.error = err;
      res.field = static_cast<uint8_t>(idx);
      return res;
    }
  }

  // Stage 2: hidden fields fall back to their defaults (a value for a hidden field is not used,
  // so it is not checked either); visible fields must be valid.  The visibility is evaluated on
  // the values after stage 1, so a condition field changed in the same object counts.
  int32_t visible_from[kFieldMax] = {};
  std::memcpy(visible_from, work, count * sizeof(int32_t));
  for (std::size_t i = 0; i < count; ++i)
  {
    if (!field_visible(fields, count, i, visible_from))
    {
      work[i] = fields[i].default_val;
      continue;
    }
    const FieldValidError err = validate_field(fields[i], work[i]);
    if (err != FieldValidError::Ok)
    {
      res.error = err;
      res.field = static_cast<uint8_t>(i);
      return res;
    }
  }
  std::memcpy(values, work, count * sizeof(int32_t));
  return res;
}

// Hidden fields are left out, so a saved file holds only what is in use.
void write_fields(JsonObject out, const FieldSpec *fields, std::size_t count, const int32_t *values)
{
  for (std::size_t i = 0; i < count; ++i)
  {
    if (!field_visible(fields, count, i, values))
    {
      continue;
    }
    const FieldSpec &f = fields[i];
    switch (f.type)
    {
    case FieldType::Bool:
      out[f.id] = values[i] != 0;
      break;
    case FieldType::Enum:
      out[f.id] = (values[i] >= 0 && validate_field(f, values[i]) == FieldValidError::Ok) ? f.enum_values[values[i]]
                                                                                           : "";
      break;
    case FieldType::Int:
    case FieldType::Gpio:
      out[f.id] = values[i];
      break;
    }
  }
}

// One object per field; the page builds the form and the visibility from it.
void field_specs_to_json(JsonArray out, const FieldSpec *fields, std::size_t count)
{
  for (std::size_t i = 0; i < count; ++i)
  {
    const FieldSpec &f = fields[i];
    JsonObject o = out.add<JsonObject>();
    o["id"] = f.id;
    o["label"] = f.label;
    o["type"] = type_text(f.type);
    if (f.type == FieldType::Int || f.type == FieldType::Gpio)
    {
      o["min"] = f.min_val;
      o["max"] = f.max_val;
      o["default"] = f.default_val;
    }
    else if (f.type == FieldType::Bool)
    {
      o["default"] = f.default_val != 0;
    }
    else if (f.enum_values != nullptr)
    {
      o["default"] = f.enum_values[f.default_val];
      JsonArray vals = o["values"].to<JsonArray>();
      JsonArray labels = o["labels"].to<JsonArray>();
      for (int v = 0; f.enum_values[v] != nullptr; ++v)
      {
        vals.add(f.enum_values[v]);
        labels.add(f.enum_labels != nullptr ? f.enum_labels[v] : f.enum_values[v]);
      }
    }
    if (f.visible_when.field != nullptr)
    {
      JsonObject cond = o["visible_when"].to<JsonObject>();
      cond["field"] = f.visible_when.field;
      const int other = find_field(fields, count, f.visible_when.field);
      if (other >= 0 && fields[other].type == FieldType::Enum && fields[other].enum_values != nullptr &&
          validate_field(fields[other], f.visible_when.value) == FieldValidError::Ok)
      {
        cond["value"] = fields[other].enum_values[f.visible_when.value];
      }
      else if (other >= 0 && fields[other].type == FieldType::Bool)
      {
        // A bool condition is a JSON boolean, like the option values the page compares it with.
        cond["value"] = f.visible_when.value != 0;
      }
      else
      {
        cond["value"] = f.visible_when.value;
      }
    }
  }
}

} // namespace plugins

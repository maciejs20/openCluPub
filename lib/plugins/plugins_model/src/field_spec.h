#pragma once

// Description of the configuration fields of a plugin or a channel (FieldSpec,
// docs/clu-plugins.md 4.2).  One description serves both the validation of the configuration JSON
// here and the form of the web page (field_specs_to_json()), so a plugin needs no own JS.
// Field types: bool, int, enum, gpio.  The `secret` and `text` types come with the plugin types
// that need them.
//
// A configuration is an array of int32_t values, one per field, in the order of the description
// (bool: 0/1, enum: index into enum_values, int/gpio: the number).
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

namespace plugins
{

enum class FieldType : uint8_t
{
  Bool = 0,
  Int,
  Enum,
  Gpio,
};

// Visibility condition (optional): the field is shown and used only when field `field` has value
// `value` (for an enum field: the index of the value; for a bool field 0/1) and that field is visible itself.
struct VisibleWhen
{
  const char *field = nullptr; // nullptr = always visible
  int32_t value = 0;
};

// One configuration field.
struct FieldSpec
{
  const char *id;    // JSON key
  const char *label; // Polish label for the web page
  FieldType type;
  // Int / Gpio: range [min, max].  Enum: unused (the list decides).
  int32_t min_val = 0;
  int32_t max_val = 0;
  int32_t default_val = 0;
  // Enum: the JSON values, nullptr-terminated.
  const char *const *enum_values = nullptr;
  VisibleWhen visible_when = {};
  // Enum: Polish labels of the values for the web page, same order as enum_values (nullptr = use the values).
  const char *const *enum_labels = nullptr;
};

// Largest number of fields one description may have (parse_fields() works on a local copy).
constexpr std::size_t kFieldMax = 16;

// "No field" index of a result.
constexpr uint8_t kNoField = 0xFF;

// Result of validating one value.
enum class FieldValidError : uint8_t
{
  Ok = 0,
  OutOfRange, // value outside [min, max] (bool: not 0/1)
  BadEnum,    // index outside enum_values
  NotGpio,    // negative GPIO number
  BadType,    // JSON value of the wrong type (e.g. text for a number)
  Unknown,    // a key the description does not have
};

// Validates one value already converted to int32_t (bool: 0/1, enum: index, gpio: number).
FieldValidError validate_field(const FieldSpec &spec, int32_t value);

// Index of the field `id` in `fields`, or -1.
int find_field(const FieldSpec *fields, std::size_t count, const char *id);

// Index of `text` in the enum values of `spec`, or -1 (also for a field that is not an enum).
int enum_index(const FieldSpec &spec, const char *text);

// Evaluates the visibility condition of field `index` on the configuration `values`.  True when
// the field has no condition, or the field it names has the required value and is visible itself (the chain
// is followed); false when a named field does not exist or the chain is longer than `count`.
bool field_visible(const FieldSpec *fields, std::size_t count, std::size_t index, const int32_t *values);

// Fills `values` with the default of every field.
void field_defaults(const FieldSpec *fields, std::size_t count, int32_t *values);

// Result of parse_fields().
struct FieldParseResult
{
  FieldValidError error = FieldValidError::Ok;
  uint8_t field = kNoField; // index of the field with the error; kNoField for an unknown key
};

// Applies the JSON object `in` onto `values` (which hold the starting configuration, e.g. the
// defaults).  Every key must be a field of the description with a value of its type.  After the
// keys are applied, every field hidden by its condition gets its default and is not validated;
// every visible field must pass validate_field().  On error `values` is unchanged.
// `count` must be at most kFieldMax.
FieldParseResult parse_fields(JsonObjectConst in, const FieldSpec *fields, std::size_t count, int32_t *values);

// Writes the visible fields of `values` into `out` (bool as true/false, enum as its text).
void write_fields(JsonObject out, const FieldSpec *fields, std::size_t count, const int32_t *values);

// Writes the description for the web form: one object per field with id, label, type, range,
// default, enum values and labels and the visibility condition (enum condition as its text, bool as a boolean).
void field_specs_to_json(JsonArray out, const FieldSpec *fields, std::size_t count);

} // namespace plugins

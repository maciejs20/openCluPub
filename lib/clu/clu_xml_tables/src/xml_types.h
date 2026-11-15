#pragma once

// Common tables generated from Object Manager XML (docs/grenton.md, D-16).
// Each file in this directory keeps data in its own namespace so that the CLU
// interface and module interfaces can be included together.

#include <cstddef>
#include <cstdint>

namespace grenton::gen
{

struct XmlFeature
{
  std::int16_t index;
  const char *name;
  const char *value_type;
  const char *unit;
  const char *range;
  bool can_get;
  bool can_set;
};

// XML <method> descriptor.
// set_value: the numeric value of the XML `set=` attribute; -1 when the attribute is absent.
// This is the second argument that OM passes to execute(<index>, <set_value>) (F-79).
struct XmlMethod
{
  std::int16_t index;
  const char *name;
  const char *call;
  std::int16_t set_value; // XML set= attribute; -1 when absent (F-79)
};

struct XmlEvent
{
  std::int16_t address;
  const char *name;
};

struct XmlNameValue
{
  const char *name;
  const char *value;
};

struct XmlModuleObject
{
  int class_id;
  int count;
  const char *name;
  const char *direction;
  const char *fw_type;
  const char *fw_api_ver;
  const XmlFeature *features;
  std::size_t feature_count;
  const XmlMethod *methods;
  std::size_t method_count;
  const XmlEvent *events;
  std::size_t event_count;
};

}  // namespace grenton::gen

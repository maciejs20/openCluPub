#pragma once

// Purpose: name lookups in the generated XML tables of the GATE ALARM classes (D-16: indices by name, never typed in
// by hand).  Shared by the Satel and Jablotron files of this library.  No state; any thread.

#include <cstddef>
#include <cstring>

#include "xml_types.h"

namespace gate_alarm_objects::detail
{

// Index of feature `name` in `features` (`n` rows); -1 when missing.
inline int feature_index(const grenton::gen::XmlFeature *features, std::size_t n, const char *name)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    if (std::strcmp(features[i].name, name) == 0)
    {
      return features[i].index;
    }
  }
  return -1;
}

// Index of method `name` in `methods` (`n` rows); -1 when missing.
inline int method_index(const grenton::gen::XmlMethod *methods, std::size_t n, const char *name)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    if (std::strcmp(methods[i].name, name) == 0)
    {
      return methods[i].index;
    }
  }
  return -1;
}

} // namespace gate_alarm_objects::detail

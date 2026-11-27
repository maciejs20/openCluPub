#pragma once

// Class registration of the native suites (native tests only): the built-in classes plus the SmartPanel classes,
// as on a board with the SmartPanel feature (the firmware passes the same registration from src/grenton).
// Single-threaded tests.

#include "clu_builtin.h"
#include "clu_registry.h"
#include "smartpanel_objects.h"

namespace test_support
{

// Registers the built-in classes and the SmartPanel classes; false when the catalogue refused one.
inline bool register_all_classes()
{
  static constexpr clu_registry::Registration kExtra[] = {smartpanel::register_plugin};
  return clu_builtin::register_all(kExtra, sizeof kExtra / sizeof kExtra[0]);
}

} // namespace test_support

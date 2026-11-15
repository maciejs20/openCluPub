#pragma once

// Row type of test_platform_lists.

#include "core/supervisor_lists.h"

namespace platform_lists_test
{

// One expanded list entry: enumerator, name, number, stringified last column ("" when the list has none).
struct Row
{
  const char *id;
  const char *name;
  int number;
  const char *column;
};

} // namespace platform_lists_test

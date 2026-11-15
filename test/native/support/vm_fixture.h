#pragma once

// Test fixture of the virtual-object suites (native tests only): one Vm with the class catalogue, a CLU RTC driven
// by the uptime hook (1970 + uptime before the CLU NTP point), om.lua loading, Lua evaluation to text and plugin
// ticks in 100 ms steps.  Single-threaded tests.

#include "class_catalog.h"
#include "clu_registry.h"
#include "registry.h"
#include "req_eval.h"
#include "main_lua.h"

#include <unity.h>

#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <string>

namespace test_support
{

// Seconds since start, the CLU RTC of the fixture Vm.
inline std::uint32_t &fixture_uptime()
{
  static std::uint32_t uptime = 0;
  return uptime;
}

// Uptime hook of the fixture Vm.
inline std::uint32_t fixture_uptime_hook()
{
  return fixture_uptime();
}

// The fixture Vm.
inline grenton::runtime::Vm &fixture_vm()
{
  static grenton::runtime::Vm vm;
  return vm;
}

// Registers every class, opens the Vm with the uptime clock and UTC as the panel zone; false on failure.
inline bool fixture_open()
{
  setenv("TZ", "UTC0", 1);
  tzset();
  if (!test_support::register_all_classes() || !fixture_vm().open(nullptr, nullptr))
  {
    return false;
  }
  fixture_vm().set_runtime(nullptr, fixture_uptime_hook, nullptr);
  return true;
}

// Loads `om` as om.lua (the test fails on a load error) and arms the plugin ticks at time 0.
inline void fixture_load(const std::string &om)
{
  TEST_ASSERT_TRUE(load_scripts(fixture_vm(), nullptr, 0, om.c_str(), om.size(), nullptr, 0, nullptr));
  fixture_vm().advance(0);
}

// Evaluates `expr` and returns the answer text (the test fails on a Lua error).
inline std::string fixture_eval(const std::string &expr)
{
  char out[1024] = {};
  const grenton::runtime::ReqReply reply = fixture_vm().eval(expr, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind),
                                expr.c_str());
  return out;
}

// True when evaluating `expr` raises a Lua error.
inline bool fixture_error(const std::string &expr)
{
  char out[256] = {};
  return fixture_vm().eval(expr, out, sizeof out, nullptr, 0).kind == grenton::runtime::ReqKind::RuntimeError;
}

// Runs `steps` plugin ticks of 100 ms after `from_ms`, moving the RTC with them; returns the new time.
inline std::uint32_t fixture_ticks(std::uint32_t from_ms, int steps)
{
  const std::uint32_t to = from_ms + static_cast<std::uint32_t>(steps) * grenton::runtime::kLuaTimerStepMs;
  fixture_uptime() = to / 1000u;
  fixture_vm().advance(to);
  return to;
}

} // namespace test_support

// Purpose: native tests of the Thermostat (class 18) through Lua, against the CLU 5.15.24 behaviour: defaults and
// fixed-point values, return codes of the setters, Start / Stop / State, events, Mode and the mode methods,
// Source and Control bindings (string with `_fresk`, object), the queued recalculation, analogue and cooling
// output, the hidden Scheduler (Data, Min, Max), the heat-up timer, the poll, the control function of DOUT, the
// 1-Wire and -255 filters, the pool of 64 and the persisted record (first-update rule, off event after a restore).
// Run: bash .claude/skills/openclu-coding/test.sh test_thermostat

#include "class_catalog.h"
#include "clu_registry.h"
#include "../../support/registry.h"
#include "req_eval.h"
#include "../../support/main_lua.h"
#include "../../support/md5_ref.h"
#include "../../support/settings_file.h"

#include "object_settings/settings_usr.h"
#include "object_table.h"
#include "scheduler/scheduler.h"
#include "thermostat/thermostat.h"
#include "value_io/value_io.h"

#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace
{

grenton::runtime::Vm g_vm;
// Seconds since start for the CLU clock (1970-01-01, a Thursday).
std::uint32_t g_uptime_s = 0;
// Time of the plugin ticks run so far.
std::uint32_t g_now_ms = 0;

// Uptime hook of the test Vm.
std::uint32_t test_uptime()
{
  return g_uptime_s;
}

// The production Data string shape: every pair "#/" (5833), offset 0, divide by 270 (21.6037 degC).
std::string production_data()
{
  std::string data;
  for (int k = 0; k < 672; ++k)
  {
    data += "#/";
  }
  return data + "+00:30";
}

// Loads `om` as om.lua and arms the plugin ticks; fails the test when the load fails.
void load(const std::string &om)
{
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, om.c_str(), om.size(), nullptr, 0, nullptr));
  g_now_ms = 0;
  g_vm.advance(g_now_ms);
}

// Evaluates `expr` and returns the answer text (the test fails on a Lua error).
std::string eval(const std::string &expr)
{
  char out[256] = {};
  const grenton::runtime::ReqReply reply = g_vm.eval(expr, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  return out;
}

// Evaluates `call` and returns "<math.type> <tostring>" of its first result (the integer / float subtype).
std::string typed(const std::string &call)
{
  return eval("(function() local r = " + call + " return math.type(r) .. ' ' .. tostring(r) end)()");
}

// Runs `steps` plugin ticks of 100 ms (queued recalculations run on the next tick).
void ticks(int steps)
{
  g_now_ms += static_cast<std::uint32_t>(steps) * 100u;
  g_vm.advance(g_now_ms);
}

// Script part: THE bound to the source thermostat SRC (its PointValue, feature 3, is the input) with the Control
// text "SETOUT(%v)", and event counters.  kSrc creates SRC with an input of 20.0.
const char *kTheBound = "function SETOUT(v) OUT = v end\n"
                        "THE = OBJECT:new(18, \"THE1\")\n"
                     "ch, st, sp, on, off, hon, hoff = 0, 0, 0, 0, 0, 0, 0\n"
                     "THE:add_event(0, function() ch = ch + 1 end)\n"
                     "THE:add_event(1, function() st = st + 1 end)\n"
                     "THE:add_event(2, function() sp = sp + 1 end)\n"
                     "THE:add_event(3, function() on = on + 1 end)\n"
                     "THE:add_event(4, function() off = off + 1 end)\n"
                     "THE:add_event(5, function() hon = hon + 1 end)\n"
                     "THE:add_event(6, function() hoff = hoff + 1 end)\n"
                     "THE:set(0, {SRC, 3})\n"
                     "THE:set(1, \"SETOUT(%v)\")\n";
const char *kSrc = "SRC = OBJECT:new(18, \"SRC1\")\nSRC:set(3, 20.0)\n";

// Script with SRC at input `input` followed by kTheBound and `rest`.
std::string bound_at(const char *input, const std::string &rest)
{
  return std::string("SRC = OBJECT:new(18, \"SRC1\")\nSRC:set(3, ") + input + ")\n" + kTheBound + rest;
}

} // namespace

// Unity hook: a fresh clock and no SETTINGS.USR before each test.
void setUp()
{
  g_uptime_s = 0;
  test_support::erase_settings();
}

// Unity hook after each test.
void tearDown()
{
}

// Create / Init defaults: 22.0, 7.0, hysteresis 2.0, State 0, Mode 0; Source / Control read nil; CurrentTemp
// without a source gives no result; the fan features have their Construct values.
void test_thermostat_defaults()
{
  load("THE = OBJECT:new(18, \"THE1\")\n");
  TEST_ASSERT_EQUAL_STRING("22.0", eval("tostring(THE:get(3))").c_str());
  TEST_ASSERT_EQUAL_STRING("7.0", eval("tostring(THE:get(4))").c_str());
  TEST_ASSERT_EQUAL_STRING("2.0", eval("tostring(THE:get(5))").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(6)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(7)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(8)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(2)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:get(1)").c_str());
  TEST_ASSERT_EQUAL_STRING("22.0", eval("tostring(THE:get(12))").c_str());
  TEST_ASSERT_EQUAL_STRING("0.0", eval("tostring(THE:get(13))").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("select('#', THE:get(14))").c_str());
  TEST_ASSERT_EQUAL_STRING("4294967295.0", eval("tostring(THE:get(18))").c_str());
  TEST_ASSERT_EQUAL_STRING("2.0", eval("tostring(THE:get(23))").c_str());
  TEST_ASSERT_EQUAL_STRING("4294967296.0", eval("tostring(THE:get(24))").c_str());
  TEST_ASSERT_EQUAL_STRING("0.0", eval("tostring(THE:get(25))").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:get(15)").c_str());
}

// Fixed-point storage: PointValue 22.9 (double product), Holiday 23.3 -> 23.3 (float product 23300), hysteresis
// 0.0015 -> 0.001 (truncated), a negative hysteresis 0.0; TargetTemp is the float of the set point.
void test_thermostat_fixed_point_values()
{
  load("THE = OBJECT:new(18, \"THE1\")\nTHE:set(3, 22.9)\nTHE:set(4, 23.3)\nTHE:set(5, 0.0015)\n");
  TEST_ASSERT_EQUAL_STRING("22.9", eval("tostring(THE:get(3))").c_str());
  TEST_ASSERT_EQUAL_STRING("23.3", eval("tostring(THE:get(4))").c_str());
  TEST_ASSERT_EQUAL_STRING("0.001", eval("tostring(THE:get(5))").c_str());
  char expected[32];
  std::snprintf(expected, sizeof expected, "%.17g", static_cast<double>(22.9f));
  TEST_ASSERT_EQUAL_STRING(expected, eval("string.format('%.17g', THE:get(12))").c_str());
  eval("THE:set(5, -1)");
  TEST_ASSERT_EQUAL_STRING("0.0", eval("tostring(THE:get(5))").c_str());
}

// OutputType: a string is code 1, 2 is code 2, -1 stores AUTO (read -1), 1 analogue.
void test_thermostat_output_type_codes()
{
  load("THE = OBJECT:new(18, \"THE1\")\n");
  TEST_ASSERT_EQUAL_STRING("integer 1", typed("THE:set(2, '1')").c_str());
  TEST_ASSERT_EQUAL_STRING("2", eval("THE:set(2, 2)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:set(2, -1)").c_str());
  TEST_ASSERT_EQUAL_STRING("-1", eval("THE:get(2)").c_str());
  eval("THE:set(2, 1)");
  TEST_ASSERT_EQUAL_STRING("1", eval("THE:get(2)").c_str());
}

// OnChange on every change of PointValue, also the first om.lua set; the same value raises nothing;
// Increase / DecreaseDegree change by 1.0 with OnChange; a non-number PointValue is a Lua error.
void test_thermostat_point_value_on_change()
{
  load(std::string(kSrc) + kTheBound + "THE:set(3, 22.9)\n");
  TEST_ASSERT_EQUAL_STRING("1", eval("ch").c_str());
  eval("THE:set(3, 22.9)");
  TEST_ASSERT_EQUAL_STRING("1", eval("ch").c_str());
  eval("THE:execute(2)");
  TEST_ASSERT_EQUAL_STRING("23.9", eval("tostring(THE:get(3))").c_str());
  eval("THE:execute(3)");
  TEST_ASSERT_EQUAL_STRING("22.9", eval("tostring(THE:get(3))").c_str());
  TEST_ASSERT_EQUAL_STRING("3", eval("ch").c_str());
  char out[64] = {};
  const grenton::runtime::ReqReply reply = g_vm.eval("THE:set(3, 'x')", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError), static_cast<int>(reply.kind));
}

// Start needs a Control and a source value (else code 1, nothing changes); OnStart on every successful call.
void test_thermostat_start_conditions()
{
  load("function SETOUT(v) OUT = v end\nTHE = OBJECT:new(18, \"THE1\")\nst = 0\n"
       "THE:add_event(1, function() st = st + 1 end)\n");
  TEST_ASSERT_EQUAL_STRING("1", eval("THE:execute(0)").c_str());
  eval("THE:set(0, '21.0')");
  TEST_ASSERT_EQUAL_STRING("1", eval("THE:execute(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(6)").c_str());
  eval("THE:set(1, 'SETOUT(%v)')");
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:execute(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:execute(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("THE:get(6)").c_str());
  TEST_ASSERT_EQUAL_STRING("2", eval("st").c_str());
}

// Stop raises OnStop on every call; State set: 1 failing gives 1, 0 stops, other values change nothing; every
// State set raises vector 8 with the integer.
void test_thermostat_stop_and_state_set()
{
  load(std::string(kSrc) + kTheBound + "sv = nil\nTHE:add_event(8, function(s, a) sv = a[1] end)\n");
  eval("THE:execute(1)");
  eval("THE:execute(1)");
  TEST_ASSERT_EQUAL_STRING("2", eval("sp").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:set(6, 1)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("THE:get(6)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:set(6, 2)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("THE:get(6)").c_str());
  TEST_ASSERT_EQUAL_STRING("2", eval("sv").c_str());
  eval("THE:set(6, 0)");
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(6)").c_str());
  TEST_ASSERT_EQUAL_STRING("3", eval("sp").c_str());
  load("THE = OBJECT:new(18, \"THE1\")\n");
  TEST_ASSERT_EQUAL_STRING("1", eval("THE:set(6, 1)").c_str());
}

// Source codes: other type integer 1; a table not {OBJECT, index} the access code as a number (a Control that is
// not a table: 1.0); a string that does
// not evaluate integer 3; a good string evaluates with `_fresk` (global, visible) and reads back nil.
void test_thermostat_source_codes_and_fresk()
{
  load("SRC = OBJECT:new(18, \"SRC1\")\nTHE = OBJECT:new(18, \"THE1\")\n");
  TEST_ASSERT_EQUAL_STRING("integer 1", typed("THE:set(0, 5)").c_str());
  TEST_ASSERT_EQUAL_STRING("float 2.0", typed("THE:set(0, {})").c_str());
  TEST_ASSERT_EQUAL_STRING("2.0", eval("tostring(THE:set(0, {5, 3}))").c_str());
  TEST_ASSERT_EQUAL_STRING("1.0", eval("tostring(THE:set(1, 7))").c_str());
  TEST_ASSERT_EQUAL_STRING("3.0", eval("tostring(THE:set(0, {SRC, 'x'}))").c_str());
  TEST_ASSERT_EQUAL_STRING("integer 3", typed("THE:set(0, '1 +')").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:set(0, '21.5')").c_str());
  TEST_ASSERT_EQUAL_STRING("21.5", eval("tostring(THE:get(14))").c_str());
  TEST_ASSERT_EQUAL_STRING("21.5", eval("tostring(_fresk)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:get(0)").c_str());
  // A string source with a non-number value reads 0.
  eval("THE:set(0, \"'abc'\")");
  TEST_ASSERT_EQUAL_STRING("0.0", eval("tostring(THE:get(14))").c_str());
}

// A failed string Source / Control set keeps the previous binding (A-36).
void test_thermostat_failed_string_keeps_binding()
{
  load("function SETOUT(v) OUT = v end\nTHE = OBJECT:new(18, \"THE1\")\nTHE:set(0, '20.5')\n"
       "THE:set(1, 'SETOUT(%v)')\n");
  TEST_ASSERT_EQUAL_STRING("3", eval("THE:set(0, 'bad +')").c_str());
  TEST_ASSERT_EQUAL_STRING("20.5", eval("tostring(THE:get(14))").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("THE:set(1, 'SETOUT(%v')").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:execute(0)").c_str());
}

// A string Control is evaluated at set time as `_fresk = <text>` with `%v` = "0" (ReadableResult of 0.0), so it
// must be an expression (a function call): OUT becomes the integer 0.
void test_thermostat_control_string_switches_off_at_set()
{
  load("OUT = 5\nfunction SETOUT(v) OUT = v end\nTHE = OBJECT:new(18, \"THE1\")\nTHE:set(1, 'SETOUT(%v)')\n");
  TEST_ASSERT_EQUAL_STRING("integer 0", eval("math.type(OUT) .. ' ' .. OUT").c_str());
}

// Recalculation by events through the Lua event queue: Start queues OnStart's recalculation, run when the call (here
// the load of om.lua) ends; the Source object's vector 0 recalculates; OnOutOn / OnOutOff on the transitions; gets
// have no side effect.
void test_thermostat_recalculation_by_events()
{
  load(bound_at("20.0", "THE:execute(0)\n"));
  TEST_ASSERT_EQUAL_STRING("1", eval("OUT").c_str());
  TEST_ASSERT_EQUAL_STRING("1.0", eval("tostring(THE:get(13))").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("on").c_str());
  eval("SRC:set(3, 23.5)");
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("0", eval("OUT").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("off").c_str());
  // Inside the band (21..23 with hysteresis 2.0) nothing changes.
  eval("SRC:set(3, 21.5)");
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("0", eval("OUT").c_str());
}

// A source value of -255 (WRONG_TEMPERATURE_VALUE) is ignored.
void test_thermostat_wrong_temperature_ignored()
{
  load(bound_at("20.0", "THE:execute(0)\n"));
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("1", eval("OUT").c_str());
  eval("SRC:set(3, -255)");
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("1", eval("OUT").c_str());
}

// Analogue output ramps over h/2: hysteresis 1.0, input 0.25 above the set point gives 0.5 ("%.2f" text).
void test_thermostat_analog_ramp()
{
  load(bound_at("21.0", "THE:set(2, 1)\nTHE:set(5, 1.0)\nTHE:execute(0)\n"));
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("1", eval("OUT").c_str());
  eval("SRC:set(3, 22.25)");
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("0.5", eval("tostring(OUT)").c_str());
  TEST_ASSERT_EQUAL_STRING("0.5", eval("tostring(THE:get(13))").c_str());
}

// Cooling (ControlDirection 1) is 1 - heating: a warm input switches the output on.
void test_thermostat_cooling_inverts()
{
  load(bound_at("23.5", "THE:set(7, 1)\nTHE:execute(0)\n"));
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("1", eval("OUT").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("THE:get(7)").c_str());
}

// Production om.lua order: after Data the thermostat runs in Mode 2, State 1 with the schedule set point; OnChange
// once (22.0 -> 22.9), OnStart once; Min / Max through the hidden Scheduler.
void test_thermostat_data_production_sequence()
{
  const std::string data = production_data();
  load(bound_at("21.0", "THE:set(2, 0)\nTHE:set(3, 22.9)\nTHE:set(4, 17)\nTHE:set(5, 0.2)\nTHE:set(7, 0)\n"
       "THE:set(9, '" + data + "')\nTHE:set(10, 0)\nTHE:set(11, 30)\n"));
  TEST_ASSERT_EQUAL_STRING("2", eval("THE:get(8)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("THE:get(6)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("ch").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("st").c_str());
  char expected[32];
  std::snprintf(expected, sizeof expected, "%.9g", static_cast<double>(static_cast<float>(5833.0 / 270.0)));
  TEST_ASSERT_EQUAL_STRING(expected, eval("string.format('%.9g', THE:get(12))").c_str());
  TEST_ASSERT_EQUAL_STRING("0.0", eval("tostring(THE:get(10))").c_str());
  TEST_ASSERT_EQUAL_STRING("30.0", eval("tostring(THE:get(11))").c_str());
  TEST_ASSERT_EQUAL_STRING("true", eval("THE:get(9) == '" + data + "'").c_str());
}

// Data without bindings: AUTO is set, Start fails silently (nil); a wrong length answers 101 and leaves the mode.
void test_thermostat_data_codes_without_bindings()
{
  load("THE = OBJECT:new(18, \"THE1\")\n");
  TEST_ASSERT_EQUAL_STRING("101", eval("THE:set(9, 'abc')").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(8)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:set(9, '" + production_data() + "')").c_str());
  TEST_ASSERT_EQUAL_STRING("2", eval("THE:get(8)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(6)").c_str());
}

// Mode set: 1 raises OnHolidayModeOn on every call; 0 raises OnHolidayModeOff only from holiday; 2 needs the
// hidden Scheduler; 3 with 0 minutes does nothing; other values nothing.
void test_thermostat_mode_set()
{
  load(std::string(kSrc) + kTheBound);
  eval("THE:set(8, 3, 1.5, 0)");
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(8)").c_str());
  eval("THE:set(8, 3, 1.5, 2)");
  TEST_ASSERT_EQUAL_STRING("3", eval("THE:get(8)").c_str());
  TEST_ASSERT_EQUAL_STRING("23.5", eval("tostring(THE:get(12))").c_str());
  eval("THE:set(8, 1)");
  eval("THE:set(8, 1)");
  TEST_ASSERT_EQUAL_STRING("2", eval("hon").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("THE:get(8)").c_str());
  TEST_ASSERT_EQUAL_STRING("7.0", eval("tostring(THE:get(12))").c_str());
  eval("THE:set(8, 0)");
  eval("THE:set(8, 0)");
  TEST_ASSERT_EQUAL_STRING("1", eval("hoff").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(8)").c_str());
  eval("THE:set(8, 2)");
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(8)").c_str());
  eval("THE:get(10)");
  eval("THE:set(8, 2)");
  TEST_ASSERT_EQUAL_STRING("2", eval("THE:get(8)").c_str());
  eval("THE:set(8, 5)");
  TEST_ASSERT_EQUAL_STRING("2", eval("THE:get(8)").c_str());
}

// Holiday methods raise their events on every call; Mode reads 3 over holiday while a heat-up value is set;
// AutoModeStart needs the hidden Scheduler, AutoModeStop clears AUTO.
void test_thermostat_mode_methods()
{
  load(std::string(kSrc) + kTheBound);
  eval("THE:execute(5)");
  eval("THE:execute(5)");
  TEST_ASSERT_EQUAL_STRING("2", eval("hon").c_str());
  eval("THE:execute(4, 1.0, 5)");
  TEST_ASSERT_EQUAL_STRING("3", eval("THE:get(8)").c_str());
  eval("THE:execute(6)");
  eval("THE:execute(6)");
  TEST_ASSERT_EQUAL_STRING("2", eval("hoff").c_str());
  eval("THE:execute(7)");
  TEST_ASSERT_EQUAL_STRING("3", eval("THE:get(8)").c_str());
  load(std::string(kSrc) + kTheBound);
  eval("THE:execute(7)");
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(8)").c_str());
  eval("THE:get(11)");
  eval("THE:execute(7)");
  TEST_ASSERT_EQUAL_STRING("2", eval("THE:get(8)").c_str());
  eval("THE:execute(8)");
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(8)").c_str());
}

// Heat-up timer: steps 1 s after creation, then every 60 s; a 1-minute heat-up ends at the second step.
void test_thermostat_heatup_timer_grid()
{
  load("THE = OBJECT:new(18, \"THE1\")\nTHE:execute(4, 1.0, 1)\n");
  TEST_ASSERT_EQUAL_STRING("3", eval("THE:get(8)").c_str());
  ticks(10);
  TEST_ASSERT_EQUAL_STRING("3", eval("THE:get(8)").c_str());
  ticks(599);
  TEST_ASSERT_EQUAL_STRING("3", eval("THE:get(8)").c_str());
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(8)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:execute(4, 2.0, 0)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(8)").c_str());
}

// HolidayModeValue set in holiday raises vector 9 (a recalculation); outside holiday nothing.
void test_thermostat_holiday_value_vector_9()
{
  load(std::string(kSrc) + kTheBound + "v9 = 0\nTHE:add_event(9, function() v9 = v9 + 1 end)\n");
  eval("THE:set(4, 10)");
  TEST_ASSERT_EQUAL_STRING("0", eval("v9").c_str());
  eval("THE:execute(5)");
  eval("THE:set(4, 12)");
  TEST_ASSERT_EQUAL_STRING("1", eval("v9").c_str());
  TEST_ASSERT_EQUAL_STRING("12.0", eval("tostring(THE:get(12))").c_str());
}

// Stop does not touch the output; the next poll applies 0 with OnOutOff.
void test_thermostat_poll_applies_stop()
{
  load(bound_at("20.0", "THE:execute(0)\n"));
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("1", eval("OUT").c_str());
  eval("THE:execute(1)");
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("1", eval("OUT").c_str());
  grenton::runtime::run_poll_ticks(g_vm.state());
  TEST_ASSERT_EQUAL_STRING("0", eval("OUT").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("off").c_str());
}

// An object Control is driven through its control function: a DOUT goes on without obj:set.
void test_thermostat_dout_control_function()
{
  load("DOU = OBJECT:new(4, 1, 0, \"DOU1\")\nSRC = OBJECT:new(18, \"SRC1\")\nSRC:set(3, 20.0)\n"
       "THE = OBJECT:new(18, \"THE1\")\nTHE:set(0, {SRC, 3})\nTHE:set(1, {DOU, 0})\nTHE:execute(0)\n");
  // The recalculation drives the DOUT when om.lua ends; the DOUT reports its new state on the next tick (P-6).
  TEST_ASSERT_EQUAL_STRING("0", eval("DOU:get(0)").c_str());
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("1", eval("DOU:get(0)").c_str());
}

// A 1-Wire source whose Status is not CONNECT does not update the output; back in CONNECT it does.
void test_thermostat_one_wire_status_filter()
{
  namespace vio = modules_objects::value_io;
  load("mm = OBJECT:new(2, 0x035f8451, 0xff, \"035f8451\")\nONE = OBJECT:new(23, mm, 0, \"ONE1\")\n"
       "function SETOUT(v) OUT = v end\nTHE = OBJECT:new(18, \"THE1\")\nTHE:set(0, {ONE, 0})\n"
       "THE:set(1, 'SETOUT(%v)')\n");
  vio::OneWireReport r;
  r.has_value = true;
  r.hundredths = 2000;
  vio::apply_one_wire_report(g_vm.state(), 0x035f8451u, r);
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:execute(0)").c_str());
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("1", eval("OUT").c_str());
  vio::OneWireReport lost;
  lost.lost = true;
  vio::apply_one_wire_report(g_vm.state(), 0x035f8451u, lost);
  TEST_ASSERT_EQUAL_STRING("0", eval("ONE:get(4)").c_str());
  // Cooling would switch the output off; the recalculation of the mode change is skipped while disconnected.
  eval("THE:set(7, 1)");
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("1", eval("OUT").c_str());
  vio::OneWireReport back;
  back.has_value = true;
  back.hundredths = 2000;
  vio::apply_one_wire_report(g_vm.state(), 0x035f8451u, back);
  eval("THE:set(7, 1)");
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("0", eval("OUT").c_str());
}

// A string source is polled: a changed value recalculates at once (save_update), an unchanged one does not.
void test_thermostat_string_source_poll()
{
  load("TEMP = 20.0\nfunction SETOUT(v) OUT = v end\nTHE = OBJECT:new(18, \"THE1\")\nTHE:set(0, 'TEMP')\n"
       "THE:set(1, 'SETOUT(%v)')\nTHE:execute(0)\n");
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("1", eval("OUT").c_str());
  eval("(function() OUT = 7 end)()");
  grenton::runtime::run_poll_ticks(g_vm.state());
  TEST_ASSERT_EQUAL_STRING("7", eval("OUT").c_str());
  eval("(function() TEMP = 25.0 end)()");
  grenton::runtime::run_poll_ticks(g_vm.state());
  TEST_ASSERT_EQUAL_STRING("0", eval("OUT").c_str());
}

// Fan features: a fan string binding is evaluated with "0"; FanMode, the delays and the speed deltas read back.
void test_thermostat_fan_features()
{
  load("function SETF1(v) F1 = v end\nTHE = OBJECT:new(18, \"THE1\")\nTHE:set(15, 'SETF1(%v)')\n");
  TEST_ASSERT_EQUAL_STRING("0", eval("F1").c_str());
  eval("THE:set(18, 2)");
  TEST_ASSERT_EQUAL_STRING("2.0", eval("tostring(THE:get(18))").c_str());
  eval("THE:set(19, 1.5)");
  TEST_ASSERT_EQUAL_STRING("1.5", eval("tostring(THE:get(19))").c_str());
  eval("THE:set(23, 5)");
  TEST_ASSERT_EQUAL_STRING("5.0", eval("tostring(THE:get(23))").c_str());
  eval("THE:set(24, 3)");
  TEST_ASSERT_EQUAL_STRING("3.0", eval("tostring(THE:get(23))").c_str());
  eval("THE:set(25, -1)");
  TEST_ASSERT_EQUAL_STRING("0.0", eval("tostring(THE:get(25))").c_str());
}

// Pool of 64: the 65th OBJECT:new(18) is nil.
void test_thermostat_pool_limit_64()
{
  std::string om;
  for (int i = 1; i <= 65; ++i)
  {
    om += "T" + std::to_string(i) + " = OBJECT:new(18, \"THE" + std::to_string(i) + "\")\n";
  }
  load(om);
  TEST_ASSERT_EQUAL_STRING("22.0", eval("tostring(T64:get(3))").c_str());
  TEST_ASSERT_EQUAL_STRING("true", eval("T65 == nil").c_str());
}

// MultiFanACThermostat (46): the class-18 tables and defaults (features 0..25), the shared pool of 64 (40
// thermostats + 24 MultiFan fill it, the 65th of either class is nil); a negative FanSpeedHysteresis is ignored.
void test_multi_fan_shares_thermostat()
{
  std::string om;
  for (int i = 1; i <= 40; ++i)
  {
    om += "T" + std::to_string(i) + " = OBJECT:new(18, \"THE" + std::to_string(i) + "\")\n";
  }
  for (int i = 1; i <= 25; ++i)
  {
    om += "M" + std::to_string(i) + " = OBJECT:new(46, \"MFA" + std::to_string(i) + "\")\n";
  }
  load(om);
  TEST_ASSERT_EQUAL_STRING("22.0", eval("tostring(M1:get(3))").c_str());
  TEST_ASSERT_EQUAL_STRING("2.0", eval("tostring(M1:get(23))").c_str());
  TEST_ASSERT_EQUAL_STRING("true", eval("M24 ~= nil and M25 == nil").c_str());
  eval("M1:set(25, 1.5)");
  eval("M1:set(25, -1)");
  TEST_ASSERT_EQUAL_STRING("1.5", eval("tostring(M1:get(25))").c_str());
}

// Memory on demand: no thermostat, no block; three thermostats three blocks plus the index; reload frees them.
void test_thermostat_memory_on_demand()
{
  load("X = 1\n");
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
  load("A = OBJECT:new(18, \"THE1\")\nB = OBJECT:new(18, \"THE2\")\nC = OBJECT:new(18, \"THE3\")\n");
  TEST_ASSERT_EQUAL_size_t(4, object_table::live_blocks());
  load("X = 1\n");
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
}

// Little-endian 32-bit value at `p`.
std::uint32_t le32(const std::uint8_t *p)
{
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

// Record of a:\SETTINGS.USR (type TERMOSTAT 0x12, id = pool index, 28 data bytes): the first Data stores NORMAL /
// HOLIDAY / flags with the MD5 of the om.lua values; runtime changes reach it through the stores; after a restart
// (records read back) the same om.lua gets them back on the first Data (no AUTO / Start from Data then).
void test_thermostat_record_restores_runtime_values()
{
  const std::string om = "THE = OBJECT:new(18, \"THE1\")\nTHE:set(3, 22.9)\nTHE:set(9, '" + production_data() + "')\n";
  load(om);
  TEST_ASSERT_EQUAL_STRING("2", eval("THE:get(8)").c_str());
  eval("THE:set(3, 24.0)");
  eval("THE:execute(8)");
  TEST_ASSERT_TRUE(clu_objects::object_settings::pending());
  TEST_ASSERT_TRUE(test_support::flush_settings());
  TEST_ASSERT_FALSE(clu_objects::object_settings::pending());
  // The hidden Scheduler's HARM record (1368) comes after the TERMOSTAT one (28): newest first.
  const std::vector<std::uint8_t> &file = test_support::settings_bytes();
  TEST_ASSERT_EQUAL_size_t(24 + 1368 + 24 + 28, file.size());
  const std::uint8_t *rec = file.data() + 24 + 1368;
  TEST_ASSERT_EQUAL_UINT8(0x12, rec[8]);
  TEST_ASSERT_EQUAL_UINT32(0, le32(rec + 16));
  TEST_ASSERT_EQUAL_UINT32(28, le32(rec + 20));
  TEST_ASSERT_EQUAL_UINT32(24000, le32(rec + 24 + 16));
  TEST_ASSERT_EQUAL_UINT32(7000, le32(rec + 24 + 20));
  TEST_ASSERT_EQUAL_UINT32(clu_objects::object_settings::crc32(rec + 24, 28), le32(rec + 12));
  TEST_ASSERT_TRUE(clu_objects::object_settings::RestoreResult::Ok == test_support::restore_settings());
  load(om);
  TEST_ASSERT_EQUAL_STRING("24.0", eval("tostring(THE:get(3))").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(8)").c_str());
}

// Record merge: a changed om.lua PointValue (new hash) wins; Data then sets AUTO again.
void test_thermostat_record_new_project_wins()
{
  load("THE = OBJECT:new(18, \"THE1\")\nTHE:set(3, 22.9)\nTHE:set(9, '" + production_data() + "')\n");
  eval("THE:set(3, 24.0)");
  TEST_ASSERT_TRUE(test_support::flush_settings());
  test_support::restore_settings();
  load("THE = OBJECT:new(18, \"THE1\")\nTHE:set(3, 21.5)\nTHE:set(9, '" + production_data() + "')\n");
  TEST_ASSERT_EQUAL_STRING("21.5", eval("tostring(THE:get(3))").c_str());
  TEST_ASSERT_EQUAL_STRING("2", eval("THE:get(8)").c_str());
}

// Changes not flushed before a restart are lost like at a CLU reset (NEW-12): the restart reads the old file.
void test_thermostat_unflushed_change_is_lost()
{
  const std::string om = "THE = OBJECT:new(18, \"THE1\")\nTHE:set(3, 22.9)\nTHE:set(9, '" + production_data() + "')\n";
  load(om);
  TEST_ASSERT_TRUE(test_support::flush_settings());
  eval("THE:set(3, 25.0)");
  test_support::restore_settings();
  load(om);
  TEST_ASSERT_EQUAL_STRING("22.9", eval("tostring(THE:get(3))").c_str());
}

// A record restored with ACTIVE: no Start from Data, and the first evaluation raises OnOutOff although the
// output stays 0 (off_event_on_init); later evaluations do not.
void test_thermostat_restore_active_off_event()
{
  const std::string om = bound_at("23.5", "THE:set(9, '" + production_data() + "')\n");
  load(om);
  TEST_ASSERT_EQUAL_STRING("1", eval("THE:get(6)").c_str());
  // Data's own Start does not store; the Start method does (store_only_when_was_updated), so ACTIVE is saved.
  eval("THE:execute(0)");
  TEST_ASSERT_TRUE(test_support::flush_settings());
  test_support::restore_settings();
  load(om);
  TEST_ASSERT_EQUAL_STRING("1", eval("THE:get(6)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("st").c_str());
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("1", eval("off").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("OUT").c_str());
  eval("SRC:set(3, 23.6)");
  ticks(1);
  TEST_ASSERT_EQUAL_STRING("1", eval("off").c_str());
}

// Hidden Scheduler with the Scheduler pool full: Data / Min / Max answer nil and the thermostat works (A-36).
void test_thermostat_hidden_scheduler_pool_full()
{
  std::string om;
  for (int i = 1; i <= 64; ++i)
  {
    om += "S" + std::to_string(i) + " = OBJECT:new(16, \"SCH" + std::to_string(i) + "\")\n";
  }
  om += "THE = OBJECT:new(18, \"THE1\")\n";
  load(om);
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:get(10)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("THE:set(9, '" + production_data() + "')").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("THE:get(8)").c_str());
  TEST_ASSERT_EQUAL_STRING("22.0", eval("tostring(THE:get(12))").c_str());
  TEST_ASSERT_TRUE(clu_objects::thermostat::scheduler_missing());
  load("THE = OBJECT:new(18, \"THE1\")\nTHE:get(10)\n");
  TEST_ASSERT_FALSE(clu_objects::thermostat::scheduler_missing());
}

// Recalculations run from the event queue right after the call that raised them (A-45 withdrawn): eight source
// changes in one call give the output of the last value at once, and an OnOutOn handler sees the output applied.
void test_thermostat_recalc_runs_right_after_the_call()
{
  load(bound_at("23.5", "THE:execute(0)\nseen = nil\nTHE:add_event(3, function() seen = OUT end)\n"));
  TEST_ASSERT_EQUAL_STRING("0", eval("OUT").c_str());
  eval("(function() for i = 1, 8 do SRC:set(3, 23 - i / 10) end end)()");
  TEST_ASSERT_EQUAL_STRING("0", eval("OUT").c_str());
  eval("SRC:set(3, 20.0)");
  TEST_ASSERT_EQUAL_STRING("1", eval("OUT").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("seen").c_str());
}

// Main Unity test runner for Thermostat.
int main()
{
  setenv("TZ", "UTC0", 1);
  tzset();
  if (!test_support::register_all_classes() || !g_vm.open(nullptr, nullptr))
  {
    return 1;
  }
  g_vm.set_runtime(nullptr, test_uptime, nullptr);
  clu_objects::object_settings::set_md5(&test_support::md5_parts);
  UNITY_BEGIN();
  RUN_TEST(test_thermostat_defaults);
  RUN_TEST(test_thermostat_fixed_point_values);
  RUN_TEST(test_thermostat_output_type_codes);
  RUN_TEST(test_thermostat_point_value_on_change);
  RUN_TEST(test_thermostat_start_conditions);
  RUN_TEST(test_thermostat_stop_and_state_set);
  RUN_TEST(test_thermostat_source_codes_and_fresk);
  RUN_TEST(test_thermostat_failed_string_keeps_binding);
  RUN_TEST(test_thermostat_control_string_switches_off_at_set);
  RUN_TEST(test_thermostat_recalculation_by_events);
  RUN_TEST(test_thermostat_wrong_temperature_ignored);
  RUN_TEST(test_thermostat_analog_ramp);
  RUN_TEST(test_thermostat_cooling_inverts);
  RUN_TEST(test_thermostat_data_production_sequence);
  RUN_TEST(test_thermostat_data_codes_without_bindings);
  RUN_TEST(test_thermostat_mode_set);
  RUN_TEST(test_thermostat_mode_methods);
  RUN_TEST(test_thermostat_heatup_timer_grid);
  RUN_TEST(test_thermostat_holiday_value_vector_9);
  RUN_TEST(test_thermostat_poll_applies_stop);
  RUN_TEST(test_thermostat_dout_control_function);
  RUN_TEST(test_thermostat_one_wire_status_filter);
  RUN_TEST(test_thermostat_string_source_poll);
  RUN_TEST(test_thermostat_fan_features);
  RUN_TEST(test_thermostat_pool_limit_64);
  RUN_TEST(test_multi_fan_shares_thermostat);
  RUN_TEST(test_thermostat_memory_on_demand);
  RUN_TEST(test_thermostat_record_restores_runtime_values);
  RUN_TEST(test_thermostat_record_new_project_wins);
  RUN_TEST(test_thermostat_restore_active_off_event);
  RUN_TEST(test_thermostat_hidden_scheduler_pool_full);
  RUN_TEST(test_thermostat_recalc_runs_right_after_the_call);
  RUN_TEST(test_thermostat_unflushed_change_is_lost);
  return UNITY_END();
}

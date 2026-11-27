// Tests of the CLU_GATE_MODBUS identity in the runtime: the registry in GATE mode (GATE CLU object and GATE Timer,
// no CLU or module classes), the GATE CLU object features and methods by their fv578 index (generated table), OnInit
// at event address 1, the GATE Timer v2 (no Pause, OnPause, Value) and the pure decisions of gate_model.h.
// Run: bash .claude/skills/openclu-coding/test.sh test_gate_clu

#include <unity.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "class_catalog.h"
#include "clu_registry.h"
#include "gate_modbus_objects.h"
#include "gate_tables.h"
#include "req_eval.h"
#include "../../support/main_lua.h"
#include "../../support/vm_fixture.h"

using grenton::runtime::Vm;

// Unity hooks: nothing to set up.
void setUp()
{
}

// Unity hooks: nothing to tear down.
void tearDown()
{
}

namespace
{

namespace gate = grenton::gen::clu_GATE_MODBUS_ft00000001_fv00000578_ht00000012_hv00000002;

std::int64_t s_epoch = 0;
// Test system time (0 = not synchronised).
std::int64_t test_epoch()
{
  return s_epoch;
}

std::uint32_t s_uptime = 0;
// Test uptime in seconds.
std::uint32_t test_uptime()
{
  return s_uptime;
}

std::int64_t s_stored_zone = -1;
// Host store of TimeZone writes (CLU feature store_time_config); always accepts.
bool store_time(const char *, std::int64_t zone)
{
  s_stored_zone = zone;
  return true;
}

// Opens `vm` and loads `om` (test_support::open_with of vm_fixture.h under this suite's name).
constexpr auto &load = test_support::open_with;

// Checks the readable answer of `expr` (test_support::expect_eval of vm_fixture.h under this suite's name).
constexpr auto &expect = test_support::expect_eval;

// Index of feature `name` in the generated fv578 table.
int feature(const char *name)
{
  for (std::size_t i = 0; i < gate::kFeaturesCount; ++i)
  {
    if (std::strcmp(gate::kFeatures[i].name, name) == 0)
    {
      return gate::kFeatures[i].index;
    }
  }
  return -1;
}

constexpr const char *kGateOm = "CLU = OBJECT:new(0, 0x0A4D0C64, \"GATE\")\n";

} // namespace

// ---- registry ---------------------------------------------------------------------------------------------------

// GATE mode registers only the GATE classes: class 0 is the GATE CLU object, class 6 the v2 Timer (3 features),
// class 203 the ModbusRTU object; no module object (2), DIN/DOUT (3/4), RemoteClu (1), Storage (44) or Calendar (31).
void test_registry_in_gate_mode_has_no_module_classes()
{
  const grenton::runtime::ClassPlugin *clu = grenton::runtime::find_class(0);
  TEST_ASSERT_NOT_NULL(clu);
  TEST_ASSERT_EQUAL_STRING("GATE", clu->name);
  TEST_ASSERT_EQUAL_UINT(gate::kFeaturesCount, clu->feature_count);
  const grenton::runtime::ClassPlugin *timer = grenton::runtime::find_class(6);
  TEST_ASSERT_NOT_NULL(timer);
  TEST_ASSERT_EQUAL_UINT(3, timer->feature_count);
  TEST_ASSERT_NULL(grenton::runtime::find_class(1));
  TEST_ASSERT_NULL(grenton::runtime::find_class(2));
  TEST_ASSERT_NULL(grenton::runtime::find_class(3));
  TEST_ASSERT_NULL(grenton::runtime::find_class(4));
  TEST_ASSERT_NULL(grenton::runtime::find_class(31));
  TEST_ASSERT_NULL(grenton::runtime::find_class(44));
  TEST_ASSERT_NOT_NULL(grenton::runtime::find_class(203));
  TEST_ASSERT_NOT_NULL(grenton::runtime::find_class(202));
  TEST_ASSERT_NOT_NULL(grenton::runtime::find_class(204));
  TEST_ASSERT_NOT_NULL(grenton::runtime::find_class(205));
  TEST_ASSERT_NOT_NULL(grenton::runtime::find_class(206));
  TEST_ASSERT_EQUAL_INT(7, grenton::runtime::class_count());
  TEST_ASSERT_EQUAL_INT(0, grenton::runtime::module_count());
}

// A second registration call with the same list adds nothing (each extra once).
void test_registry_second_call_is_harmless()
{
  TEST_ASSERT_TRUE(clu_registry::register_all(clu_registry::Identity::GateModbus, gate_objects::kRegistrations,
                                              gate_objects::kRegistrationCount));
  TEST_ASSERT_EQUAL_INT(7, grenton::runtime::class_count());
}

// A direct second registration of the GATE CLU object or the GATE Timer is refused by the catalogue (class taken)
// and leaves the class count unchanged.
void test_direct_second_registration_is_refused()
{
  TEST_ASSERT_FALSE(gate_objects::register_clu());
  TEST_ASSERT_FALSE(gate_objects::register_timer());
  TEST_ASSERT_EQUAL_INT(7, grenton::runtime::class_count());
}

// ---- GATE CLU object ------------------------------------------------------------------------------------------

// The fv578 indices differ from CLU_ZWAVE_2: PrimaryDNS 2, TimeZone 14, TelnetLogLevel 23, ResetReason 26.
void test_generated_indices_of_fv578()
{
  TEST_ASSERT_EQUAL_INT(19, static_cast<int>(gate::kFeaturesCount));
  TEST_ASSERT_EQUAL_INT(6, static_cast<int>(gate::kMethodsCount));
  TEST_ASSERT_EQUAL_INT(1, static_cast<int>(gate::kEventsCount));
  TEST_ASSERT_EQUAL_INT(2, feature("PrimaryDNS"));
  TEST_ASSERT_EQUAL_INT(14, feature("TimeZone"));
  TEST_ASSERT_EQUAL_INT(23, feature("TelnetLogLevel"));
  TEST_ASSERT_EQUAL_INT(26, feature("ResetReason"));
  TEST_ASSERT_EQUAL_INT(27, feature("ModbusMasterFrameSpace"));
  TEST_ASSERT_EQUAL_INT(-1, feature("Log"));
  TEST_ASSERT_EQUAL_INT(-1, feature("BusVoltage"));
  TEST_ASSERT_EQUAL_INT(1, gate::kEvents[0].address);
  TEST_ASSERT_EQUAL_STRING("CLU_GATE_MODBUS", gate::kTypeName);
}

// Defaults: ClientReportInterval 1000, DNS 8.8.8.8 / 8.8.4.4, NTPTimeout 5000, UseNTP true, cloud off (A-64),
// TelnetBusLogLevel / OverloadDetection / frame space 0, firmware 1.4.1-2334 without a host text.
void test_gate_feature_defaults()
{
  Vm vm;
  load(vm, kGateOm);
  expect(vm, "CLU:get(1)", "1000");
  expect(vm, "CLU:get(2)", "8.8.8.8");
  expect(vm, "CLU:get(3)", "8.8.4.4");
  expect(vm, "CLU:get(17)", "1.4.1-2334");
  expect(vm, "CLU:get(18)", "false");
  expect(vm, "CLU:get(19)", "false");
  expect(vm, "CLU:get(20)", "5000");
  expect(vm, "CLU:get(21)", "true");
  expect(vm, "CLU:get(24)", "0");
  expect(vm, "CLU:get(25)", "false");
  expect(vm, "CLU:get(27)", "0");
}

// ClientReportInterval takes 1000-10000 ms; below or above changes nothing; the setter returns nil.
void test_report_interval_range()
{
  Vm vm;
  load(vm, kGateOm);
  expect(vm, "CLU:set(1, 999)", "nil");
  expect(vm, "CLU:get(1)", "1000");
  expect(vm, "CLU:set(1, 10000)", "nil");
  expect(vm, "CLU:get(1)", "10000");
  expect(vm, "CLU:set(1, 10001)", "nil");
  expect(vm, "CLU:get(1)", "10000");
  expect(vm, "CLU:set(1, 1000)", "nil");
  expect(vm, "CLU:get(1)", "1000");
}

// TimeZone 0-22 goes to the host store; 23 (a CLU-only zone) changes nothing.
void test_time_zone_range_of_gate_list()
{
  Vm vm;
  vm.set_time_config(&store_time);
  load(vm, kGateOm);
  s_stored_zone = -1;
  expect(vm, "CLU:set(14, 23)", "nil");
  TEST_ASSERT_EQUAL_INT(-1, static_cast<int>(s_stored_zone));
  expect(vm, "CLU:set(14, 22)", "nil");
  TEST_ASSERT_EQUAL_INT(22, static_cast<int>(s_stored_zone));
}

// TelnetBusLogLevel 0-4 and ModbusMasterFrameSpace 0-50 are stored; values above change nothing.
void test_bus_level_and_frame_space_ranges()
{
  Vm vm;
  load(vm, kGateOm);
  expect(vm, "CLU:set(24, 4)", "nil");
  expect(vm, "CLU:get(24)", "4");
  expect(vm, "CLU:set(24, 5)", "nil");
  expect(vm, "CLU:get(24)", "4");
  expect(vm, "CLU:set(27, 50)", "nil");
  expect(vm, "CLU:get(27)", "50");
  expect(vm, "CLU:set(27, 51)", "nil");
  expect(vm, "CLU:get(27)", "50");
}

// UseCloud is accepted and stays off (A-64); OverloadDetection is stored only.
void test_cloud_and_overload()
{
  Vm vm;
  load(vm, kGateOm);
  expect(vm, "CLU:set(18, true)", "nil");
  expect(vm, "CLU:get(18)", "false");
  expect(vm, "CLU:set(25, true)", "nil");
  expect(vm, "CLU:get(25)", "true");
}

// The clock: with UseNTP on and a valid system time UnixTime is the system time; with UseNTP off it is 1970 +
// uptime until SetDateTime.
void test_clock_follows_use_ntp()
{
  s_epoch = 1760000000;
  s_uptime = 7;
  Vm vm;
  vm.set_runtime(nullptr, &test_uptime, &test_epoch);
  load(vm, kGateOm);
  expect(vm, "CLU:get(15)", "1760000000");
  expect(vm, "CLU:get(0)", "7");
  expect(vm, "CLU:set(21, false)", "nil");
  expect(vm, "CLU:get(21)", "false");
  expect(vm, "CLU:get(15)", "7");
  expect(vm, "CLU:execute(2, 1760000000)", "nil");
  expect(vm, "CLU:get(15) > 1000", "true");
  s_epoch = 0;
}

// ResetReason reads the value of the start cause the host set before the load.
void test_reset_reason_from_start_cause()
{
  gate_objects::set_start_cause(gate_objects::StartCause::ConfigReload);
  Vm vm;
  load(vm, kGateOm);
  expect(vm, "CLU:get(26)", "2");
  gate_objects::set_start_cause(gate_objects::StartCause::PowerOn);
}

// OnInit of the GATE is event address 1 (fv578); a handler on address 0 does not run.
void test_on_init_is_event_one()
{
  Vm vm;
  load(vm, "CLU = OBJECT:new(0, 1, \"GATE\")\none = 0\nzero = 0\n"
           "CLU:add_event(1, function() one = one + 1 end)\nCLU:add_event(0, function() zero = zero + 1 end)\n");
  test_support::run_on_init(vm);
  expect(vm, "one", "1");
  expect(vm, "zero", "0");
}

// Date and Time read the synchronised clock as text in the zone of the process (UTC here); LocalTime equals
// UnixTime in UTC.
void test_date_and_time_text_of_synced_clock()
{
  setenv("TZ", "UTC0", 1);
  tzset();
  s_epoch = 1760000000;
  s_uptime = 7;
  Vm vm;
  vm.set_runtime(nullptr, &test_uptime, &test_epoch);
  load(vm, kGateOm);
  TEST_ASSERT_EQUAL_INT(5, feature("Date"));
  TEST_ASSERT_EQUAL_INT(6, feature("Time"));
  TEST_ASSERT_EQUAL_INT(13, feature("LocalTime"));
  expect(vm, "CLU:get(5)", "2025-10-09");
  expect(vm, "CLU:get(6)", "08:53:20");
  expect(vm, "CLU:get(13)", "1760000000");
  s_epoch = 0;
}

// Date and Time of an unsynchronised clock (UseNTP on, no system time): 1970 + uptime.
void test_date_and_time_text_of_unsynced_clock()
{
  setenv("TZ", "UTC0", 1);
  tzset();
  s_epoch = 0;
  s_uptime = 3661;
  Vm vm;
  vm.set_runtime(nullptr, &test_uptime, &test_epoch);
  load(vm, kGateOm);
  expect(vm, "CLU:get(5)", "1970-01-01");
  expect(vm, "CLU:get(6)", "01:01:01");
  expect(vm, "CLU:get(15)", "3661");
  s_uptime = 0;
}

// Without any host clock Uptime reads 0 and the clock features fall back to their empty host cells.
void test_clock_features_without_host_clock()
{
  Vm vm;
  load(vm, kGateOm);
  expect(vm, "CLU:get(0)", "0");
  expect(vm, "CLU:get(5)", "");
  expect(vm, "CLU:get(6)", "");
  expect(vm, "CLU:get(13)", "0");
  expect(vm, "CLU:get(15)", "0");
}

// A firmware text given by the host wins over the default; an empty one gives the default 1.4.1-2334.
void test_firmware_text_from_host()
{
  Vm given;
  given.set_runtime("9.8.7-1", nullptr, nullptr);
  load(given, kGateOm);
  expect(given, "CLU:get(17)", "9.8.7-1");
  Vm empty;
  empty.set_runtime("", nullptr, nullptr);
  load(empty, kGateOm);
  expect(empty, "CLU:get(17)", "1.4.1-2334");
}

// TimeZone reads the zone of the host time values.
void test_time_zone_reads_host_value()
{
  Vm vm;
  vm.set_time_values(nullptr, 5);
  load(vm, kGateOm);
  expect(vm, "CLU:get(14)", "5");
}

// TimeZone below the list (-1) changes nothing; 0 is stored.
void test_time_zone_lower_bound()
{
  Vm vm;
  vm.set_time_config(&store_time);
  load(vm, kGateOm);
  s_stored_zone = -1;
  expect(vm, "CLU:set(14, -1)", "nil");
  TEST_ASSERT_EQUAL_INT(-1, static_cast<int>(s_stored_zone));
  expect(vm, "CLU:set(14, 0)", "nil");
  TEST_ASSERT_EQUAL_INT(0, static_cast<int>(s_stored_zone));
}

// TelnetLogLevel takes 0-4; -1 and 5 change nothing.
void test_telnet_level_range()
{
  Vm vm;
  load(vm, kGateOm);
  expect(vm, "CLU:set(23, 4)", "nil");
  expect(vm, "CLU:get(23)", "4");
  expect(vm, "CLU:set(23, 5)", "nil");
  expect(vm, "CLU:get(23)", "4");
  expect(vm, "CLU:set(23, -1)", "nil");
  expect(vm, "CLU:get(23)", "4");
  expect(vm, "CLU:set(23, 0)", "nil");
  expect(vm, "CLU:get(23)", "0");
}

// TelnetBusLogLevel and ModbusMasterFrameSpace below 0 change nothing; 0 is stored.
void test_bus_level_and_frame_space_lower_bounds()
{
  Vm vm;
  load(vm, kGateOm);
  expect(vm, "CLU:set(24, 3)", "nil");
  expect(vm, "CLU:set(24, -1)", "nil");
  expect(vm, "CLU:get(24)", "3");
  expect(vm, "CLU:set(24, 0)", "nil");
  expect(vm, "CLU:get(24)", "0");
  expect(vm, "CLU:set(27, 10)", "nil");
  expect(vm, "CLU:set(27, -1)", "nil");
  expect(vm, "CLU:get(27)", "10");
  expect(vm, "CLU:set(27, 0)", "nil");
  expect(vm, "CLU:get(27)", "0");
}

// UseNTP and UseCloud also take numbers: 0 is false, any other number true.
void test_use_ntp_from_number()
{
  Vm vm;
  load(vm, kGateOm);
  expect(vm, "CLU:set(21, 0)", "nil");
  expect(vm, "CLU:get(21)", "false");
  expect(vm, "CLU:set(21, 2)", "nil");
  expect(vm, "CLU:get(21)", "true");
  expect(vm, "CLU:set(18, 1)", "nil");
  expect(vm, "CLU:get(18)", "false");
}

// An execute number other than SetDateTime returns nil and leaves the clock unsynchronised.
void test_execute_other_method_does_nothing()
{
  s_epoch = 0;
  s_uptime = 9;
  Vm vm;
  vm.set_runtime(nullptr, &test_uptime, &test_epoch);
  load(vm, kGateOm);
  expect(vm, "CLU:execute(3, 1760000000)", "nil");
  expect(vm, "CLU:get(15)", "9");
  s_uptime = 0;
}

// A script without a GATE CLU object runs its ticks without a report poll (a Timer still counts).
void test_tick_without_gate_object()
{
  Vm vm;
  load(vm, "TIM = OBJECT:new(6, \"TIM\")\nhits = 0\nTIM:add_event(0, function() hits = hits + 1 end)\n"
           "TIM:set(0, 100)\n");
  test_support::run_on_init(vm);
  expect(vm, "TIM:execute(0)", "nil");
  vm.advance(300);
  expect(vm, "hits", "1");
}

// Only an uptime clock: the clock is 1970 + uptime; only a system time: the clock is that time.
void test_clock_with_one_host_source()
{
  s_epoch = 1760000000;
  s_uptime = 42;
  Vm uptime_only;
  uptime_only.set_runtime(nullptr, &test_uptime, nullptr);
  load(uptime_only, kGateOm);
  expect(uptime_only, "CLU:get(15)", "42");
  Vm epoch_only;
  epoch_only.set_runtime(nullptr, nullptr, &test_epoch);
  load(epoch_only, kGateOm);
  expect(epoch_only, "CLU:get(15)", "1760000000");
  expect(epoch_only, "CLU:get(0)", "0");
  s_epoch = 0;
  s_uptime = 0;
}

// ---- GATE Timer v2 --------------------------------------------------------------------------------------------

// Start, countdown, OnTimer in count-down mode with State back to 0; Value (3) is not a feature.
void test_gate_timer_counts_down_and_fires()
{
  Vm vm;
  load(vm, "TIM = OBJECT:new(6, \"TIM\")\nhits = 0\nstarted = 0\n"
           "TIM:add_event(0, function() hits = hits + 1 end)\nTIM:add_event(1, function() started = started + 1 end)\n"
           "TIM:set(0, 200)\nTIM:set(1, 0)\n");
  test_support::run_on_init(vm);
  expect(vm, "TIM:execute(0)", "nil");
  expect(vm, "started", "1");
  expect(vm, "TIM:get(2)", "1");
  vm.advance(200);
  expect(vm, "hits", "0");
  vm.advance(300);
  expect(vm, "hits", "1");
  expect(vm, "TIM:get(2)", "0");
  expect(vm, "TIM:get(3)", "nil");
}

// Interval mode repeats until Stop; OnStop fires; Pause (execute 2) does nothing and State never becomes 2.
void test_gate_timer_interval_stop_and_no_pause()
{
  Vm vm;
  load(vm, "TIM = OBJECT:new(6, \"TIM\")\nhits = 0\nstopped = 0\n"
           "TIM:add_event(0, function() hits = hits + 1 end)\nTIM:add_event(2, function() stopped = stopped + 1 end)\n"
           "TIM:set(0, 100)\nTIM:set(1, 1)\n");
  test_support::run_on_init(vm);
  expect(vm, "TIM:execute(0)", "nil");
  expect(vm, "TIM:execute(2)", "nil");
  expect(vm, "TIM:get(2)", "1");
  vm.advance(200);
  vm.advance(300);
  expect(vm, "hits", "2");
  expect(vm, "TIM:execute(1)", "nil");
  expect(vm, "stopped", "1");
  expect(vm, "TIM:get(2)", "0");
  vm.advance(400);
  expect(vm, "hits", "2");
}

// Stop of a Timer never started (no time-left block yet) keeps State 0.
void test_gate_timer_stop_before_start()
{
  Vm vm;
  load(vm, "TIM = OBJECT:new(6, \"TIM\")\nTIM:set(0, 100)\n");
  test_support::run_on_init(vm);
  expect(vm, "TIM:execute(1)", "nil");
  expect(vm, "TIM:get(2)", "0");
  vm.advance(200);
  expect(vm, "TIM:get(2)", "0");
}

// ---- pure model -------------------------------------------------------------------------------------------------

// start_cause(): a later start is a reload whatever the reset; the first start is an exception after a crash reset,
// else a power-on.
void test_start_cause()
{
  using gate_objects::StartCause;
  TEST_ASSERT_TRUE(gate_objects::start_cause(false, false) == StartCause::ConfigReload);
  TEST_ASSERT_TRUE(gate_objects::start_cause(false, true) == StartCause::ConfigReload);
  TEST_ASSERT_TRUE(gate_objects::start_cause(true, false) == StartCause::PowerOn);
  TEST_ASSERT_TRUE(gate_objects::start_cause(true, true) == StartCause::Exception);
}

// ResetReason numbers 0 / 2 / 3; the XML lists no 1.
void test_reset_reason_values()
{
  TEST_ASSERT_EQUAL_UINT8(0, gate_objects::reset_reason_value(gate_objects::StartCause::PowerOn));
  TEST_ASSERT_EQUAL_UINT8(2, gate_objects::reset_reason_value(gate_objects::StartCause::ConfigReload));
  TEST_ASSERT_EQUAL_UINT8(3, gate_objects::reset_reason_value(gate_objects::StartCause::Exception));
}

// Boundaries of the setter ranges.
void test_model_ranges()
{
  TEST_ASSERT_FALSE(gate_objects::report_interval_accepts(999.9));
  TEST_ASSERT_TRUE(gate_objects::report_interval_accepts(1000));
  TEST_ASSERT_TRUE(gate_objects::report_interval_accepts(10000));
  TEST_ASSERT_FALSE(gate_objects::report_interval_accepts(10000.5));
  TEST_ASSERT_FALSE(gate_objects::time_zone_accepts(-1));
  TEST_ASSERT_TRUE(gate_objects::time_zone_accepts(22));
  TEST_ASSERT_FALSE(gate_objects::time_zone_accepts(23));
  TEST_ASSERT_TRUE(gate_objects::log_level_accepts(4));
  TEST_ASSERT_FALSE(gate_objects::log_level_accepts(5));
  TEST_ASSERT_TRUE(gate_objects::frame_space_accepts(50));
  TEST_ASSERT_FALSE(gate_objects::frame_space_accepts(51));
}

// Lower boundaries of the log level and frame space ranges: -1 refused, 0 taken.
void test_model_lower_bounds()
{
  TEST_ASSERT_FALSE(gate_objects::log_level_accepts(-1));
  TEST_ASSERT_TRUE(gate_objects::log_level_accepts(0));
  TEST_ASSERT_FALSE(gate_objects::frame_space_accepts(-1));
  TEST_ASSERT_TRUE(gate_objects::frame_space_accepts(0));
  TEST_ASSERT_TRUE(gate_objects::time_zone_accepts(0));
}

// Registers the GATE identity, then runs the suite.
int main()
{
  if (!clu_registry::register_all(clu_registry::Identity::GateModbus, gate_objects::kRegistrations,
                                  gate_objects::kRegistrationCount))
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_registry_in_gate_mode_has_no_module_classes);
  RUN_TEST(test_registry_second_call_is_harmless);
  RUN_TEST(test_direct_second_registration_is_refused);
  RUN_TEST(test_generated_indices_of_fv578);
  RUN_TEST(test_gate_feature_defaults);
  RUN_TEST(test_report_interval_range);
  RUN_TEST(test_time_zone_range_of_gate_list);
  RUN_TEST(test_bus_level_and_frame_space_ranges);
  RUN_TEST(test_cloud_and_overload);
  RUN_TEST(test_clock_follows_use_ntp);
  RUN_TEST(test_reset_reason_from_start_cause);
  RUN_TEST(test_on_init_is_event_one);
  RUN_TEST(test_gate_timer_counts_down_and_fires);
  RUN_TEST(test_gate_timer_interval_stop_and_no_pause);
  RUN_TEST(test_reset_reason_values);
  RUN_TEST(test_start_cause);
  RUN_TEST(test_model_ranges);
  RUN_TEST(test_date_and_time_text_of_synced_clock);
  RUN_TEST(test_date_and_time_text_of_unsynced_clock);
  RUN_TEST(test_clock_features_without_host_clock);
  RUN_TEST(test_firmware_text_from_host);
  RUN_TEST(test_time_zone_reads_host_value);
  RUN_TEST(test_time_zone_lower_bound);
  RUN_TEST(test_telnet_level_range);
  RUN_TEST(test_bus_level_and_frame_space_lower_bounds);
  RUN_TEST(test_use_ntp_from_number);
  RUN_TEST(test_execute_other_method_does_nothing);
  RUN_TEST(test_tick_without_gate_object);
  RUN_TEST(test_gate_timer_stop_before_start);
  RUN_TEST(test_model_lower_bounds);
  RUN_TEST(test_clock_with_one_host_source);
  return UNITY_END();
}

// Tests of the CLU object (class 0) as CLU 5.15.24: the pure model (clu_model.h: bus voltage AnalogIn, State
// bits, on_timer countdowns, hidden setters), the features and events through the Lua VM (features 2, 5-16,
// 22, 24 with the QoS peers of RemoteClu objects, 27-35, OnTimeChange, OnBusVoltage*, the poll tick, the emulated
// CLU clock, getMeasurementKey), the timer catch-up of Vm::advance and the req_get_measurementkey frame.
// Run: bash .claude/skills/openclu-coding/test.sh test_clu_object

#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "class_catalog.h"
#include "clu/clu.h"
#include "clu_model.h"
#include "grenton_frames.h"
#include "clu_registry.h"
#include "../../support/registry.h"
#include "remote/remote.h"
#include "req_eval.h"
#include "../../support/main_lua.h"
#include "../../support/om_clu_refresh.h"
#include "udp_dispatch.h"

using namespace clu_objects::clu;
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

// Loads `om` into `vm` (opened here); fails the test when the load fails.
void load(Vm &vm, const char *om)
{
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
}

// Evaluates `expr` in `vm` and checks the readable answer `expected`.
void expect(Vm &vm, const char *expr, const char *expected)
{
  char out[128] = {};
  const grenton::runtime::ReqReply reply = vm.eval(expr, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind),
                                expr);
  TEST_ASSERT_EQUAL_STRING_MESSAGE(expected, out, expr);
}

// Runs `steps` timer steps of 100 ms on `vm` (the first advance after a load only arms the clock).
void run_steps(Vm &vm, std::uint32_t &clock, int steps)
{
  for (int i = 0; i < steps; ++i)
  {
    clock += 100;
    vm.advance(clock);
  }
}

constexpr const char *kCluOm = "CLU = OBJECT:new(0, 1, \"CLU\")\n";

int s_feeds = 0;
// Counting watchdog feed for advance().
void count_feed()
{
  s_feeds += 1;
}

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

std::uint32_t s_host_ms = 0;
// Test millisecond clock of the Vm (set_host).
std::uint32_t test_host_ms()
{
  return s_host_ms;
}

// Exact double comparison (Unity is built without double support); the values are exact binary fractions.
void expect_double(double expected, double actual)
{
  TEST_ASSERT_TRUE(actual == expected);
}

// Parses `text` as a plain frame.
std::optional<grenton::proto::SessionRequest> parse_key_frame(const char *text)
{
  return grenton::proto::parse_session_field3(std::string_view(text, std::strlen(text)));
}


// The Lua engine as the adapter of the shared OM auto-refresh vectors (om_clu_refresh.h): the CLU object of the
// test project name, its clock (uptime and the 100 ms timer grid move together), and the client poll in batches of 4
// after every 100 ms pass like the firmware loop (send step after the engine step), its reports kept until poll().
struct LuaRefreshRig
{
  Vm &vm;
  std::uint32_t clock = 0;
  std::vector<std::string> sent;

  // Name of the CLU object of the rig's om.lua.
  const char *clu() const { return "CLU100000002"; }

  // The readable answer of `text`, or "<none>" when it is no value.
  std::string ask(const std::string &text)
  {
    char out[1024] = {};
    const grenton::runtime::ReqReply reply = vm.eval(text, out, sizeof out, nullptr, 0);
    return reply.kind == grenton::runtime::ReqKind::Value ? std::string(out) : std::string("<none>");
  }

  // Advances the panel uptime and the Vm timer grid by `ms` in 100 ms passes, each followed by the client poll.
  void run_ms(std::uint32_t ms)
  {
    for (std::uint32_t t = 0; t < ms; t += 100)
    {
      clock += 100;
      s_uptime = clock / 1000;
      vm.advance(clock);
      // Batches of 4 like the firmware send step, until a batch is not full.
      Vm::ClientReport out[4];
      int n = 4;
      while (n == 4)
      {
        n = vm.poll_clients(out, 4);
        for (int i = 0; i < n; ++i)
        {
          sent.emplace_back(out[i].text, out[i].len);
        }
      }
    }
  }

  // The reports of the passes since the last call.
  std::vector<std::string> poll()
  {
    std::vector<std::string> texts;
    texts.swap(sent);
    return texts;
  }
};

// A loaded Vm with the test project's CLU object, the clock synced (2025-10-09), its timer grid started at 0.
void load_refresh_vm(Vm &vm)
{
  s_epoch = 1760000000;
  s_uptime = 0;
  vm.set_runtime(nullptr, &test_uptime, &test_epoch);
  load(vm, "CLU100000002 = OBJECT:new(0, 0xA4D0B2E, \"CLU100000002\")\n");
  vm.advance(0);
}

} // namespace

// Z-746: OM's auto-refresh of the CLU embedded features on the Lua engine (shared vector om_clu_refresh.h).
void test_om_clu_auto_refresh_reports()
{
  Vm vm;
  load_refresh_vm(vm);
  LuaRefreshRig rig{vm, 0, {}};
  test_support::check_om_auto_refresh(rig);
}

// Z-746: more changed clients than one send batch all get their report on the same tick (Lua engine).
void test_om_clu_reports_beyond_one_batch()
{
  Vm vm;
  load_refresh_vm(vm);
  LuaRefreshRig rig{vm, 0, {}};
  test_support::check_reports_beyond_one_batch(rig);
}

// Z-746: a poll without an output (no buffer, no room) hands out nothing and keeps the pass with its due tick for
// the next poll with room, which gets the changed report.
void test_poll_without_output_keeps_the_pass()
{
  Vm vm;
  load_refresh_vm(vm);
  LuaRefreshRig rig{vm, 0, {}};
  TEST_ASSERT_EQUAL_size_t(test_support::om_clu_feature_count(),
                           test_support::om_report_values(rig.ask(test_support::om_clu_register(rig.clu())),
                                                          test_support::kOmClientId)
                               .size());
  for (int step = 0; step < 20; ++step)
  {
    rig.clock += 100;
    s_uptime = rig.clock / 1000;
    vm.advance(rig.clock);
  }
  Vm::ClientReport out[4];
  TEST_ASSERT_EQUAL_INT(0, vm.poll_clients(nullptr, 4));
  TEST_ASSERT_EQUAL_INT(0, vm.poll_clients(out, 0));
  TEST_ASSERT_EQUAL_INT(1, vm.poll_clients(out, 4));
  TEST_ASSERT_EQUAL_INT(0, vm.poll_clients(out, 4));
}

// Z-746: the client of OM's CLU list ends after its life without the 55 s re-registration (Lua engine).
void test_om_clu_client_life()
{
  Vm vm;
  load_refresh_vm(vm);
  LuaRefreshRig rig{vm, 0, {}};
  test_support::check_om_client_life(rig);
}

// ---- model: bus voltage ----------------------------------------------------------------------------

// lLocalCluClass_Init: 0.5 / 23 / 25, current and previous 0; the flags are not touched.
void test_construct_bus_sets_clu_defaults_and_keeps_flags()
{
  BusVoltage bus;
  bus.first_read = true;
  bus.out_of_range = true;
  bus.cur_value = 24;
  construct_bus(bus);
  expect_double(0.5, bus.sensitivity);
  expect_double(23.0, bus.min);
  expect_double(25.0, bus.max);
  expect_double(1.0, bus.scale);
  expect_double(0.0, bus.cur_value);
  expect_double(0.0, bus.prev_value);
  TEST_ASSERT_TRUE(bus.first_read);
  TEST_ASSERT_TRUE(bus.out_of_range);
}

// The very first reading since boot raises nothing and stores the value.
void test_first_reading_raises_nothing()
{
  BusVoltage bus;
  construct_bus(bus);
  const BusEvents ev = measure_bus(bus, kBusVoltage);
  TEST_ASSERT_FALSE(ev.change || ev.rise || ev.lower || ev.out_of_range || ev.in_range);
  TEST_ASSERT_TRUE(bus.first_read);
  expect_double(24.0, bus.cur_value);
}

// After an Init (cur 0) the next 24.0 V reading is a change and a rise, inside 23..25; the same value again
// raises nothing.
void test_reading_after_init_is_change_and_rise_once()
{
  BusVoltage bus;
  bus.first_read = true;
  construct_bus(bus);
  BusEvents ev = measure_bus(bus, kBusVoltage);
  TEST_ASSERT_TRUE(ev.change);
  TEST_ASSERT_TRUE(ev.rise);
  TEST_ASSERT_FALSE(ev.lower);
  TEST_ASSERT_FALSE(ev.out_of_range);
  TEST_ASSERT_FALSE(ev.in_range);
  ev = measure_bus(bus, kBusVoltage);
  TEST_ASSERT_FALSE(ev.change || ev.rise || ev.out_of_range);
}

// A difference equal to the sensitivity is no change (strict >), but the value is stored; a lower value
// beyond it is a change and a lower.
void test_sensitivity_boundary_and_lower()
{
  BusVoltage bus;
  bus.first_read = true;
  construct_bus(bus);
  measure_bus(bus, 24.0);
  BusEvents ev = measure_bus(bus, 24.5);
  TEST_ASSERT_FALSE(ev.change);
  expect_double(24.5, bus.cur_value);
  ev = measure_bus(bus, 23.9);
  TEST_ASSERT_TRUE(ev.change);
  TEST_ASSERT_TRUE(ev.lower);
  TEST_ASSERT_FALSE(ev.rise);
}

// Out of range only after a change; back inside after being out raises InRange once.
void test_range_events_follow_a_change_only()
{
  BusVoltage bus;
  bus.first_read = true;
  construct_bus(bus);
  set_bus_max(bus, 23.5);
  BusEvents ev = measure_bus(bus, 24.0);
  TEST_ASSERT_TRUE(ev.out_of_range);
  ev = measure_bus(bus, 24.0);
  TEST_ASSERT_FALSE(ev.out_of_range);
  set_bus_max(bus, 25.0);
  ev = measure_bus(bus, 23.2);
  TEST_ASSERT_TRUE(ev.change);
  TEST_ASSERT_TRUE(ev.in_range);
  ev = measure_bus(bus, 24.0);
  TEST_ASSERT_FALSE(ev.in_range);
}

// SetMax ignores max <= min, SetMin ignores min >= max, SetSensitivity takes anything.
void test_bus_setters_like_analog_in()
{
  BusVoltage bus;
  construct_bus(bus);
  set_bus_max(bus, 23.0);
  expect_double(25.0, bus.max);
  set_bus_min(bus, 25.0);
  expect_double(23.0, bus.min);
  set_bus_min(bus, 24.9);
  expect_double(24.9, bus.min);
  set_bus_max(bus, 24.95);
  expect_double(24.95, bus.max);
  set_bus_sensitivity(bus, -3);
  expect_double(-3, bus.sensitivity);
}

// ---- model: State, countdowns, setters ---------------------------------------------------------------

// Highest bit wins: 6 > 4 > 3 > 2 > 1.
void test_state_highest_bit_wins()
{
  TEST_ASSERT_EQUAL_INT(1, state_value({}));
  TEST_ASSERT_EQUAL_INT(2, state_value({.telnet_debug = true}));
  TEST_ASSERT_EQUAL_INT(3, state_value({.telnet_debug = true, .emergency = true}));
  TEST_ASSERT_EQUAL_INT(4, state_value({.telnet_debug = true, .emergency = true, .panic = true}));
  TEST_ASSERT_EQUAL_INT(6, state_value({.telnet_debug = true, .emergency = true, .panic = true,
                                        .module_missing = true}));
  TEST_ASSERT_EQUAL_INT(6, state_value({.module_missing = true}));
}

// NTP: the request runs on the 601st tick after Init, then every 864001 ticks.
void test_ntp_countdown_first_after_600_ticks()
{
  std::uint32_t counter = kNtpFirstTicks;
  int fired_at = 0;
  for (int tick = 1; tick <= 700 && fired_at == 0; ++tick)
  {
    if (countdown_step(counter, kNtpPeriodTicks))
    {
      fired_at = tick;
    }
  }
  TEST_ASSERT_EQUAL_INT(601, fired_at);
  TEST_ASSERT_EQUAL_UINT32(864000u, counter);
}

// OnTimeChange check every 11 ticks (counter reset to 10).
void test_time_check_every_11_ticks()
{
  std::uint32_t counter = kTimeChangeTicks;
  int fires[3] = {};
  int n = 0;
  for (int tick = 1; tick <= 33; ++tick)
  {
    if (countdown_step(counter, kTimeChangeTicks))
    {
      fires[n++] = tick;
    }
  }
  TEST_ASSERT_EQUAL_INT(3, n);
  TEST_ASSERT_EQUAL_INT(11, fires[0]);
  TEST_ASSERT_EQUAL_INT(22, fires[1]);
  TEST_ASSERT_EQUAL_INT(33, fires[2]);
}

// Default poll: first tick, then every 10th; an interval of 250 ms polls every 3rd tick.
void test_poll_step_default_and_odd_interval()
{
  PollTimer poll;
  init_poll(poll);
  TEST_ASSERT_TRUE(poll_step(poll));
  int count = 0;
  for (int i = 0; i < 9; ++i)
  {
    count += poll_step(poll) ? 1 : 0;
  }
  TEST_ASSERT_EQUAL_INT(0, count);
  TEST_ASSERT_TRUE(poll_step(poll));
  TEST_ASSERT_TRUE(set_poll_interval(poll, 250));
  TEST_ASSERT_FALSE(poll_step(poll));
  TEST_ASSERT_FALSE(poll_step(poll));
  TEST_ASSERT_TRUE(poll_step(poll));
  TEST_ASSERT_EQUAL_UINT32(250u, poll.countdown_ms);
}

// ClientsPollInterval: 199 refused, 200 taken (interval and countdown), negative refused, huge saturates.
void test_poll_interval_setter_bounds()
{
  PollTimer poll;
  init_poll(poll);
  TEST_ASSERT_FALSE(set_poll_interval(poll, 199.9));
  TEST_ASSERT_EQUAL_UINT32(1000u, poll.interval_ms);
  TEST_ASSERT_TRUE(set_poll_interval(poll, 200));
  TEST_ASSERT_EQUAL_UINT32(200u, poll.interval_ms);
  TEST_ASSERT_EQUAL_UINT32(200u, poll.countdown_ms);
  TEST_ASSERT_FALSE(set_poll_interval(poll, -5000));
  TEST_ASSERT_FALSE(set_poll_interval(poll, NAN));
  TEST_ASSERT_TRUE(set_poll_interval(poll, 1e12));
  TEST_ASSERT_EQUAL_UINT32(0xffffffffu, poll.interval_ms);
}

// ClientsAliveTime: 10 (and 10.9) refused, 11 gives 11000 ms.
void test_alive_time_setter_bounds()
{
  std::uint32_t ttl = kClientsTtlDefaultMs;
  TEST_ASSERT_FALSE(set_alive_time(ttl, 10));
  TEST_ASSERT_FALSE(set_alive_time(ttl, 10.9));
  TEST_ASSERT_EQUAL_UINT32(60000u, ttl);
  TEST_ASSERT_TRUE(set_alive_time(ttl, 11));
  TEST_ASSERT_EQUAL_UINT32(11000u, ttl);
}

// ZWaveRouting takes only 0 and 1.
void test_zwave_routing_only_0_and_1()
{
  TEST_ASSERT_TRUE(zwave_routing_accepts(0));
  TEST_ASSERT_TRUE(zwave_routing_accepts(1));
  TEST_ASSERT_FALSE(zwave_routing_accepts(2));
  TEST_ASSERT_FALSE(zwave_routing_accepts(-1));
  TEST_ASSERT_FALSE(zwave_routing_accepts(0x100000001LL));
}

// MeasurementKey keeps 32 characters; nullptr stores the empty key.
void test_measurement_key_store_cuts_at_32()
{
  char key[kMeasurementKeyMax + 1];
  const std::string long_key(40, 'k');
  store_measurement_key(key, long_key.c_str());
  TEST_ASSERT_EQUAL_STRING(std::string(32, 'k').c_str(), key);
  store_measurement_key(key, "abc");
  TEST_ASSERT_EQUAL_STRING("abc", key);
  store_measurement_key(key, nullptr);
  TEST_ASSERT_EQUAL_STRING("", key);
}

// ---- through the Lua VM --------------------------------------------------------------------------------

// State from the host flags: developer telnet level alone gives 2, a missing module 6, panic 4.
void test_state_feature_from_host_flags()
{
  const grenton::runtime::ClassPlugin *clu = grenton::runtime::find_class(0);
  TEST_ASSERT_NOT_NULL(clu);
  grenton::runtime::LiveValue out;
  clu->read(2, grenton::runtime::HostClock{.telnet_dev_level = 3}, out);
  TEST_ASSERT_EQUAL_INT(2, static_cast<int>(out.integer));
  clu->read(2, grenton::runtime::HostClock{.emergency = true, .module_missing = true}, out);
  TEST_ASSERT_EQUAL_INT(6, static_cast<int>(out.integer));
  clu->read(2, grenton::runtime::HostClock{.emergency = true, .panic = true}, out);
  TEST_ASSERT_EQUAL_INT(4, static_cast<int>(out.integer));
}

// Hidden features 14-16 and the bus features 28-30 already in the om.lua body (before OnInit).
void test_hidden_and_bus_features_before_oninit()
{
  Vm vm;
  load(vm, "CLU = OBJECT:new(0, 1, \"CLU\")\nv = {CLU:get(28), CLU:get(29), CLU:get(30)}\n");
  expect(vm, "v[1]", "0.50");
  expect(vm, "v[2]", "25");
  expect(vm, "v[3]", "23");
  expect(vm, "CLU:get(14)", "false");
  expect(vm, "CLU:set(14, true)", "nil");
  expect(vm, "CLU:get(15)", "1000");
  expect(vm, "CLU:get(16)", "60");
}

// ClientsPollInterval / ClientsAliveTime setters: nil when taken, 1 when too small.
void test_poll_and_alive_setters_through_lua()
{
  Vm vm;
  load(vm, kCluOm);
  expect(vm, "CLU:set(15, 199)", "1");
  expect(vm, "CLU:get(15)", "1000");
  expect(vm, "CLU:set(15, 200)", "nil");
  expect(vm, "CLU:get(15)", "200");
  expect(vm, "CLU:set(16, 10)", "1");
  expect(vm, "CLU:set(16, 11)", "nil");
  expect(vm, "CLU:get(16)", "11");
}

// Bus voltage: 0 until the first measurement after Init, then 24.0 with OnBusVoltageChange and Rise once.
void test_bus_voltage_events_after_init()
{
  Vm vm;
  load(vm, "CLU = OBJECT:new(0, 1, \"CLU\")\nc = 0\nr = 0\no = 0\n"
           "CLU:add_event(8, function() c = c + 1 end)\nCLU:add_event(10, function() r = r + 1 end)\n"
           "CLU:add_event(11, function() o = o + 1 end)\n");
  expect(vm, "CLU:get(27)", "0");
  std::uint32_t clock = 0;
  vm.advance(clock);
  run_steps(vm, clock, 9);
  expect(vm, "c", "0");
  run_steps(vm, clock, 1);
  expect(vm, "CLU:get(27)", "24");
  expect(vm, "c", "1");
  expect(vm, "r", "1");
  // Min/Max that leave 24 V outside raise nothing while the value does not change (CheckRange only after a change).
  expect(vm, "CLU:set(29, 23.5)", "nil");
  run_steps(vm, clock, 20);
  expect(vm, "c", "1");
  expect(vm, "o", "0");
  expect(vm, "CLU:set(27, 5)", "nil");
  expect(vm, "CLU:get(27)", "24");
}

// ZWaveRouting stores 0/1 only; MeasurementKey up to 32 characters, nil when empty; 35 always nil.
void test_zwave_routing_and_measurement_key()
{
  Vm vm;
  load(vm, kCluOm);
  expect(vm, "CLU:set(33, 1)", "nil");
  expect(vm, "CLU:get(33)", "1");
  expect(vm, "CLU:set(33, 2)", "nil");
  expect(vm, "CLU:get(33)", "1");
  expect(vm, "CLU:set(33, 0)", "nil");
  expect(vm, "CLU:get(33)", "0");
  expect(vm, "CLU:get(34)", "nil");
  expect(vm, "getMeasurementKey()", "nil");
  expect(vm, "CLU:set(34, string.rep('m', 40))", "nil");
  expect(vm, "CLU:get(34)", std::string(32, 'm').c_str());
  expect(vm, "getMeasurementKey()", std::string(32, 'm').c_str());
  TEST_ASSERT_EQUAL_STRING(std::string(32, 'm').c_str(), measurement_key());
  expect(vm, "global == _G", "true");
  expect(vm, "package.loaded.global == _G", "true");
  expect(vm, "CLU:get(35)", "nil");
  expect(vm, "CLU:set(35, 'x')", "nil");
  expect(vm, "CLU:set(34, '')", "nil");
  expect(vm, "CLU:get(34)", "nil");
}

// QoS setter like FUN_00097488: only a low word of 0 or 1 is stored, anything else changes nothing; nil every time.
void test_qos_accepts_low_word()
{
  TEST_ASSERT_TRUE(qos_accepts(0));
  TEST_ASSERT_TRUE(qos_accepts(1));
  TEST_ASSERT_FALSE(qos_accepts(2));
  TEST_ASSERT_FALSE(qos_accepts(-1));
  TEST_ASSERT_TRUE(qos_accepts(0x100000001LL));
  TEST_ASSERT_TRUE(qos_accepts(0x100000000LL));
}

// QoS through Lua: 0 after the load, 1 taken, 2 and -1 ignored, nil returned; a reload sets it back to 0.
void test_qos_feature_through_lua()
{
  Vm vm;
  load(vm, kCluOm);
  TEST_ASSERT_EQUAL_UINT8(0, qos());
  expect(vm, "CLU:set(24, 1)", "nil");
  expect(vm, "CLU:get(24)", "1");
  TEST_ASSERT_EQUAL_UINT8(1, qos());
  expect(vm, "CLU:set(24, 2)", "nil");
  expect(vm, "CLU:set(24, -1)", "nil");
  expect(vm, "CLU:get(24)", "1");
  expect(vm, "CLU:set(24, 0x100000000)", "nil");
  expect(vm, "CLU:get(24)", "0");
  TEST_ASSERT_EQUAL_UINT8(0, qos());
  expect(vm, "CLU:set(24, 1)", "nil");
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kCluOm, std::strlen(kCluOm), nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_UINT8(0, qos());
}

// A RemoteClu object created while QoS is 1 becomes a QoS peer (duplicates kept, creation order); one created with
// QoS 0 does not; a script load empties the list.
void test_qos_peers_from_remote_objects()
{
  const char *om = "CLU = OBJECT:new(0, 1, \"CLU\")\n"
                   "R0 = OBJECT:new(1, 0xA4D0C01, \"R0\")\n"
                   "CLU:set(24, 1)\n"
                   "R1 = OBJECT:new(1, 0xA4D0C02, \"R1\")\n"
                   "R2 = OBJECT:new(1, 0xA4D0C03, \"R2\")\n"
                   "R3 = OBJECT:new(1, 0xA4D0C02, \"R3\")\n";
  Vm vm;
  load(vm, om);
  TEST_ASSERT_EQUAL_UINT32(3, clu_objects::remote::qos_peer_count());
  TEST_ASSERT_EQUAL_HEX32(0x0A4D0C02u, clu_objects::remote::qos_peer(0));
  TEST_ASSERT_EQUAL_HEX32(0x0A4D0C03u, clu_objects::remote::qos_peer(1));
  TEST_ASSERT_EQUAL_HEX32(0x0A4D0C02u, clu_objects::remote::qos_peer(2));
  TEST_ASSERT_EQUAL_HEX32(0u, clu_objects::remote::qos_peer(3));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kCluOm, std::strlen(kCluOm), nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_UINT32(0, clu_objects::remote::qos_peer_count());
  TEST_ASSERT_EQUAL_HEX32(0u, clu_objects::remote::qos_peer(0));
}

// A new script load clears the MeasurementKey (the CLU keeps it in RAM only).
void test_measurement_key_cleared_on_reload()
{
  Vm vm;
  load(vm, kCluOm);
  expect(vm, "CLU:set(34, 'abc')", "nil");
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kCluOm, std::strlen(kCluOm), nullptr, 0, nullptr));
  expect(vm, "CLU:get(34)", "nil");
  TEST_ASSERT_EQUAL_STRING("", measurement_key());
}

// NTPServer: 99 characters stored, 100 answer no value at all.
void test_ntp_server_limit_99()
{
  Vm vm;
  load(vm, kCluOm);
  expect(vm, "select('#', CLU:set(22, string.rep('n', 99)))", "1");
  expect(vm, "CLU:get(22)", std::string(99, 'n').c_str());
  expect(vm, "select('#', CLU:set(22, string.rep('n', 100)))", "0");
}

// Emulated clock: uptime from 1970 before a sync point, the system time after; an invalid system time at a
// point keeps the old state.
void test_emulated_clu_clock_model()
{
  bool synced = false;
  TEST_ASSERT_EQUAL_INT64(120, clu_clock_now(synced, 1760000000, 120));
  clu_clock_sync_point(synced, 0);
  TEST_ASSERT_FALSE(synced);
  TEST_ASSERT_EQUAL_INT64(120, clu_clock_now(synced, 0, 120));
  clu_clock_sync_point(synced, 1760000000);
  TEST_ASSERT_TRUE(synced);
  TEST_ASSERT_EQUAL_INT64(1760000000, clu_clock_now(synced, 1760000000, 130));
  clu_clock_sync_point(synced, 0);
  TEST_ASSERT_TRUE(synced);
}

// Lua sees 1970 + uptime (never nil) although the system time is valid, until the CLU NTP point 601 ticks
// after the CLU object was created; that point switches to the system time and OnTimeChange fires once.
void test_clu_clock_switches_at_ntp_point_and_fires_time_change()
{
  s_epoch = 1760000000;
  s_uptime = 5;
  Vm vm;
  vm.set_runtime(nullptr, &test_uptime, &test_epoch);
  load(vm, "CLU = OBJECT:new(0, 1, \"CLU\")\ntc = 0\nCLU:add_event(13, function() tc = tc + 1 end)\n");
  expect(vm, "CLU:get(9)", "1970");
  std::uint32_t clock = 0;
  vm.advance(clock);
  run_steps(vm, clock, 600);
  expect(vm, "CLU:get(9)", "1970");
  expect(vm, "tc", "0");
  run_steps(vm, clock, 1);
  expect(vm, "CLU:get(9)", "2025");
  run_steps(vm, clock, 11);
  expect(vm, "tc", "1");
}

// An NTP point while the system time is not valid keeps the 1970 clock until the next point (24 h later).
void test_clu_clock_stays_unsynced_without_system_time()
{
  s_epoch = 0;
  s_uptime = 5;
  Vm vm;
  vm.set_runtime(nullptr, &test_uptime, &test_epoch);
  load(vm, kCluOm);
  std::uint32_t clock = 0;
  vm.advance(clock);
  run_steps(vm, clock, 601);
  s_epoch = 1760000000;
  expect(vm, "CLU:get(9)", "1970");
}

// The client poll tick comes from the CLU countdown: due on the first tick, then after the interval.
void test_client_poll_driven_by_clu_interval()
{
  Vm vm;
  load(vm, "CLU = OBJECT:new(0, 1, \"CLU\")\nanswer = 1\n");
  char out[64] = {};
  vm.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,1,{\"answer\"})", out, sizeof out, nullptr, 0);
  Vm::ClientReport sent[1];
  vm.eval("(function() answer = 2 end)()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(0, vm.poll_clients(sent, 1));
  std::uint32_t clock = 0;
  vm.advance(clock);
  run_steps(vm, clock, 1);
  TEST_ASSERT_EQUAL_INT(1, vm.poll_clients(sent, 1));
  vm.eval("(function() answer = 3 end)()", out, sizeof out, nullptr, 0);
  run_steps(vm, clock, 9);
  TEST_ASSERT_EQUAL_INT(0, vm.poll_clients(sent, 1));
  run_steps(vm, clock, 1);
  TEST_ASSERT_EQUAL_INT(1, vm.poll_clients(sent, 1));
}

// advance() catches up every missed step (no cap) and feeds the watchdog before each one; a script load
// re-arms the clock so the load time is not caught up.
void test_advance_catches_up_without_cap_and_feeds()
{
  Vm vm;
  load(vm, kCluOm);
  s_feeds = 0;
  vm.advance(0, &count_feed);
  TEST_ASSERT_EQUAL_INT(0, s_feeds);
  vm.advance(5000, &count_feed);
  TEST_ASSERT_EQUAL_INT(50, s_feeds);
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kCluOm, std::strlen(kCluOm), nullptr, 0, nullptr));
  vm.advance(60000, &count_feed);
  TEST_ASSERT_EQUAL_INT(50, s_feeds);
  vm.advance(60100, &count_feed);
  TEST_ASSERT_EQUAL_INT(51, s_feeds);
}

// With the host clock the timers are stamped when om.lua starts: the load time (here 2.5 s) is caught up by
// the first advance after the load, like the CLU after lua_timer_unblock.
void test_timers_catch_up_load_time_from_init()
{
  s_host_ms = 1000;
  Vm vm;
  vm.set_host(&test_host_ms, nullptr, 2000);
  load(vm, kCluOm);
  s_feeds = 0;
  vm.advance(3500, &count_feed);
  TEST_ASSERT_EQUAL_INT(25, s_feeds);
}

// A failing emergency script (the fallback text, no a:\\EMERGNCY.LUA) sets panic; a working one clears it.
void test_emergency_failure_is_panic()
{
  Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  const char *bad = "this is not lua";
  TEST_ASSERT_FALSE(vm.load_emergency(nullptr, bad, std::strlen(bad), nullptr, 0, nullptr));
  TEST_ASSERT_TRUE(vm.panic());
  const char *good = "SYSTEM.Init()\nrepeat SYSTEM.Loop() until 1==2\n";
  TEST_ASSERT_TRUE(vm.load_emergency(nullptr, good, std::strlen(good), nullptr, 0, nullptr));
  TEST_ASSERT_FALSE(vm.panic());
}

// ---- req_get_measurementkey -------------------------------------------------------------------------

// Session from field 3 (%8x: leading hex digits, at most 8); fewer than three fields or no digit: dropped.
void test_parse_get_measurement_key()
{
  auto r = parse_key_frame("req_get_measurementkey:10.0.0.1:0000abcd");
  TEST_ASSERT_TRUE(r.has_value());
  TEST_ASSERT_EQUAL_HEX32(0xabcdu, r->session);
  r = parse_key_frame("req_get_measurementkey::123456789");
  TEST_ASSERT_TRUE(r.has_value());
  TEST_ASSERT_EQUAL_HEX32(0x12345678u, r->session);
  r = parse_key_frame("req_get_measurementkey:x:1fzz");
  TEST_ASSERT_TRUE(r.has_value());
  TEST_ASSERT_EQUAL_HEX32(0x1fu, r->session);
  TEST_ASSERT_FALSE(parse_key_frame("req_get_measurementkey").has_value());
  TEST_ASSERT_FALSE(parse_key_frame("req_get_measurementkey:00000001").has_value());
  TEST_ASSERT_FALSE(parse_key_frame("req_get_measurementkey:a:zz").has_value());
}

// Reply text with the key, "nil" for an empty or null key; handler table entry.
void test_measurement_key_reply_and_handler()
{
  char out[grenton::proto::kMeasurementKeyReplyText];
  grenton::proto::format_measurement_key_reply(out, sizeof out, 0x1a2b, "KEY");
  TEST_ASSERT_EQUAL_STRING("resp_get_measurementkey:00001a2b:KEY", out);
  grenton::proto::format_measurement_key_reply(out, sizeof out, 1, "");
  TEST_ASSERT_EQUAL_STRING("resp_get_measurementkey:00000001:nil", out);
  grenton::proto::format_measurement_key_reply(out, sizeof out, 1, nullptr);
  TEST_ASSERT_EQUAL_STRING("resp_get_measurementkey:00000001:nil", out);
  const std::string key(32, 'z');
  grenton::proto::format_measurement_key_reply(out, sizeof out, 0xffffffffu, key.c_str());
  TEST_ASSERT_EQUAL_STRING(("resp_get_measurementkey:ffffffff:" + key).c_str(), out);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::proto::FrameHandler::MeasurementKey),
                        static_cast<int>(grenton::proto::handler_for(grenton::proto::FrameType::ReqGetMeasurementKey)));
}

// The reports of a pass stay readable after the call that also ends the pass with more than 100 clients: the oldest
// client goes at the next call, after the send (Z-898).
void test_client_report_survives_collection()
{
  Vm vm;
  load(vm, "CLU = OBJECT:new(0, 1, \"CLU\")\nanswer = 1\n");
  char out[64] = {};
  for (int id = 1; id <= 101; ++id)
  {
    const std::string body = "SYSTEM:clientRegister(\"10.0.0.2\",4344," + std::to_string(id) + ",{\"answer\"})";
    vm.eval(body, out, sizeof out, nullptr, 0);
  }
  vm.eval("(function() answer = 2 end)()", out, sizeof out, nullptr, 0);
  std::uint32_t clock = 0;
  vm.advance(clock);
  run_steps(vm, clock, 1);
  Vm::ClientReport sent[110];
  TEST_ASSERT_EQUAL_INT(101, vm.poll_clients(sent, 110));
  TEST_ASSERT_EQUAL_STRING("clientReport:1:{2}", std::string(sent[0].text, sent[0].len).c_str());
  // The next call collects the oldest: the next change reports to the 100 that are left, the oldest gone.
  TEST_ASSERT_EQUAL_INT(0, vm.poll_clients(sent, 110));
  vm.eval("(function() answer = 3 end)()", out, sizeof out, nullptr, 0);
  run_steps(vm, clock, 10);
  TEST_ASSERT_EQUAL_INT(100, vm.poll_clients(sent, 110));
  TEST_ASSERT_EQUAL_STRING("clientReport:2:{3}", std::string(sent[0].text, sent[0].len).c_str());
}

// Entry point: registers the plugins once, then runs the cases.
int main()
{
  if (!test_support::register_all_classes())
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_client_report_survives_collection);
  RUN_TEST(test_construct_bus_sets_clu_defaults_and_keeps_flags);
  RUN_TEST(test_first_reading_raises_nothing);
  RUN_TEST(test_reading_after_init_is_change_and_rise_once);
  RUN_TEST(test_sensitivity_boundary_and_lower);
  RUN_TEST(test_range_events_follow_a_change_only);
  RUN_TEST(test_bus_setters_like_analog_in);
  RUN_TEST(test_state_highest_bit_wins);
  RUN_TEST(test_ntp_countdown_first_after_600_ticks);
  RUN_TEST(test_time_check_every_11_ticks);
  RUN_TEST(test_poll_step_default_and_odd_interval);
  RUN_TEST(test_poll_interval_setter_bounds);
  RUN_TEST(test_alive_time_setter_bounds);
  RUN_TEST(test_zwave_routing_only_0_and_1);
  RUN_TEST(test_measurement_key_store_cuts_at_32);
  RUN_TEST(test_state_feature_from_host_flags);
  RUN_TEST(test_hidden_and_bus_features_before_oninit);
  RUN_TEST(test_poll_and_alive_setters_through_lua);
  RUN_TEST(test_bus_voltage_events_after_init);
  RUN_TEST(test_zwave_routing_and_measurement_key);
  RUN_TEST(test_measurement_key_cleared_on_reload);
  RUN_TEST(test_qos_accepts_low_word);
  RUN_TEST(test_qos_feature_through_lua);
  RUN_TEST(test_qos_peers_from_remote_objects);
  RUN_TEST(test_ntp_server_limit_99);
  RUN_TEST(test_emulated_clu_clock_model);
  RUN_TEST(test_clu_clock_switches_at_ntp_point_and_fires_time_change);
  RUN_TEST(test_clu_clock_stays_unsynced_without_system_time);
  RUN_TEST(test_timers_catch_up_load_time_from_init);
  RUN_TEST(test_client_poll_driven_by_clu_interval);
  RUN_TEST(test_advance_catches_up_without_cap_and_feeds);
  RUN_TEST(test_emergency_failure_is_panic);
  RUN_TEST(test_parse_get_measurement_key);
  RUN_TEST(test_measurement_key_reply_and_handler);
  RUN_TEST(test_om_clu_auto_refresh_reports);
  RUN_TEST(test_om_clu_client_life);
  RUN_TEST(test_om_clu_reports_beyond_one_batch);
  RUN_TEST(test_poll_without_output_keeps_the_pass);
  return UNITY_END();
}

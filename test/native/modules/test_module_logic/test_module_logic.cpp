// Tests of the Lua-free module logic (lib/modules/module_logic) with a fake FeatureHost: DOUT timed returns (SwitchOn
// on the CLU timer step, Switch/SwitchOff module deadlines, cancellation by a Value write, the module report on the
// next tick), DIN press timing (TF-Bus gate, OnClick / OnShortPress / OnLongPress, OnHold, InputType, Inertion) and
// the AnalogIN of the PowerSupplyVoltage (range events, read-only features, methods), ONEW_SENSOR (OnConnect /
// OnDisconnect through the hub model, range events, feature map), the DIGITAL_INPUT_MINI_FM DIN inputs and the hub
// sensor limit.  No Lua is linked.
// Run: bash .claude/skills/openclu-coding/test.sh test_module_logic

#include "analog_in.h"
#include "event_plan.h"
#include "feature_host.h"
#include "io8.h"
#include "typed_cells.h"
#include "one_wire.h"

#include <unity.h>

#include <cstdint>

namespace io8 = module_logic::io8;
namespace ain = module_logic::analog_in;
namespace ow = module_logic::one_wire;
namespace ve = grenton::value_events;

namespace
{

constexpr int kSlots = 8;
constexpr int kFeatures = 10;
constexpr std::uint32_t kSn = 0x1234;

// One raised event.
struct Raised
{
  int slot;
  int event;
  char kind; // 'n' none, 'i' int, 'f' number
  double arg;
};

// Fake engine: feature values per slot, element identity, an event log and a clock.
class FakeHost final : public module_logic::FeatureHost
{
public:
  std::int64_t ints[kSlots][kFeatures] = {};
  double numbers[kSlots][kFeatures] = {};
  int classes[kSlots] = {};
  std::uint32_t sns[kSlots] = {};
  std::uint8_t numbers_of[kSlots] = {};
  Raised log[64] = {};
  int count = 0;
  std::uint32_t now = 1000;
  double clu[32] = {};

  // Valid slot and feature.
  static bool valid(int slot, int feature)
  {
    return slot >= 0 && slot < kSlots && feature >= 0 && feature < kFeatures;
  }
  // Integer cell read.
  bool read_int(int slot, int feature, std::int64_t &value) override
  {
    if (!valid(slot, feature))
    {
      return false;
    }
    value = ints[slot][feature];
    return true;
  }
  // Integer cell write.
  bool write_int(int slot, int feature, std::int64_t value) override
  {
    if (!valid(slot, feature))
    {
      return false;
    }
    ints[slot][feature] = value;
    return true;
  }
  // Number cell write.
  bool write_number(int slot, int feature, double value) override
  {
    if (!valid(slot, feature))
    {
      return false;
    }
    numbers[slot][feature] = value;
    return true;
  }
  // Logs an event without an argument.
  void raise(int slot, int event) override { add(slot, event, 'n', 0); }
  // Logs an event with an int argument.
  void raise_int(int slot, int event, std::int64_t arg) override { add(slot, event, 'i', static_cast<double>(arg)); }
  // Logs an event with a number argument.
  void raise_number(int slot, int event, double arg) override { add(slot, event, 'f', arg); }
  // Fake clock.
  std::uint32_t now_ms() override { return now; }
  // Module SN of the slot.
  std::uint32_t module_sn(int slot) override { return slot >= 0 && slot < kSlots ? sns[slot] : 0u; }
  // Element number of the slot.
  std::uint8_t element_number(int slot) override { return slot >= 0 && slot < kSlots ? numbers_of[slot] : 0u; }
  // Linear lookup by (class, SN, number).
  int find_element(int class_id, std::uint32_t sn, std::uint8_t number) override
  {
    for (int i = 0; i < kSlots; ++i)
    {
      if (classes[i] == class_id && sns[i] == sn && numbers_of[i] == number && sn != 0)
      {
        return i;
      }
    }
    return -1;
  }
  // CLU object feature.
  double clu_feature(int feature) override { return feature >= 0 && feature < 32 ? clu[feature] : 0.0; }

  // Appends one event to the log.
  void add(int slot, int event, char kind, double arg)
  {
    if (count < 64)
    {
      log[count++] = Raised{slot, event, kind, arg};
    }
  }
};

// Output callback record.
int s_out_calls = 0;
std::int32_t s_out_level = -1;
std::uint8_t s_out_number = 0xff;
// Inertion callback record.
std::uint8_t s_inertia_byte = 0;
int s_inertia_resets = 0;

// Output hook of the test.
void on_output(std::uint32_t sn, std::uint8_t number, std::int32_t level)
{
  TEST_ASSERT_EQUAL_UINT32(kSn, sn);
  ++s_out_calls;
  s_out_level = level;
  s_out_number = number;
}

// Inertion hook of the test.
void on_inertia(std::uint32_t, std::uint8_t, std::uint8_t byte)
{
  s_inertia_byte = byte;
}

// Inertion reset hook of the test.
void on_inertia_reset()
{
  ++s_inertia_resets;
}

FakeHost *s_host = nullptr;

// Asserts a number within 1e-4 (Unity is built without double support).
void expect_near(double expected, double actual)
{
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, static_cast<float>(expected), static_cast<float>(actual));
}

// Makes slot 1 a DOUT (number 2) and slot 3 a DIN (number 5) of module kSn, with the DIN start values.
void setup_objects(FakeHost &host)
{
  host.classes[1] = io8::kDoutClass;
  host.sns[1] = kSn;
  host.numbers_of[1] = 2;
  host.classes[3] = io8::kDinClass;
  host.sns[3] = kSn;
  host.numbers_of[3] = 5;
  double v = 0;
  for (int f = 0; f < kFeatures; ++f)
  {
    if (io8::din_start_value(f, v))
    {
      host.ints[3][f] = static_cast<std::int64_t>(v);
    }
  }
  io8::din_construct(3);
}

// Asserts log entry `i`.
void expect_event(const FakeHost &host, int i, int slot, int event, char kind, double arg = 0)
{
  TEST_ASSERT_TRUE(i < host.count);
  TEST_ASSERT_EQUAL_INT(slot, host.log[i].slot);
  TEST_ASSERT_EQUAL_INT(event, host.log[i].event);
  TEST_ASSERT_EQUAL_INT(kind, host.log[i].kind);
  expect_near(arg, host.log[i].arg);
}

// Runs `n` CLU timer steps.
void ticks(FakeHost &host, int n)
{
  for (int i = 0; i < n; ++i)
  {
    io8::tick(host);
  }
}

} // namespace

// Fresh host and per-slot state before every test.
void setUp()
{
  static FakeHost host;
  host = FakeHost{};
  s_host = &host;
  io8::set_slot_count(kSlots);
  io8::allocate();
  io8::set_output_cb(&on_output);
  io8::set_inertia_cb(&on_inertia, &on_inertia_reset);
  io8::reset_state();
  s_out_calls = 0;
  s_out_level = -1;
  s_out_number = 0xff;
  s_inertia_resets = 0;
  setup_objects(host);
}

// Nothing to release (the arrays stay for the next test, like on the board).
void tearDown() {}

// The arrays take the slot count given before the first allocation.
void test_allocation()
{
  TEST_ASSERT_FALSE(io8::alloc_failed());
  TEST_ASSERT_EQUAL_INT(kSlots, io8::slot_count());
  io8::set_slot_count(100);
  TEST_ASSERT_EQUAL_INT(kSlots, io8::slot_count());
}

// SwitchOn(250): on now, Value and events on the next tick, OFF exactly 250 ms later on the ms deadline (MQX
// one-shot timer, Z-828), Value 0 on the tick after that.
void test_dout_switch_on_timed_return()
{
  FakeHost &h = *s_host;
  io8::dout_execute(h, 1, io8::kMethodSwitchOn, 250);
  TEST_ASSERT_EQUAL_INT(1, s_out_calls);
  TEST_ASSERT_EQUAL_INT32(1, s_out_level);
  TEST_ASSERT_EQUAL_UINT8(2, s_out_number);
  TEST_ASSERT_EQUAL_INT64(0, h.ints[1][io8::kValue]);
  TEST_ASSERT_EQUAL_INT(0, h.count);
  ticks(h, 1);
  TEST_ASSERT_EQUAL_INT64(1, h.ints[1][io8::kValue]);
  TEST_ASSERT_EQUAL_INT(2, h.count);
  expect_event(h, 0, 1, io8::kDoutOnValueChange, 'i', 1);
  expect_event(h, 1, 1, io8::kDoutOnSwitchOn, 'n');
  TEST_ASSERT_EQUAL_UINT32(250u, io8::outputs_left_ms(h.now));
  io8::poll_outputs(h, h.now + 249);
  TEST_ASSERT_EQUAL_INT(1, s_out_calls);
  TEST_ASSERT_EQUAL_UINT32(1u, io8::outputs_left_ms(h.now + 249));
  io8::poll_outputs(h, h.now + 250);
  TEST_ASSERT_EQUAL_INT(2, s_out_calls);
  TEST_ASSERT_EQUAL_INT32(0, s_out_level);
  TEST_ASSERT_EQUAL_INT64(1, h.ints[1][io8::kValue]);
  ticks(h, 1);
  TEST_ASSERT_EQUAL_INT64(0, h.ints[1][io8::kValue]);
  TEST_ASSERT_EQUAL_INT(4, h.count);
  expect_event(h, 2, 1, io8::kDoutOnValueChange, 'i', 0);
  expect_event(h, 3, 1, io8::kDoutOnSwitchOff, 'n');
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, io8::outputs_left_ms(h.now + 250));
  io8::poll_outputs(h, h.now + 1000);
  ticks(h, 5);
  TEST_ASSERT_EQUAL_INT(2, s_out_calls);
}

// SwitchOn(100) on an output that is already on still switches OFF at the deadline (Z-51); the report waits for the
// next tick.
void test_dout_switch_on_when_on()
{
  FakeHost &h = *s_host;
  h.ints[1][io8::kValue] = 1;
  io8::dout_execute(h, 1, io8::kMethodSwitchOn, 100);
  io8::poll_outputs(h, h.now + 100);
  TEST_ASSERT_EQUAL_INT32(0, s_out_level);
  TEST_ASSERT_EQUAL_INT(0, h.count);
  ticks(h, 1);
  TEST_ASSERT_EQUAL_INT64(0, h.ints[1][io8::kValue]);
}

// SwitchOn(105) returns at 105 ms, not on the next 100 ms step (Z-828).
void test_dout_switch_on_ms_resolution()
{
  FakeHost &h = *s_host;
  io8::dout_execute(h, 1, io8::kMethodSwitchOn, 105);
  io8::poll_outputs(h, h.now + 104);
  TEST_ASSERT_EQUAL_INT(1, s_out_calls);
  io8::poll_outputs(h, h.now + 105);
  TEST_ASSERT_EQUAL_INT(2, s_out_calls);
  TEST_ASSERT_EQUAL_INT32(0, s_out_level);
}

// SwitchOn(1000) polled in steps: the countdown keeps the rest between the polls.
void test_dout_switch_on_polls_in_steps()
{
  FakeHost &h = *s_host;
  io8::dout_execute(h, 1, io8::kMethodSwitchOn, 1000);
  io8::poll_outputs(h, h.now + 300);
  io8::poll_outputs(h, h.now + 600);
  io8::poll_outputs(h, h.now + 999);
  TEST_ASSERT_EQUAL_INT(1, s_out_calls);
  TEST_ASSERT_EQUAL_UINT32(1u, io8::outputs_left_ms(h.now + 999));
  io8::poll_outputs(h, h.now + 1000);
  TEST_ASSERT_EQUAL_INT(2, s_out_calls);
  TEST_ASSERT_EQUAL_INT32(0, s_out_level);
}

// SwitchOn(4294967295) (the CLU casts t = -1 to uint32): no return at 2^31 ms, the return after the full time even
// though the ms clock wraps.
void test_dout_switch_on_max_time()
{
  FakeHost &h = *s_host;
  io8::dout_execute(h, 1, io8::kMethodSwitchOn, 4294967295u);
  io8::poll_outputs(h, h.now + 0x80000000u);
  TEST_ASSERT_EQUAL_INT(1, s_out_calls);
  TEST_ASSERT_EQUAL_UINT32(0x7FFFFFFFu, io8::outputs_left_ms(h.now + 0x80000000u));
  io8::poll_outputs(h, h.now + 0xFFFFFFFFu);
  TEST_ASSERT_EQUAL_INT(2, s_out_calls);
  TEST_ASSERT_EQUAL_INT32(0, s_out_level);
}

// A Value write or a new execute cancels the pending SwitchOn return (_lDout_cancel_timer).
void test_dout_switch_on_cancelled()
{
  FakeHost &h = *s_host;
  io8::dout_execute(h, 1, io8::kMethodSwitchOn, 500);
  io8::dout_write_value(h, 1, 1);
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, io8::outputs_left_ms(h.now));
  const int after_write = s_out_calls;
  io8::poll_outputs(h, h.now + 500);
  TEST_ASSERT_EQUAL_INT(after_write, s_out_calls);
  io8::dout_execute(h, 1, io8::kMethodSwitchOn, 500);
  io8::dout_execute(h, 1, io8::kMethodSwitch, 0);
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, io8::outputs_left_ms(h.now));
  const int after_switch = s_out_calls;
  io8::poll_outputs(h, h.now + 500);
  TEST_ASSERT_EQUAL_INT(after_switch, s_out_calls);
}

// outputs_left_ms takes the earliest of a SwitchOn countdown (slot 1) and a Switch module deadline (slot 2).
void test_dout_earliest_of_both_kinds()
{
  FakeHost &h = *s_host;
  h.classes[2] = io8::kDoutClass;
  h.sns[2] = kSn;
  h.numbers_of[2] = 3;
  io8::dout_execute(h, 1, io8::kMethodSwitchOn, 700);
  io8::dout_execute(h, 2, io8::kMethodSwitch, 300);
  TEST_ASSERT_EQUAL_UINT32(300u, io8::outputs_left_ms(h.now));
  io8::poll_outputs(h, h.now + 300);
  TEST_ASSERT_EQUAL_UINT8(3, s_out_number);
  TEST_ASSERT_EQUAL_UINT32(400u, io8::outputs_left_ms(h.now + 300));
}

// A deadline passed but not polled yet reads 0 for both kinds (the grenton task polls at once).
void test_dout_left_zero_when_due()
{
  FakeHost &h = *s_host;
  io8::dout_execute(h, 1, io8::kMethodSwitchOn, 200);
  TEST_ASSERT_EQUAL_UINT32(0u, io8::outputs_left_ms(h.now + 250));
  io8::dout_execute(h, 1, io8::kMethodSwitch, 300);
  TEST_ASSERT_EQUAL_UINT32(0u, io8::outputs_left_ms(h.now + 350));
}

// Switch(1234): module time 1230 ms, the output returns to the state before the call at the deadline (ms resolution).
void test_dout_switch_module_deadline()
{
  FakeHost &h = *s_host;
  io8::dout_execute(h, 1, io8::kMethodSwitch, 1234);
  TEST_ASSERT_EQUAL_INT32(1, s_out_level);
  TEST_ASSERT_EQUAL_UINT32(1230u, io8::outputs_left_ms(h.now));
  io8::poll_outputs(h, h.now + 1229);
  TEST_ASSERT_EQUAL_INT(1, s_out_calls);
  TEST_ASSERT_EQUAL_UINT32(1u, io8::outputs_left_ms(h.now + 1229));
  io8::poll_outputs(h, h.now + 1230);
  TEST_ASSERT_EQUAL_INT(2, s_out_calls);
  TEST_ASSERT_EQUAL_INT32(0, s_out_level);
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, io8::outputs_left_ms(h.now));
}

// SwitchOff(500): off now, on at the deadline (Z-501); a module time of 0 (t 5 ms) is permanent.
void test_dout_switch_off_and_short_time()
{
  FakeHost &h = *s_host;
  h.ints[1][io8::kValue] = 1;
  io8::dout_execute(h, 1, io8::kMethodSwitchOff, 500);
  TEST_ASSERT_EQUAL_INT32(0, s_out_level);
  io8::poll_outputs(h, h.now + 500);
  TEST_ASSERT_EQUAL_INT32(1, s_out_level);
  io8::dout_execute(h, 1, io8::kMethodSwitchOff, 5);
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, io8::outputs_left_ms(h.now));
  TEST_ASSERT_EQUAL_UINT32(0u, io8::dout_module_time_ms(9));
  TEST_ASSERT_EQUAL_UINT32(10u, io8::dout_module_time_ms(19));
  TEST_ASSERT_EQUAL_INT(0, io8::dout_return_value(io8::kMethodSwitchOn, 1));
  TEST_ASSERT_EQUAL_INT(1, io8::dout_return_value(io8::kMethodSwitchOff, 0));
  TEST_ASSERT_EQUAL_INT(1, io8::dout_return_value(io8::kMethodSwitch, 1));
}

// A Value write cancels the pending return; 0.5 switches on, -1 off; an unknown method changes nothing.
void test_dout_value_write_cancels()
{
  FakeHost &h = *s_host;
  io8::dout_execute(h, 1, io8::kMethodSwitch, 300);
  io8::dout_write_value(h, 1, 0.5);
  TEST_ASSERT_EQUAL_INT32(1, s_out_level);
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, io8::outputs_left_ms(h.now));
  io8::dout_write_value(h, 1, -1);
  TEST_ASSERT_EQUAL_INT32(0, s_out_level);
  const int calls = s_out_calls;
  io8::dout_execute(h, 1, 7, 100);
  io8::dout_write_value(h, -1, 1);
  TEST_ASSERT_EQUAL_INT(calls, s_out_calls);
}

// Hidden DOUT features: VoltageType 5 → SIGNAL 2, VoltageValue 0 → CLU default, negative Overload → OnOverload.
void test_dout_hidden_features()
{
  FakeHost &h = *s_host;
  h.clu[io8::kCluDefaultVoltageValue] = 230.0;
  h.clu[io8::kCluVoltageFrequency] = 50.7;
  io8::dout_set_voltage_type(h, 1, 5);
  TEST_ASSERT_EQUAL_INT64(2, h.ints[1][io8::kFeatVoltageType]);
  io8::dout_set_voltage_value(h, 1, 0.0f);
  expect_near(230.0, h.numbers[1][io8::kFeatVoltageValue]);
  io8::dout_set_overload(h, 1, 12.5);
  TEST_ASSERT_EQUAL_INT(0, h.count);
  io8::dout_set_overload(h, 1, -1.0);
  TEST_ASSERT_EQUAL_INT(1, h.count);
  expect_event(h, 0, 1, io8::kDoutOnOverload, 'n');
  TEST_ASSERT_EQUAL_INT64(50, io8::dout_frequency(h));
  TEST_ASSERT_TRUE(io8::dout_number_feature(io8::kFeatPower));
  TEST_ASSERT_FALSE(io8::dout_number_feature(io8::kValue));
  io8::dout_set_voltage_type(h, 1, 256);
  TEST_ASSERT_EQUAL_INT64(0, h.ints[1][io8::kFeatVoltageType]);
  io8::dout_set_voltage_type(h, 1, 257);
  TEST_ASSERT_EQUAL_INT64(1, h.ints[1][io8::kFeatVoltageType]);
  io8::dout_set_voltage_type(h, 1, 0xFFFFFFFFu);
  TEST_ASSERT_EQUAL_INT64(2, h.ints[1][io8::kFeatVoltageType]);
}

// Typed cells (Z-844): argument kind per class layout and the CLU conversion of each one.
void test_typed_cells()
{
  namespace tc = module_logic::typed_cells;
  FakeHost &h = *s_host;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(tc::Arg::Number), static_cast<int>(tc::arg_kind(tc::kDin, 2)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(tc::Arg::Number), static_cast<int>(tc::arg_kind(tc::kDin, 5)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(tc::Arg::Integer), static_cast<int>(tc::arg_kind(tc::kDout, 6)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(tc::Arg::Integer), static_cast<int>(tc::arg_kind(tc::kAnalogOut, 6)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(tc::Arg::None), static_cast<int>(tc::arg_kind(tc::kDout, 0)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(tc::Arg::None), static_cast<int>(tc::arg_kind(tc::kDout, -1)));
  TEST_ASSERT_TRUE(tc::float_cell(tc::kAnalogIn, 8));
  TEST_ASSERT_FALSE(tc::float_cell(tc::kAnalogIn, 7));
  TEST_ASSERT_FALSE(tc::float_cell(tc::kDout, -1));
  tc::store(h, tc::kDin, 3, 2, 1500.7, 0);
  TEST_ASSERT_EQUAL_INT64(1500, h.ints[3][2]);
  tc::store(h, tc::kDin, 3, 3, 1e12, 0);
  TEST_ASSERT_EQUAL_INT64(2147483647, h.ints[3][3]);
  tc::store(h, tc::kDin, 3, 6, 0, -1);
  TEST_ASSERT_EQUAL_INT64(4294967295LL, h.ints[3][6]);
  tc::store(h, tc::kDin, 3, 4, 0, -7);
  TEST_ASSERT_EQUAL_INT64(-7, h.ints[3][4]);
  tc::store(h, tc::kDin, 3, 5, 0.1, 0);
  TEST_ASSERT_TRUE(h.numbers[3][5] == static_cast<double>(0.1f));
  h.ints[3][1] = 9;
  tc::store(h, tc::kDin, 3, 1, 5.0, 5);
  tc::store(h, tc::kDin, 3, -1, 5.0, 5);
  TEST_ASSERT_EQUAL_INT64(9, h.ints[3][1]);
}

// Presses `ticks_held` steps long on the DIN and returns the release event (the second event of the release).
int press_and_release(FakeHost &h, int ticks_held)
{
  io8::apply_din_input(h, kSn, 5, true);
  ticks(h, ticks_held);
  const int before = h.count;
  io8::apply_din_input(h, kSn, 5, false);
  TEST_ASSERT_EQUAL_INT(before + 3, h.count);
  expect_event(h, before, 3, 0, 'i', 0);
  expect_event(h, before + 2, 3, 2, 'n');
  return h.log[before + 1].event;
}

// A press: Value 1, OnValueChange(1), OnSwitchOn; the same level again is dropped by the TF-Bus gate.
void test_din_press_events_and_gate()
{
  FakeHost &h = *s_host;
  io8::apply_din_input(h, kSn, 5, true);
  TEST_ASSERT_EQUAL_INT64(1, h.ints[3][io8::kValue]);
  TEST_ASSERT_EQUAL_INT(2, h.count);
  expect_event(h, 0, 3, 0, 'i', 1);
  expect_event(h, 1, 3, 1, 'n');
  io8::apply_din_input(h, kSn, 5, true);
  TEST_ASSERT_EQUAL_INT(2, h.count);
  io8::apply_din_input(h, kSn, 4, true);
  TEST_ASSERT_EQUAL_INT(2, h.count);
}

// Release class by press length: 700 ms OnClick, 800 ms OnShortPress (>= 751), 2100 ms OnLongPress (> 2000).
void test_din_press_timing()
{
  FakeHost &h = *s_host;
  TEST_ASSERT_EQUAL_INT(6, press_and_release(h, 7));
  TEST_ASSERT_EQUAL_INT(3, press_and_release(h, 8));
  h.ints[3][io8::kFeatHoldDelay] = 100000;
  TEST_ASSERT_EQUAL_INT(4, press_and_release(h, 21));
}

// OnHold at HoldDelay 1000 ms, then every HoldInterval 500 ms while held.
void test_din_hold()
{
  FakeHost &h = *s_host;
  io8::apply_din_input(h, kSn, 5, true);
  ticks(h, 9);
  TEST_ASSERT_EQUAL_INT(2, h.count);
  ticks(h, 1);
  TEST_ASSERT_EQUAL_INT(3, h.count);
  expect_event(h, 2, 3, 5, 'n');
  ticks(h, 4);
  TEST_ASSERT_EQUAL_INT(3, h.count);
  ticks(h, 1);
  TEST_ASSERT_EQUAL_INT(4, h.count);
}

// InputType 2 inverts the reported level; Inertion stores uint32 and sends v / 10 to the module.
void test_din_input_type_and_inertion()
{
  FakeHost &h = *s_host;
  io8::din_set_input_type(h, 3, 2);
  TEST_ASSERT_EQUAL_INT64(2, h.ints[3][io8::kFeatInputType]);
  io8::apply_din_input(h, kSn, 5, true);
  TEST_ASSERT_EQUAL_INT(0, h.count);
  TEST_ASSERT_EQUAL_INT64(0, h.ints[3][io8::kValue]);
  io8::din_set_inertion(h, 3, 125.9);
  TEST_ASSERT_EQUAL_INT64(125, h.ints[3][io8::kFeatInertion]);
  TEST_ASSERT_EQUAL_UINT8(12, s_inertia_byte);
}

// Module RESET: outputs driven 0 without deadlines, the held DIN goes 0 then 1 again (release and press events).
void test_reset_module()
{
  FakeHost &h = *s_host;
  io8::dout_execute(h, 1, io8::kMethodSwitch, 2000);
  io8::apply_din_input(h, kSn, 5, true);
  h.count = 0;
  io8::reset_module(h, kSn);
  TEST_ASSERT_EQUAL_INT32(0, s_out_level);
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, io8::outputs_left_ms(h.now));
  TEST_ASSERT_EQUAL_INT(5, h.count);
  expect_event(h, 0, 3, 0, 'i', 0);
  expect_event(h, 3, 3, 0, 'i', 1);
  TEST_ASSERT_EQUAL_INT64(1, h.ints[3][io8::kValue]);
}

// reset_state clears the pending returns and the DIN mark and calls the Inertion reset.
void test_reset_state()
{
  FakeHost &h = *s_host;
  io8::dout_execute(h, 1, io8::kMethodSwitchOn, 500);
  io8::reset_state();
  TEST_ASSERT_EQUAL_INT(1, s_inertia_resets);
  h.ints[3][io8::kValue] = 1;
  io8::poll_outputs(h, h.now + 500);
  ticks(h, 30);
  TEST_ASSERT_EQUAL_INT(0, h.count);
  TEST_ASSERT_EQUAL_INT(1, s_out_calls);
}

// PowerSupplyVoltage: first 24.0 V report OnValueChange(24) + OnValueRise + OnSwitchOn; 25 V out of range; back to
// 23 V OnInRange; the same value nothing; a lower MaxValue makes 22 V out of range.
void test_psv_range_events()
{
  FakeHost &h = *s_host;
  ve::AnalogIn f;
  ain::report(h, 4, f, 2400);
  TEST_ASSERT_EQUAL_INT(3, h.count);
  expect_event(h, 0, 4, ve::kAinOnValueChange, 'f', 24.0);
  expect_event(h, 1, 4, ve::kAinOnValueRise, 'n');
  expect_event(h, 2, 4, ve::kAinOnSwitchOn, 'n');
  ain::report(h, 4, f, 2500);
  TEST_ASSERT_EQUAL_INT(6, h.count);
  expect_event(h, 5, 4, ve::kAinOnOutOfRange, 'n');
  ain::report(h, 4, f, 2300);
  TEST_ASSERT_EQUAL_INT(9, h.count);
  expect_event(h, 7, 4, ve::kAinOnValueLower, 'n');
  expect_event(h, 8, 4, ve::kAinOnInRange, 'n');
  ain::report(h, 4, f, 2300);
  TEST_ASSERT_EQUAL_INT(9, h.count);
  ain::set_feature(f, ain::kMaxValue, 20.0);
  ain::report(h, 4, f, 2200);
  TEST_ASSERT_EQUAL_INT(12, h.count);
  expect_event(h, 11, 4, ve::kAinOnOutOfRange, 'n');
}

// PowerSupplyVoltage features: read-only Value/Value%/RawValue, writable range and scale, method map.
void test_psv_features()
{
  ve::AnalogIn f;
  TEST_ASSERT_TRUE(ain::Access::ReadOnly == ain::feature_access(ain::kValue));
  TEST_ASSERT_TRUE(ain::Access::ReadOnly == ain::feature_access(ain::kRawValue));
  TEST_ASSERT_TRUE(ain::Access::Writable == ain::feature_access(ain::kSensitivity));
  TEST_ASSERT_TRUE(ain::Access::None == ain::feature_access(7));
  f.curr = 12.0;
  ain::set_feature(f, ain::kScale, 2.0);
  double v = 0;
  TEST_ASSERT_TRUE(ain::get_feature(f, ain::kValue, v));
  expect_near(24.0, v);
  TEST_ASSERT_TRUE(ain::get_feature(f, ain::kValuePercent, v));
  expect_near(100.0, v);
  ain::set_feature(f, ain::kMinValue, 30.0);
  TEST_ASSERT_TRUE(ain::get_feature(f, ain::kMinValue, v));
  expect_near(0.0, v);
  TEST_ASSERT_FALSE(ain::get_feature(f, 8, v));
  TEST_ASSERT_EQUAL_INT(ain::kScale, ain::method_feature(0));
  TEST_ASSERT_EQUAL_INT(-1, ain::method_feature(2));
  TEST_ASSERT_EQUAL_INT(ain::kMaxValue, ain::method_feature(4));
  TEST_ASSERT_EQUAL_INT(-1, ain::method_feature(5));
  TEST_ASSERT_EQUAL_INT(-1, ain::method_feature(-1));
}

// ONEW_SENSOR on a DIGITAL_INPUT_MINI_FM hub: the identity, the first reading (OnValueChange, OnValueRise,
// OnConnect), a loss (state 0: OnDisconnect), a new reading reconnects; a lost sensor again is silent.
void test_onew_connect_disconnect()
{
  FakeHost &h = *s_host;
  ve::OneWire f;
  ve::HubSensor hub;
  ow::Report r;
  r.has_ident = true;
  r.hub_sn = 0x55;
  r.sensor_sn = 0x0722b2317c2aull; // a real CLU serial above 32 bits (Z-1004)
  r.has_value = true;
  r.hundredths = 2150;
  ow::apply_report(h, 6, f, hub, r);
  TEST_ASSERT_EQUAL_INT(3, h.count);
  expect_event(h, 0, 6, ve::kOwOnValueChange, 'f', 21.5);
  expect_event(h, 1, 6, ve::kOwOnValueRise, 'n');
  expect_event(h, 2, 6, ve::kOwOnConnect, 'n');
  TEST_ASSERT_EQUAL_INT64(0x55, ow::get_feature(f, ow::kHubSerialNumber).integer);
  TEST_ASSERT_EQUAL_INT64(7845599869994LL, ow::get_feature(f, ow::kSensorSerialNumber).integer);
  ow::Report lost;
  lost.lost = true;
  ow::apply_report(h, 6, f, hub, lost);
  TEST_ASSERT_EQUAL_INT(4, h.count);
  expect_event(h, 3, 6, ve::kOwOnDisconnect, 'n');
  TEST_ASSERT_EQUAL_INT64(ve::kOwDisconnected, ow::get_feature(f, ow::kStatus).integer);
  ow::apply_report(h, 6, f, hub, lost);
  TEST_ASSERT_EQUAL_INT(4, h.count);
  r.has_ident = false;
  r.hundredths = 2300;
  ow::apply_report(h, 6, f, hub, r);
  TEST_ASSERT_EQUAL_INT(7, h.count);
  expect_event(h, 6, 6, ve::kOwOnConnect, 'n');
}

// Range: a reading above MaxValue raises OnOutOfRange; a move below Threshold raises no OnValueChange.
void test_onew_range_events()
{
  FakeHost &h = *s_host;
  ve::OneWire f;
  ve::HubSensor hub;
  ow::set_feature(f, ow::kMaxValue, 30.0);
  ow::set_feature(f, ow::kThreshold, 2.0);
  ow::Report r;
  r.has_value = true;
  r.hundredths = 3100;
  ow::apply_report(h, 2, f, hub, r);
  TEST_ASSERT_EQUAL_INT(4, h.count);
  expect_event(h, 0, 2, ve::kOwOnOutOfRange, 'n');
  expect_event(h, 1, 2, ve::kOwOnValueChange, 'f', 31.0);
  r.hundredths = 3200;
  ow::apply_report(h, 2, f, hub, r);
  TEST_ASSERT_EQUAL_INT(5, h.count);
  expect_event(h, 4, 2, ve::kOwOnOutOfRange, 'n');
  r.hundredths = 2500;
  ow::apply_report(h, 2, f, hub, r);
  TEST_ASSERT_EQUAL_INT(7, h.count);
  expect_event(h, 5, 2, ve::kOwOnValueChange, 'f', 25.0);
  expect_event(h, 6, 2, ve::kOwOnValueLower, 'n');
}

// ONEW_SENSOR feature map: Value nil before a temperature (85.0), degrees after; StatisticState is no field.
void test_onew_features()
{
  ve::OneWire f;
  expect_near(-255.0, ow::get_feature(f, ow::kValue).number);
  f.value = 850;
  TEST_ASSERT_TRUE(ow::ValueType::Nil == ow::get_feature(f, ow::kValue).type);
  TEST_ASSERT_TRUE(ow::ValueType::None == ow::get_feature(f, 7).type);
  TEST_ASSERT_TRUE(ow::Access::ReadOnly == ow::feature_access(ow::kStatus));
  TEST_ASSERT_TRUE(ow::Access::Writable == ow::feature_access(ow::kMinValue));
  TEST_ASSERT_TRUE(ow::Access::None == ow::feature_access(7));
  ow::set_feature(f, ow::kMinValue, -5.5);
  expect_near(-5.5, ow::get_feature(f, ow::kMinValue).number);
  ow::set_feature(f, ow::kStatus, 3.0);
  TEST_ASSERT_EQUAL_INT64(ve::kOwDisconnected, ow::get_feature(f, ow::kStatus).integer);
}

// DIGITAL_INPUT_MINI_FM DIN (the same CLU DIN class as IO_MODULE_DIN_8): input events on its own SN only.
void test_mdi_din_input()
{
  FakeHost &h = *s_host;
  constexpr std::uint32_t kMdiSn = 0x777;
  h.classes[5] = io8::kDinClass;
  h.sns[5] = kMdiSn;
  h.numbers_of[5] = 1;
  double v = 0;
  for (int f = 0; f < kFeatures; ++f)
  {
    if (io8::din_start_value(f, v))
    {
      h.ints[5][f] = static_cast<std::int64_t>(v);
    }
  }
  io8::din_construct(5);
  io8::apply_din_input(h, kMdiSn, 1, true);
  TEST_ASSERT_EQUAL_INT(2, h.count);
  expect_event(h, 0, 5, 0, 'i', 1);
  expect_event(h, 1, 5, 1, 'n');
  TEST_ASSERT_EQUAL_INT64(0, h.ints[3][io8::kValue]);
}

// Hub sensor limit: the board limit (20) is the last sensor a hub carries.
void test_hub_sensor_limit()
{
  TEST_ASSERT_TRUE(ow::hub_accepts(0, 20));
  TEST_ASSERT_TRUE(ow::hub_accepts(19, 20));
  TEST_ASSERT_FALSE(ow::hub_accepts(20, 20));
  TEST_ASSERT_FALSE(ow::hub_accepts(0, 0));
}

// Runs the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_allocation);
  RUN_TEST(test_dout_switch_on_timed_return);
  RUN_TEST(test_dout_switch_on_when_on);
  RUN_TEST(test_dout_switch_on_ms_resolution);
  RUN_TEST(test_dout_switch_on_polls_in_steps);
  RUN_TEST(test_dout_switch_on_max_time);
  RUN_TEST(test_dout_switch_on_cancelled);
  RUN_TEST(test_dout_earliest_of_both_kinds);
  RUN_TEST(test_dout_left_zero_when_due);
  RUN_TEST(test_dout_switch_module_deadline);
  RUN_TEST(test_dout_switch_off_and_short_time);
  RUN_TEST(test_dout_value_write_cancels);
  RUN_TEST(test_dout_hidden_features);
  RUN_TEST(test_din_press_events_and_gate);
  RUN_TEST(test_din_press_timing);
  RUN_TEST(test_din_hold);
  RUN_TEST(test_din_input_type_and_inertion);
  RUN_TEST(test_reset_module);
  RUN_TEST(test_reset_state);
  RUN_TEST(test_psv_range_events);
  RUN_TEST(test_psv_features);
  RUN_TEST(test_onew_connect_disconnect);
  RUN_TEST(test_onew_range_events);
  RUN_TEST(test_onew_features);
  RUN_TEST(test_typed_cells);
  RUN_TEST(test_mdi_din_input);
  RUN_TEST(test_hub_sensor_limit);
  return UNITY_END();
}

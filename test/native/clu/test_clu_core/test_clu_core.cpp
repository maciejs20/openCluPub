// Purpose: native tests of the Lua-free CLU object and RemoteClu core of lib/clu/clu_engine_core (clu_object.h,
// remote_call.h) through a fake host (the feature cells and model of one CLU object, as the static engine keeps them).
// The shared vectors (test/native/support/clu_core_vectors.h) are the same ones test_clu_core_lua runs through the
// Lua engine, so both paths give the same bytes.  No Lua state is used in this suite.
// Run: bash .claude/skills/openclu-coding/test.sh test_clu_core

#include "clu_object.h"
#include "clu_status.h"
#include "clu_timer.h"
#include "storage_space.h"
#include "readable_value.h"
#include "remote_call.h"

#include "../../support/clu_core_vectors.h"

#include <unity.h>

#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <cstring>
#include <string>

namespace co = grenton::runtime::clu_object;
namespace rc = grenton::runtime::remote_call;

namespace
{

// Plain text limit of one sealed datagram of the firmware (proto::max_sealable_plain(2047)).
constexpr std::size_t kPlainMax = 2031;

// Fake host of one CLU object: the model and the feature cells, written the way the engine applies a setter result;
// clu_feature() is what a FeatureHost of the static engine returns.
struct FakeCluHost
{
  co::Model model;
  double cells[co::kFeatureCount] = {};

  // New CLU object: seeded cells and the constructed model.
  FakeCluHost()
  {
    for (int i = 0; i < co::kFeatureCount; ++i)
    {
      cells[i] = co::seed(i);
    }
    co::construct(model);
  }

  // Applies `value` to feature `index` like the engine: the argument converted by model_arg(), the cell written when
  // the setter says so; true when the reply is the number 1.
  bool set(int index, double value)
  {
    co::Arg arg{};
    arg.number = value;
    arg.integer = static_cast<std::int64_t>(value);
    const co::Write write = co::write_model(model, index, arg);
    if (write.cell)
    {
      cells[index] = static_cast<double>(write.cell_value);
    }
    return write.reply == co::Reply::NumberOne;
  }

  // FeatureHost::clu_feature of the static engine.
  double clu_feature(int index) const
  {
    return co::feature_number(model, cells, index);
  }
};

// Readable text of a number (F-32), the way the Lua engine answers CLU:get().
std::string readable(double number)
{
  char out[64] = {};
  const int len = grenton::runtime::format_readable_value(grenton::runtime::readable_number(number), out, sizeof out);
  TEST_ASSERT_TRUE(len >= 0);
  return out;
}

} // namespace

// Unity hook before every test.
void setUp() {}

// Unity hook after every test.
void tearDown() {}

// The shared remote vectors: session order, the whole req: text byte for byte and the session life.
void test_remote_vectors_text_and_life()
{
  rc::Sessions sessions;
  for (const test_support::RemoteVector &v : test_support::kRemoteVectors)
  {
    const std::uint32_t session = sessions.issue();
    TEST_ASSERT_EQUAL_UINT32(v.session, session);
    char out[2047] = {};
    const rc::Framed framed = rc::frame_req(test_support::kRemoteOwnIp, session, v.body, out, sizeof out, kPlainMax);
    TEST_ASSERT_TRUE(framed.fits);
    TEST_ASSERT_EQUAL_UINT(std::strlen(v.text), framed.len);
    TEST_ASSERT_EQUAL_MEMORY(v.text, out, framed.len + 1);
    TEST_ASSERT_EQUAL_UINT32(v.life_ms, rc::session_ms(v.body));
  }
}

// The session number skips 0 after the 32-bit wrap; a start of 0 counts as 1.
void test_remote_session_wraps_past_zero()
{
  rc::Sessions sessions(0xFFFFFFFFu);
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, sessions.issue());
  TEST_ASSERT_EQUAL_UINT32(1u, sessions.issue());
  rc::Sessions zero(0);
  TEST_ASSERT_EQUAL_UINT32(1u, zero.issue());
}

// The text limit: exactly plain_max fits, one byte more does not and reports its length; nullptr is no text.
void test_remote_frame_limit()
{
  char out[64] = {};
  const char *expected = "req:10.77.11.47:0000000a:x";
  const std::size_t len = std::strlen(expected);
  rc::Framed framed = rc::frame_req(test_support::kRemoteOwnIp, 10, "x", out, sizeof out, len);
  TEST_ASSERT_TRUE(framed.fits);
  TEST_ASSERT_EQUAL_STRING(expected, out);
  framed = rc::frame_req(test_support::kRemoteOwnIp, 10, "x", out, sizeof out, len - 1);
  TEST_ASSERT_FALSE(framed.fits);
  TEST_ASSERT_EQUAL_UINT(len, framed.len);
  // Cut by the buffer: never fits, the full length is reported.
  framed = rc::frame_req(test_support::kRemoteOwnIp, 10, "x", out, len, kPlainMax);
  TEST_ASSERT_FALSE(framed.fits);
  TEST_ASSERT_EQUAL_UINT(len, framed.len);
  framed = rc::frame_req(test_support::kRemoteOwnIp, 10, nullptr, out, sizeof out, kPlainMax);
  TEST_ASSERT_FALSE(framed.fits);
  TEST_ASSERT_EQUAL_UINT(0, framed.len);
}

// The constants the static engine needs for RemoteClu.
void test_remote_constants()
{
  TEST_ASSERT_EQUAL_INT(1, rc::kClass);
  TEST_ASSERT_EQUAL_INT(0, rc::kExecuteMethod);
  TEST_ASSERT_EQUAL_INT(0, rc::kOnNoResponse);
  TEST_ASSERT_EQUAL_STRING("error", rc::kErrorText);
  TEST_ASSERT_EQUAL_UINT32(410u, rc::session_ms("a:get(1)"));
  TEST_ASSERT_EQUAL_UINT32(10u, rc::session_ms(nullptr));
}

// The shared OnInit vectors: due once, 100 ms after the stamp, after SYSTEM.Init.
void test_on_init_vectors()
{
  co::OnInitGate gate;
  gate.reset();
  gate.arm(0);
  TEST_ASSERT_TRUE(gate.note_system_init());
  TEST_ASSERT_FALSE(gate.note_system_init());
  for (const test_support::OnInitVector &v : test_support::kOnInitVectors)
  {
    TEST_ASSERT_EQUAL_MESSAGE(v.runs, gate.take_due(v.now_ms), std::to_string(v.now_ms).c_str());
  }
}

// Without SYSTEM.Init OnInit never runs; a reset starts a new start with the stamp of arm(); the wrap is safe.
void test_on_init_needs_init_and_resets()
{
  co::OnInitGate gate;
  gate.arm(1000);
  TEST_ASSERT_FALSE(gate.take_due(5000));
  TEST_ASSERT_TRUE(gate.note_system_init());
  TEST_ASSERT_TRUE(gate.system_initialised());
  TEST_ASSERT_TRUE(gate.take_due(5000));
  gate.reset();
  TEST_ASSERT_FALSE(gate.system_initialised());
  gate.arm(0xFFFFFFF0u);
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFF0u, gate.armed_ms());
  gate.note_system_init();
  TEST_ASSERT_FALSE(gate.take_due(0x53u));
  TEST_ASSERT_TRUE(gate.take_due(0x54u));
  TEST_ASSERT_EQUAL_INT(0, co::kOnInitEvent);
  TEST_ASSERT_EQUAL_INT64(3456, co::kOnInitArg);
}

// The shared feature vectors through the fake host: reply and the value read afterwards, as Lua text.
void test_clu_feature_vectors()
{
  FakeCluHost host;
  for (const test_support::CluFeatureVector &v : test_support::kCluFeatureVectors)
  {
    const std::string what = std::to_string(v.feature) + " <- " + readable(v.arg);
    TEST_ASSERT_EQUAL_MESSAGE(v.reply_one, host.set(v.feature, v.arg), what.c_str());
    TEST_ASSERT_EQUAL_STRING_MESSAGE(readable(v.read).c_str(), readable(host.clu_feature(v.feature)).c_str(),
                                     what.c_str());
  }
}

// A new CLU object: State 1, the model defaults, the cells of other features 0; the cells written by the engine
// (e.g. VoltageFrequency 20, DefaultVoltageValue 21 set by OnInit) are read back through clu_feature.
void test_clu_new_object_features()
{
  FakeCluHost host;
  TEST_ASSERT_EQUAL_FLOAT(1.0, host.clu_feature(co::kStateIndex));
  TEST_ASSERT_EQUAL_FLOAT(1000.0, host.clu_feature(co::kClientsPollIntervalIndex));
  TEST_ASSERT_EQUAL_FLOAT(60.0, host.clu_feature(co::kClientsAliveTimeIndex));
  TEST_ASSERT_EQUAL_FLOAT(0.0, host.clu_feature(co::kBusVoltageIndex));
  TEST_ASSERT_EQUAL_FLOAT(0.5, host.clu_feature(co::kBusSensitivityIndex));
  TEST_ASSERT_EQUAL_FLOAT(25.0, host.clu_feature(co::kBusMaxIndex));
  TEST_ASSERT_EQUAL_FLOAT(23.0, host.clu_feature(co::kBusMinIndex));
  TEST_ASSERT_EQUAL_FLOAT(0.0, host.clu_feature(21));
  host.cells[20] = 50;
  host.cells[21] = 230;
  TEST_ASSERT_EQUAL_FLOAT(50.0, host.clu_feature(20));
  TEST_ASSERT_EQUAL_FLOAT(230.0, host.clu_feature(21));
  TEST_ASSERT_EQUAL_FLOAT(0.0, host.clu_feature(-1));
  TEST_ASSERT_EQUAL_FLOAT(0.0, host.clu_feature(co::kFeatureCount));
  TEST_ASSERT_EQUAL_FLOAT(0.0, co::feature_number(host.model, nullptr, 20));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::ReadKind::Unhandled),
                        static_cast<int>(co::read_model(host.model, 20).kind));
}

// Non-number model features: DiscoveryMode false, MeasurementKey nil until set (32 characters kept), the last send
// time nil; their setters reply nil.
void test_clu_text_and_nil_features()
{
  co::Model model;
  co::construct(model);
  co::Read read = co::read_model(model, co::kDiscoveryModeIndex);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::ReadKind::Bool), static_cast<int>(read.kind));
  TEST_ASSERT_FALSE(read.flag);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::ReadKind::Nil),
                        static_cast<int>(co::read_model(model, co::kMeasurementKeyIndex).kind));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::ReadKind::Nil),
                        static_cast<int>(co::read_model(model, co::kLastMeasurementSendTimeIndex).kind));
  co::Arg arg{};
  arg.text = "0123456789012345678901234567890123456789";
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::Reply::Nil),
                        static_cast<int>(co::write_model(model, co::kMeasurementKeyIndex, arg).reply));
  read = co::read_model(model, co::kMeasurementKeyIndex);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::ReadKind::Text), static_cast<int>(read.kind));
  TEST_ASSERT_EQUAL_STRING("01234567890123456789012345678901", read.text);
  // QoS compares only the low word (FUN_00097488).
  arg.integer = 0x100000001ll;
  const co::Write write = co::write_model(model, co::kQosIndex, arg);
  TEST_ASSERT_TRUE(write.cell);
  TEST_ASSERT_EQUAL_INT64(1, write.cell_value);
  TEST_ASSERT_EQUAL_UINT8(1, model.qos);
}

// Argument kinds of the setters and the method effects.
void test_clu_arg_kinds_and_methods()
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::ArgKind::Number), static_cast<int>(co::model_arg(15)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::ArgKind::Integer), static_cast<int>(co::model_arg(24)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::ArgKind::Integer), static_cast<int>(co::model_arg(33)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::ArgKind::Text), static_cast<int>(co::model_arg(34)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::ArgKind::None), static_cast<int>(co::model_arg(27)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::ArgKind::Unhandled), static_cast<int>(co::model_arg(21)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::Method::AddToLog), static_cast<int>(co::method(0)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::Method::ClearLog), static_cast<int>(co::method(1)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::Method::SetDateTime), static_cast<int>(co::method(2)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::Method::None), static_cast<int>(co::method(3)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::Method::None), static_cast<int>(co::method(-1)));
}

// A script load clears the model but keeps the bus first_read / out_of_range flags.
void test_clu_reset_keeps_bus_flags()
{
  co::Model model;
  co::construct(model);
  model.bus.first_read = true;
  model.bus.out_of_range = true;
  model.qos = 1;
  model.measurement_key[0] = 'k';
  co::reset(model);
  TEST_ASSERT_TRUE(model.bus.first_read);
  TEST_ASSERT_TRUE(model.bus.out_of_range);
  TEST_ASSERT_EQUAL_UINT8(0, model.qos);
  TEST_ASSERT_EQUAL_CHAR('\0', model.measurement_key[0]);
  TEST_ASSERT_EQUAL_UINT32(0u, model.poll.interval_ms);
}

// Status reads of the core (clu_status.h): uptime, IsLocalPower, firmware with its fallback, State from the flags
// (OK stays in the cell), the telnet levels, the zone and NTP texts, the date and LocalTime of the emulated clock
// (1970 + uptime before the first NTP point), and Absent for a plain cell and for Log.
void test_status_reads()
{
  namespace co = grenton::runtime::clu_object;
  co::Model model;
  co::construct(model);
  co::StatusInput in;
  in.has_uptime = true;
  in.uptime_s = 86400 + 3661;
  in.ntp_server = "pool.ntp.org";
  in.time_zone = 7;
  co::StatusValue v;
  co::read_status(model, 0, in, v);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::StatusKind::Int), static_cast<int>(v.kind));
  TEST_ASSERT_EQUAL_INT64(86400 + 3661, v.integer);
  co::read_status(model, 3, in, v);
  TEST_ASSERT_TRUE(v.kind == co::StatusKind::Bool && v.flag);
  co::read_status(model, 17, in, v);
  TEST_ASSERT_EQUAL_STRING(co::kFirmwareFallback, v.text);
  co::read_status(model, 2, in, v);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::StatusKind::Absent), static_cast<int>(v.kind));
  in.module_missing = true;
  co::read_status(model, 2, in, v);
  TEST_ASSERT_EQUAL_INT64(6, v.integer);
  co::read_status(model, 22, in, v);
  TEST_ASSERT_EQUAL_STRING("pool.ntp.org", v.text);
  co::read_status(model, 23, in, v);
  TEST_ASSERT_EQUAL_INT64(7, v.integer);
  co::read_status(model, 5, in, v);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::StatusKind::Text), static_cast<int>(v.kind));
  co::read_status(model, 15, in, v);
  TEST_ASSERT_TRUE(v.kind == co::StatusKind::Number && v.number == 1000.0);
  co::read_status(model, 20, in, v);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::StatusKind::Absent), static_cast<int>(v.kind));
  co::read_status(model, co::kLogIndex, in, v);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::StatusKind::Absent), static_cast<int>(v.kind));
  in.has_uptime = false;
  co::read_status(model, 5, in, v);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(co::StatusKind::Absent), static_cast<int>(v.kind));
}

// The CLU timer (clu_timer.h): the first tick polls (countdown 0) and measures nothing yet; the 10th tick measures
// 24 V (a change from the first read 0: OnBusVoltageChange, then Rise; a return into the range adds InRange after
// the direction); the NTP point after 600
// ticks takes a valid system time; the time check fires only for a jump of more than 60 s after its baseline.
void test_timer_ticks()
{
  namespace co = grenton::runtime::clu_object;
  co::Model model;
  co::construct(model);
  model.bus.first_read = true;
  co::TimerState timer;
  co::timer_construct(timer);
  co::TickClock clock{true, 0, 10};
  co::TickResult r = co::timer_tick(timer, model, clock);
  TEST_ASSERT_TRUE(r.poll);
  TEST_ASSERT_FALSE(r.bus.change);
  int measured = -1;
  for (int i = 2; i <= 12 && measured < 0; ++i)
  {
    r = co::timer_tick(timer, model, clock);
    measured = r.bus.change ? i : -1;
  }
  TEST_ASSERT_EQUAL_INT(10, measured);
  int events[3];
  TEST_ASSERT_EQUAL_INT(2, co::bus_event_list(r.bus, events));
  TEST_ASSERT_EQUAL_INT(co::kOnBusVoltageChange, events[0]);
  TEST_ASSERT_EQUAL_INT(co::kOnBusVoltageRise, events[1]);
  clu_objects::clu::BusEvents back;
  back.change = true;
  back.lower = true;
  back.in_range = true;
  TEST_ASSERT_EQUAL_INT(3, co::bus_event_list(back, events));
  TEST_ASSERT_EQUAL_INT(co::kOnBusVoltageLower, events[1]);
  TEST_ASSERT_EQUAL_INT(co::kOnBusVoltageInRange, events[2]);
  clock.epoch = 1700000000;
  for (int i = 0; i < 600 && !timer.clock_synced; ++i)
  {
    co::timer_tick(timer, model, clock);
  }
  TEST_ASSERT_TRUE(timer.clock_synced);
  std::int64_t prev = 0;
  TEST_ASSERT_FALSE(co::time_changed(1000, prev));
  TEST_ASSERT_FALSE(co::time_changed(1060, prev));
  TEST_ASSERT_TRUE(co::time_changed(1121, prev));
}

// UsedSpace of the Storage core (storage_space.h): the empty store over the 64 KB budget is 0 percent, a full budget
// 100, no budget 0; a box takes both BAIs, its key with the NUL and its value.
void test_storage_space()
{
  namespace sp = grenton::runtime::storage_space;
  TEST_ASSERT_EQUAL_UINT32(0, sp::used_space_percent(sp::kEmptyStoreBytes, 64u * 1024u));
  TEST_ASSERT_EQUAL_UINT32(100, sp::used_space_percent(64u * 1024u, 64u * 1024u));
  TEST_ASSERT_EQUAL_UINT32(0, sp::used_space_percent(100, 0));
  TEST_ASSERT_EQUAL_size_t(8 + 3 + 1 + 5, sp::box_bytes(3, 5));
  TEST_ASSERT_EQUAL_STRING("{}", sp::kNoKeys);
}

// SetDateTime (Z-12): the wall-clock written like unix time read in the panel zone; in UTC the same number.
void test_local_wall_to_utc()
{
  setenv("TZ", "UTC0", 1);
  tzset();
  std::int64_t utc = 0;
  TEST_ASSERT_TRUE(clu_objects::clu::local_wall_to_utc(1700000000.0, utc));
  TEST_ASSERT_EQUAL_INT64(1700000000, utc);
  setenv("TZ", "CET-1", 1);
  tzset();
  TEST_ASSERT_TRUE(clu_objects::clu::local_wall_to_utc(1700000000.0, utc));
  TEST_ASSERT_EQUAL_INT64(1700000000 - 3600, utc);
  setenv("TZ", "UTC0", 1);
  tzset();
}

// Runs the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_remote_vectors_text_and_life);
  RUN_TEST(test_remote_session_wraps_past_zero);
  RUN_TEST(test_remote_frame_limit);
  RUN_TEST(test_remote_constants);
  RUN_TEST(test_on_init_vectors);
  RUN_TEST(test_on_init_needs_init_and_resets);
  RUN_TEST(test_clu_feature_vectors);
  RUN_TEST(test_clu_new_object_features);
  RUN_TEST(test_clu_text_and_nil_features);
  RUN_TEST(test_clu_arg_kinds_and_methods);
  RUN_TEST(test_clu_reset_keeps_bus_flags);
  RUN_TEST(test_status_reads);
  RUN_TEST(test_timer_ticks);
  RUN_TEST(test_storage_space);
  RUN_TEST(test_local_wall_to_utc);
  return UNITY_END();
}

// Purpose: host tests of the MQTT port mirror and the kc868-compatible temperatures (lib/plugins/mqtt_model
// mirror.h, docs/clu-plugins.md 12.7), run on the PC: pio test -e native.  Covers which ports each switch
// mirrors (never a 1-Wire sensor), the payload per port type (rounding of volts), the port names and the topics
// under the one prefix (<prefix>/in|out/<port>, <prefix>/temp/<rom>), the no-duplicate rule, the publish triggers
// (change, connect / Lua load reset, a port owned by an output channel), the slot count and layout, and the
// temperature topic, payload, sensor validity and period.
#include <unity.h>

#include <ArduinoJson.h>

#include <cstdio>
#include <cstring>

#include "channel_binding.h"
#include "grenton_devices.h"
#include "mirror.h"
#include "mqtt_config.h"
#include "mqtt_payload.h"
#include "mqtt_runtime.h"
#include "mqtt_text.h"

using namespace mqtt_model;
using grenton::devices::List;
using grenton::devices::Outputs;

void setUp() {}
void tearDown() {}

namespace
{

constexpr MirrorSwitches kOutputs{true, false};
constexpr MirrorSwitches kInputs{false, true};
constexpr MirrorSwitches kBoth{true, true};
constexpr MirrorSwitches kNone{false, false};
constexpr double kSupply = 24.0;

// Output state of the tests: IO_MODULE_DIN_8 (SN 100000003), ANALOG_DIN (100), DIGITAL_INPUT_MINI_FM (200), a
// 1-Wire sensor on the ANALOG_DIN (300), the SmartPanel (400).
Outputs s_out;

// Appends a module of `type` with `sn` and `hub` to `list`.
grenton::devices::Module &add(List &list, const char *type, uint32_t sn, uint32_t hub = 0)
{
  grenton::devices::Module *module = grenton::devices::append_module(list, type);
  TEST_ASSERT_NOT_NULL(module);
  module->sn = sn;
  module->hub = hub;
  return *module;
}

// Sets the binding of port `p` of `module` to `target`.
void bind(grenton::devices::Module &module, uint8_t p, const char *target)
{
  std::snprintf(module.target[p], sizeof module.target[p], "%s", target);
}

// Builds s_out from the five modules above; `bind_supply` gives ain6 of the ANALOG_DIN a binding.  With `bound` the
// IO_MODULE_DIN_8 has dout0 on "rel/k1" and din0 on "din/di1" (the KC868-A8 relay K1 and input DI1), the
// DIGITAL_INPUT_MINI_FM din0 on "esp32/gpio13" and the 1-Wire sensor its "onewire/<rom>" binding.
void build(bool bind_supply = false, bool bound = false)
{
  List list;
  grenton::devices::Module &din8 = add(list, "IO_MODULE_DIN_8", 100000003u);
  grenton::devices::Module &analog = add(list, "ANALOG_DIN", 100);
  if (bind_supply)
  {
    bind(analog, 6, "mqtt/supply");
  }
  grenton::devices::Module &mini = add(list, "DIGITAL_INPUT_MINI_FM", 200);
  grenton::devices::Module &one_wire = add(list, "ONE_WIRE", 300, 100);
  add(list, "SMART_PANEL_FM_4", 400);
  if (bound)
  {
    bind(din8, 0, "rel/k1");
    bind(din8, 8, "din/di1");
    bind(mini, 0, "esp32/gpio13");
    bind(one_wire, 0, "onewire/28b4c73bb222074a");
  }
  s_out = Outputs{};
  TEST_ASSERT_TRUE(grenton::devices::refresh_outputs(list, s_out));
}

// Name of port `p` of module `m` of s_out; "" when mirror_port_name() refuses it.
const char *name_of(uint8_t m, uint8_t p)
{
  static char buf[kMirrorNameMax + 1];
  if (!mirror_port_name(s_out.modules, s_out.count, m, p, buf, sizeof buf))
  {
    buf[0] = '\0';
  }
  return buf;
}

// Payload of port `p` of module `m` under both switches; "" when nothing is published.
const char *payload_of(uint8_t m, uint8_t p)
{
  static char buf[32];
  buf[0] = '\0';
  const MirrorKind kind = mirror_kind(s_out.modules[m], p, kBoth);
  int32_t scaled = 0;
  if (mirror_value(s_out.modules[m], p, kind, kSupply, scaled))
  {
    TEST_ASSERT_TRUE(mirror_payload(kind, scaled, buf, sizeof buf));
  }
  return buf;
}

} // namespace

// Outputs switch: DOUT and AnalogOUT only; inputs switch: DIN, AnalogIN, supply voltage; never a 1-Wire sensor
// (ONEW_SENSOR, the temperature family) or the SmartPanel sensors.
void test_mirror_kind_per_switch()
{
  build();
  const auto &din8 = s_out.modules[0];
  const auto &analog = s_out.modules[1];
  TEST_ASSERT_TRUE(mirror_kind(din8, 0, kOutputs) == MirrorKind::Binary);  // dout0
  TEST_ASSERT_TRUE(mirror_kind(din8, 0, kInputs) == MirrorKind::None);
  TEST_ASSERT_TRUE(mirror_kind(din8, 8, kInputs) == MirrorKind::Binary);   // din0
  TEST_ASSERT_TRUE(mirror_kind(din8, 8, kOutputs) == MirrorKind::None);
  TEST_ASSERT_TRUE(mirror_kind(din8, 16, kInputs) == MirrorKind::Volts);   // voltage
  TEST_ASSERT_TRUE(mirror_kind(din8, 16, kOutputs) == MirrorKind::None);
  TEST_ASSERT_TRUE(mirror_kind(analog, 0, kInputs) == MirrorKind::Volts);  // ain0
  TEST_ASSERT_TRUE(mirror_kind(analog, 7, kOutputs) == MirrorKind::Volts); // aout0
  TEST_ASSERT_TRUE(mirror_kind(analog, 7, kInputs) == MirrorKind::None);
  TEST_ASSERT_TRUE(mirror_kind(s_out.modules[3], 0, kInputs) == MirrorKind::None);
  TEST_ASSERT_TRUE(mirror_kind(s_out.modules[3], 0, kBoth) == MirrorKind::None);
  TEST_ASSERT_TRUE(mirror_kind(s_out.modules[4], 0, kBoth) == MirrorKind::None); // panel temp
  TEST_ASSERT_TRUE(mirror_kind(s_out.modules[4], 1, kBoth) == MirrorKind::None); // panel light
  TEST_ASSERT_TRUE(mirror_kind(din8, 17, kBoth) == MirrorKind::None);
  TEST_ASSERT_TRUE(mirror_kind(din8, 0, kNone) == MirrorKind::None);
}

// Payload per type: DOUT / DIN "0" / "1"; AnalogOUT and AnalogIN volts with 2 decimals; supply voltage 24.00; a
// reported 1-Wire sensor publishes nothing as a port.
void test_mirror_payload_per_type()
{
  build();
  s_out.modules[0].value[3] = 1;
  TEST_ASSERT_EQUAL_STRING("1", payload_of(0, 3));
  TEST_ASSERT_EQUAL_STRING("0", payload_of(0, 4));
  s_out.modules[0].value[9] = 1;
  TEST_ASSERT_EQUAL_STRING("1", payload_of(0, 9));
  TEST_ASSERT_EQUAL_STRING("24.00", payload_of(0, 16));
  TEST_ASSERT_EQUAL_STRING("24.00", payload_of(2, 2));
  s_out.modules[1].level[8] = 7.5;
  TEST_ASSERT_EQUAL_STRING("7.50", payload_of(1, 8));
  grenton::devices::set_value_reported(s_out, 100, 1, true);
  grenton::devices::set_value_level(s_out, 100, 1, 3.333);
  TEST_ASSERT_EQUAL_STRING("3.33", payload_of(1, 1));
  grenton::devices::set_value_reported(s_out, 300, 0, true);
  grenton::devices::set_value_level(s_out, 300, 0, 21.74);
  TEST_ASSERT_EQUAL_STRING("", payload_of(3, 0));
}

// Rounding half away from zero at the payload precision; -0 is written without a sign.
void test_mirror_rounding()
{
  char buf[16];
  TEST_ASSERT_EQUAL_INT32(13, mirror_scale(MirrorKind::Volts, 0.125));
  TEST_ASSERT_EQUAL_INT32(-13, mirror_scale(MirrorKind::Volts, -0.125));
  TEST_ASSERT_EQUAL_INT32(0, mirror_scale(MirrorKind::Volts, -0.004));
  TEST_ASSERT_EQUAL_INT32(1, mirror_scale(MirrorKind::Binary, 5.0));
  TEST_ASSERT_EQUAL_INT32(0, mirror_scale(MirrorKind::None, 5.0));
  TEST_ASSERT_TRUE(mirror_payload(MirrorKind::Volts, 0, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("0.00", buf);
  TEST_ASSERT_TRUE(mirror_payload(MirrorKind::Volts, -25, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("-0.25", buf);
  TEST_ASSERT_TRUE(mirror_payload(MirrorKind::Volts, 1000, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("10.00", buf);
  TEST_ASSERT_FALSE(mirror_payload(MirrorKind::Volts, 1000, buf, 5));
  TEST_ASSERT_EQUAL_STRING("", buf);
  TEST_ASSERT_TRUE(mirror_payload(MirrorKind::Volts, 1000, buf, 6));
  TEST_ASSERT_FALSE(mirror_payload(MirrorKind::None, 1, buf, sizeof buf));
}

// A value input without a report publishes nothing (also after a timeout); the supply AnalogIN of an unbound
// ANALOG_DIN shows the fixed 24.00, a bound one its reported value.
void test_mirror_value_needs_report()
{
  build();
  TEST_ASSERT_EQUAL_STRING("", payload_of(1, 0));
  TEST_ASSERT_EQUAL_STRING("", payload_of(3, 0));
  TEST_ASSERT_EQUAL_STRING("24.00", payload_of(1, 6));
  grenton::devices::set_value_reported(s_out, 100, 0, true);
  TEST_ASSERT_EQUAL_STRING("0.00", payload_of(1, 0));
  grenton::devices::set_value_reported(s_out, 100, 0, false);
  TEST_ASSERT_EQUAL_STRING("", payload_of(1, 0));
  build(true);
  TEST_ASSERT_EQUAL_STRING("", payload_of(1, 6));
  grenton::devices::set_value_reported(s_out, 100, 6, true);
  grenton::devices::set_value_level(s_out, 100, 6, 23.5);
  TEST_ASSERT_EQUAL_STRING("23.50", payload_of(1, 6));
}

// No value for kind None, and none for a value too large for the scaled payload (above 2e7 in volts); just below
// it still publishes.
void test_mirror_value_kind_none_and_too_large()
{
  build();
  int32_t scaled = 7;
  TEST_ASSERT_FALSE(mirror_value(s_out.modules[0], 0, MirrorKind::None, kSupply, scaled));
  TEST_ASSERT_EQUAL_INT32(7, scaled);
  s_out.modules[1].level[7] = 2.0e7 + 1.0; // aout0
  TEST_ASSERT_EQUAL_STRING("", payload_of(1, 7));
  s_out.modules[1].level[7] = 2.0e7;
  TEST_ASSERT_EQUAL_STRING("20000000.00", payload_of(1, 7));
}

// Mirror topics under the one prefix (operator 2026-10-19): <prefix>/out/<port>, <prefix>/in/<port>; the buffer
// limit; the longest prefix (64) with the longest name still fits a channel topic (96).
void test_mirror_topic()
{
  char topic[96];
  TEST_ASSERT_TRUE(mirror_topic(topic, sizeof topic, "/kc868", true, "K1"));
  TEST_ASSERT_EQUAL_STRING("/kc868/out/K1", topic);
  TEST_ASSERT_TRUE(mirror_topic(topic, sizeof topic, "/kc868", false, "DI1"));
  TEST_ASSERT_EQUAL_STRING("/kc868/in/DI1", topic);
  TEST_ASSERT_TRUE(mirror_topic(topic, 14, "/kc868", true, "K1")); // 13 characters
  TEST_ASSERT_FALSE(mirror_topic(topic, 13, "/kc868", true, "K1"));
  TEST_ASSERT_EQUAL_STRING("", topic);
  TEST_ASSERT_FALSE(mirror_topic(topic, sizeof topic, nullptr, true, "K1"));
  TEST_ASSERT_FALSE(mirror_topic(topic, sizeof topic, "/kc868", true, nullptr));
  TEST_ASSERT_FALSE(mirror_topic(nullptr, 0, "/kc868", true, "K1"));
  char prefix[65];
  std::memset(prefix, 'p', 64);
  prefix[64] = '\0';
  char name[kMirrorNameMax + 1];
  std::memset(name, 'N', kMirrorNameMax);
  name[kMirrorNameMax] = '\0';
  char longest[97];
  TEST_ASSERT_TRUE(mirror_topic(longest, sizeof longest, prefix, true, name));
  TEST_ASSERT_TRUE(std::strlen(longest) <= 96);
}

// Port names: the bound channel upper-case (K1, DI1, GPIO13), "<SN>_<PORT ID>" without a binding, and the SN form for
// every port of one family that shares a channel name (the other family may use the same name).
void test_mirror_port_name()
{
  build(false, true);
  TEST_ASSERT_EQUAL_STRING("K1", name_of(0, 0));
  TEST_ASSERT_EQUAL_STRING("DI1", name_of(0, 8));
  TEST_ASSERT_EQUAL_STRING("GPIO13", name_of(2, 0));
  TEST_ASSERT_EQUAL_STRING("100000003_DOUT1", name_of(0, 1));
  TEST_ASSERT_EQUAL_STRING("100000003_VOLTAGE", name_of(0, 16));
  TEST_ASSERT_EQUAL_STRING("100_AOUT0", name_of(1, 7));
  TEST_ASSERT_TRUE(mirror_output(s_out.modules[0], 0));
  TEST_ASSERT_FALSE(mirror_output(s_out.modules[0], 8));
  TEST_ASSERT_TRUE(mirror_output(s_out.modules[1], 7));
  TEST_ASSERT_FALSE(mirror_output(s_out.modules[1], 0));
  TEST_ASSERT_FALSE(mirror_output(s_out.modules[0], 200));
  // The same channel name in the other family keeps both names.
  std::snprintf(s_out.modules[0].target[2], sizeof s_out.modules[0].target[2], "%s", "pcf/di1");
  TEST_ASSERT_EQUAL_STRING("DI1", name_of(0, 2));
  TEST_ASSERT_EQUAL_STRING("DI1", name_of(0, 8));
  // A second input named DI1 (another expander) gives both inputs the SN form.
  std::snprintf(s_out.modules[2].target[1], sizeof s_out.modules[2].target[1], "%s", "pcf/di1");
  TEST_ASSERT_EQUAL_STRING("100000003_DIN0", name_of(0, 8));
  TEST_ASSERT_EQUAL_STRING("200_DIN1", name_of(2, 1));
  TEST_ASSERT_EQUAL_STRING("DI1", name_of(0, 2));
  // A 1-Wire sensor is not mirrored, so its binding never takes a name from a port.
  std::snprintf(s_out.modules[3].target[0], sizeof s_out.modules[3].target[0], "%s", "x/gpio13");
  TEST_ASSERT_EQUAL_STRING("GPIO13", name_of(2, 0));
  // A channel part longer than the name, an empty one and a target without '/' fall back to the SN form.
  std::snprintf(s_out.modules[0].target[3], sizeof s_out.modules[0].target[3], "%s", "p/abcdefghijklmnopqrstuvwxy");
  TEST_ASSERT_EQUAL_STRING("100000003_DOUT3", name_of(0, 3));
  std::snprintf(s_out.modules[0].target[3], sizeof s_out.modules[0].target[3], "%s", "p/abcdefghijklmnopqrstuvwx");
  TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJKLMNOPQRSTUVWX", name_of(0, 3));
  std::snprintf(s_out.modules[0].target[3], sizeof s_out.modules[0].target[3], "%s", "p/");
  TEST_ASSERT_EQUAL_STRING("100000003_DOUT3", name_of(0, 3));
  std::snprintf(s_out.modules[0].target[3], sizeof s_out.modules[0].target[3], "%s", "k4");
  TEST_ASSERT_EQUAL_STRING("100000003_DOUT3", name_of(0, 3));
  // Out of range and a buffer too small.
  TEST_ASSERT_EQUAL_STRING("", name_of(0, 17));
  TEST_ASSERT_EQUAL_STRING("", name_of(9, 0));
  char small[3];
  TEST_ASSERT_TRUE(mirror_port_name(s_out.modules, s_out.count, 0, 0, small, sizeof small)); // "K1" + NUL fits 3
  TEST_ASSERT_EQUAL_STRING("K1", small);
  TEST_ASSERT_FALSE(mirror_port_name(s_out.modules, s_out.count, 0, 0, small, 2));
  TEST_ASSERT_FALSE(mirror_port_name(s_out.modules, s_out.count, 0, 1, small, 0));
  TEST_ASSERT_FALSE(mirror_port_name(s_out.modules, s_out.count, 0, 1, small, sizeof small));
  TEST_ASSERT_EQUAL_STRING("", small);
  TEST_ASSERT_FALSE(mirror_port_name(nullptr, 0, 0, 0, small, sizeof small));
}

// No duplicates (operator 2026-10-19): under both switches every mirrored port has a topic of its own, none is a
// 1-Wire sensor, and the 1-Wire sensor appears only as <prefix>/temp/<rom>.
void test_mirror_no_duplicates()
{
  build(false, true);
  char topics[40][97];
  std::size_t n = 0;
  for (uint8_t m = 0; m < s_out.count; ++m)
  {
    for (uint8_t p = 0; p < s_out.modules[m].port_count; ++p)
    {
      if (mirror_kind(s_out.modules[m], p, kBoth) == MirrorKind::None)
      {
        continue;
      }
      TEST_ASSERT_NOT_EQUAL(3, m); // the ONE_WIRE module
      TEST_ASSERT_TRUE(n < 40);
      TEST_ASSERT_TRUE(mirror_topic(topics[n], sizeof topics[n], "/kc868", mirror_output(s_out.modules[m], p),
                                    name_of(m, p)));
      for (std::size_t i = 0; i < n; ++i)
      {
        TEST_ASSERT_TRUE_MESSAGE(std::strcmp(topics[i], topics[n]) != 0, topics[n]);
      }
      ++n;
    }
  }
  TEST_ASSERT_EQUAL_UINT(mirror_count(s_out.modules, s_out.count, kBoth), n);
  char temp[97];
  TEST_ASSERT_TRUE(temps_topic(temp, sizeof temp, "/kc868", "28b4c73bb222074a"));
  for (std::size_t i = 0; i < n; ++i)
  {
    TEST_ASSERT_TRUE(std::strncmp(topics[i], "/kc868/temp/", 12) != 0);
  }
  TEST_ASSERT_EQUAL_STRING("/kc868/out/K1", topics[0]);
}

// Publish triggers: first time, change only, nothing for an equal value, everything once more after a reset
// (connect, Lua load), never for a port its output channel publishes.
void test_mirror_triggers()
{
  MirrorSlot slots[2];
  TEST_ASSERT_TRUE(mirror_due(slots[0], 0, false));
  mirror_sent(slots[0], 0);
  TEST_ASSERT_FALSE(mirror_due(slots[0], 0, false));
  TEST_ASSERT_TRUE(mirror_due(slots[0], 1, false));
  mirror_sent(slots[0], 1);
  TEST_ASSERT_FALSE(mirror_due(slots[0], 1, false));
  mirror_sent(slots[1], 5);
  mirror_reset(slots, 2);
  TEST_ASSERT_TRUE(mirror_due(slots[0], 1, false));
  TEST_ASSERT_TRUE(mirror_due(slots[1], 5, false));
  mirror_sent(slots[0], 1);
  mirror_reset(slots, 2);
  mirror_reset(slots, 2);
  TEST_ASSERT_TRUE(mirror_due(slots[0], 1, false));
  TEST_ASSERT_FALSE(mirror_due(slots[0], 1, true));
  TEST_ASSERT_FALSE(mirror_due(MirrorSlot{}, 7, true));
  TEST_ASSERT_EQUAL_UINT(8, sizeof(MirrorSlot));
}

// Slot count per switch: outputs 8 DOUT + 4 AnalogOUT; inputs 8 DIN + voltage, 7 AnalogIN, 2 DIN + voltage (the 1-Wire
// sensor is not a mirrored port).
void test_mirror_count()
{
  build();
  TEST_ASSERT_EQUAL_UINT(12, mirror_count(s_out.modules, s_out.count, kOutputs));
  TEST_ASSERT_EQUAL_UINT(19, mirror_count(s_out.modules, s_out.count, kInputs));
  TEST_ASSERT_EQUAL_UINT(31, mirror_count(s_out.modules, s_out.count, kBoth));
  TEST_ASSERT_EQUAL_UINT(0, mirror_count(s_out.modules, s_out.count, kNone));
  TEST_ASSERT_EQUAL_UINT(0, mirror_count(nullptr, 0, kBoth));
}

// Layout signature: equal for the same list and switches, different for another switch, another module or another
// binding (the port names follow the bindings).
void test_mirror_layout()
{
  build();
  const uint32_t a = mirror_layout(s_out.modules, s_out.count, kBoth);
  TEST_ASSERT_EQUAL_UINT32(a, mirror_layout(s_out.modules, s_out.count, kBoth));
  TEST_ASSERT_NOT_EQUAL(a, mirror_layout(s_out.modules, s_out.count, kInputs));
  s_out.modules[0].value[0] = 1; // a value is not part of the layout
  TEST_ASSERT_EQUAL_UINT32(a, mirror_layout(s_out.modules, s_out.count, kBoth));
  std::snprintf(s_out.modules[0].target[0], sizeof s_out.modules[0].target[0], "%s", "rel/k1");
  const uint32_t b = mirror_layout(s_out.modules, s_out.count, kBoth);
  TEST_ASSERT_NOT_EQUAL(a, b);
  s_out.modules[2].sn = 201;
  TEST_ASSERT_NOT_EQUAL(b, mirror_layout(s_out.modules, s_out.count, kBoth));
}

// Temperature topic <prefix>/temp/<rom> (operator 2026-10-19): 16 lower-case hex digits only; too long for the
// buffer is refused; the longest prefix (64) still fits a channel topic (96).
void test_temps_topic()
{
  char topic[96];
  TEST_ASSERT_TRUE(temps_topic(topic, sizeof topic, "/kc868", "28b4c73bb222074a"));
  TEST_ASSERT_EQUAL_STRING("/kc868/temp/28b4c73bb222074a", topic);
  TEST_ASSERT_FALSE(temps_topic(topic, sizeof topic, "/kc868", "28B4C73BB222074A"));
  TEST_ASSERT_EQUAL_STRING("", topic);
  TEST_ASSERT_FALSE(temps_topic(topic, sizeof topic, "/kc868", "28b4c73bb222074"));
  TEST_ASSERT_FALSE(temps_topic(topic, sizeof topic, "/kc868", "28b4c73bb222074a0"));
  TEST_ASSERT_FALSE(temps_topic(topic, sizeof topic, "/kc868", nullptr));
  TEST_ASSERT_FALSE(temps_topic(topic, sizeof topic, nullptr, "28b4c73bb222074a"));
  TEST_ASSERT_FALSE(temps_topic(topic, 28, "/kc868", "28b4c73bb222074a"));
  TEST_ASSERT_TRUE(temps_topic(topic, 29, "/kc868", "28b4c73bb222074a"));
  char prefix[65];
  std::memset(prefix, 'b', 64);
  prefix[64] = '\0';
  TEST_ASSERT_TRUE(temps_topic(topic, sizeof topic, prefix, "28b4c73bb222074a"));
  TEST_ASSERT_EQUAL_UINT(64 + 6 + 16, std::strlen(topic));
}

// Temperature payload {"temp":21.7} with one decimal, negatives and zero.
void test_temps_payload()
{
  char out[32];
  TEST_ASSERT_TRUE(temps_payload(217, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("{\"temp\":21.7}", out);
  TEST_ASSERT_TRUE(temps_payload(-5, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("{\"temp\":-0.5}", out);
  TEST_ASSERT_TRUE(temps_payload(0, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("{\"temp\":0.0}", out);
  TEST_ASSERT_TRUE(temps_payload(-550, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("{\"temp\":-55.0}", out);
  TEST_ASSERT_FALSE(temps_payload(217, out, 13));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_TRUE(temps_payload(217, out, 14));
}

// Only valid, connected sensors.
void test_temps_sensor_valid()
{
  TEST_ASSERT_TRUE(temps_sensor_valid(true, true, false));
  TEST_ASSERT_FALSE(temps_sensor_valid(false, true, false));
  TEST_ASSERT_FALSE(temps_sensor_valid(true, false, false));
  TEST_ASSERT_FALSE(temps_sensor_valid(true, true, true));
}

// Period: a round right after each connect, then every period (boundary: period - 1 ms no, period yes), also
// across the wrap of the ms counter.
void test_temps_period()
{
  TempsTimer t;
  TEST_ASSERT_TRUE(temps_round_due(t, 5, 60));
  temps_round_started(t, 1000);
  TEST_ASSERT_FALSE(temps_round_due(t, 1000 + 59999, 60));
  TEST_ASSERT_TRUE(temps_round_due(t, 1000 + 60000, 60));
  temps_round_started(t, 61000);
  temps_connected(t);
  TEST_ASSERT_TRUE(temps_round_due(t, 61001, 60));
  temps_round_started(t, 0xFFFFF000u);
  TEST_ASSERT_FALSE(temps_round_due(t, 0x00001000u, 10));
  TEST_ASSERT_TRUE(temps_round_due(t, 0xFFFFF000u + 10000u, 10));
  TEST_ASSERT_TRUE(temps_round_due(t, 0xFFFFF000u + 3600000u, 3600));
}

// Runs every test of the mirror and the temperatures.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_mirror_kind_per_switch);
  RUN_TEST(test_mirror_payload_per_type);
  RUN_TEST(test_mirror_rounding);
  RUN_TEST(test_mirror_value_needs_report);
  RUN_TEST(test_mirror_value_kind_none_and_too_large);
  RUN_TEST(test_mirror_topic);
  RUN_TEST(test_mirror_port_name);
  RUN_TEST(test_mirror_no_duplicates);
  RUN_TEST(test_mirror_triggers);
  RUN_TEST(test_mirror_count);
  RUN_TEST(test_mirror_layout);
  RUN_TEST(test_temps_topic);
  RUN_TEST(test_temps_payload);
  RUN_TEST(test_temps_sensor_valid);
  RUN_TEST(test_temps_period);
  return UNITY_END();
}

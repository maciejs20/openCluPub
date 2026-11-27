// Native tests of the plugin areas of the fault evaluation (lib/diag/diag_faults fault_eval_bus.cpp, evaluate_bus,
// rose_within, TextPool): every code of the areas plugin, mqtt, onewire, rs485 and modbus on and off with its source,
// the unions with the 1.21.0 /health/ready inputs, the feature and "switched on" gates, Names extra as a rest count,
// the RS485 counter rise window and the source text copies.
// Run: bash .claude/skills/openclu-coding/test.sh test_fault_eval_bus
#include <unity.h>

#include <functional>
#include <string>
#include <vector>

#include "fault_catalog.h"
#include "fault_eval.h"

using faults::PluginInputs;

namespace
{

// Sink that records "code|source" of every instance and "code+n" of every rest count.
class Collect final : public faults::Sink
{
public:
  std::vector<std::string> got;
  // Records one instance.
  void add(uint8_t code, const char *source) override
  {
    got.push_back(std::string(faults::kFull[code].code) + "|" + source);
  }
  // Records a rest count.
  void more(uint8_t code, uint16_t n) override
  {
    got.push_back(std::string(faults::kFull[code].code) + "+" + std::to_string(n));
  }
};

// Healthy plugins of an image with every plugin feature, MQTT switched on and connected, 1-Wire on.
PluginInputs healthy()
{
  PluginInputs p;
  p.present = true;
  p.plugin.adc_value = true;
  p.plugin.expanders = true;
  p.mqtt.present = p.mqtt.enabled = true;
  p.mqtt_present = true;
  p.onewire.present = p.onewire.enabled = true;
  p.onewire_present = true;
  p.rs485.present = true;
  p.rs485.count = 1;
  p.rs485.bus[0].id = "rs485-1";
  p.modbus.present = true;
  return p;
}

// The instances of `p`.
std::vector<std::string> run(const PluginInputs &p)
{
  Collect s;
  faults::evaluate_bus(p, s);
  return s.got;
}

// One case: the single instance the setter must give.
struct Case
{
  const char *want;
  std::function<void(PluginInputs &)> set;
};

// Every code with the change of healthy plugins that turns it on (catalogue order).
const std::vector<Case> &cases()
{
  static const std::vector<Case> k = {
    { "plugin.esp32Config|esp32", [](PluginInputs &p) { p.plugin.esp32_config_failed = true; } },
    { "plugin.fileRejected|relay", [](PluginInputs &p) { p.plugin.files_rejected.add("relay"); } },
    { "plugin.boardDefaults|board", [](PluginInputs &p) { p.plugin.board_defaults = true; } },
    { "plugin.channelUnavailable|esp32", [](PluginInputs &p) { p.plugin.channels_unavailable = 1; } },
    { "plugin.adcCalFailed|esp32", [](PluginInputs &p) { p.plugin.adc_errors = 1; } },
    { "plugin.bindingInvalid|12:din0", [](PluginInputs &p) { p.plugin.binding_invalid.add("12:din0"); } },
    { "plugin.rangeMismatch|12:ain1", [](PluginInputs &p) { p.plugin.range_mismatch.add("12:ain1"); } },
    { "plugin.samplerLate|cluplug", [](PluginInputs &p) { p.plugin.sampler_missed = 1; } },
    { "plugin.pinConflict|GPIO5", [](PluginInputs &p) { p.plugin.pin_conflict.add("GPIO5"); } },
    { "plugin.expanderNoMemory|expanders", [](PluginInputs &p) { p.plugin.expander_no_memory = true; } },
    { "plugin.expanderNoAck|pcf1", [](PluginInputs &p) { p.plugin.expander_no_ack.add("pcf1"); } },
    { "plugin.expanderOff|pcf2", [](PluginInputs &p) { p.plugin.expander_off.add("pcf2"); } },
    { "plugin.i2cBusFailed|i2c1", [](PluginInputs &p) { p.plugin.i2c_failed.add("i2c1"); } },
    { "plugin.esp32NoMemory|esp32", [](PluginInputs &p) { p.plugin.esp32_no_memory = true; } },
    { "plugin.configCopyNoMemory|modbus", [](PluginInputs &p) { p.plugin.config_copy_no_memory.add("modbus"); } },
    { "plugin.taskFailed|cluio", [](PluginInputs &p) { p.plugin.task_failed.add("cluio"); } },
    { "mqtt.settingsInvalid|mqtt", [](PluginInputs &p) { p.mqtt.settings_valid = false; } },
    { "mqtt.noBroker|mqtt", [](PluginInputs &p) { p.mqtt.connected = false; } },
    { "mqtt.flapping|mqtt", [](PluginInputs &p) { p.mqtt.flapping = true; } },
    { "mqtt.mirrorNoMemory|mqtt", [](PluginInputs &p) { p.mqtt.mirror_no_memory = true; } },
    { "mqtt.tlsInsecure|mqtt", [](PluginInputs &p) { p.mqtt.tls_insecure = true; } },
    { "mqtt.channelsConfig|mqtt", [](PluginInputs &p) { p.mqtt.channels_config_failed = true; } },
    { "mqtt.channelsNoData|mqtt", [](PluginInputs &p) { p.mqtt.no_data = 1; } },
    { "mqtt.fieldMissing|Salon", [](PluginInputs &p) { p.mqtt.field_missing.add("Salon"); } },
    { "mqtt.decodeErrors|mqtt", [](PluginInputs &p) { p.mqtt.decode_errors_recent = true; } },
    { "mqtt.messagesLost|mqtt", [](PluginInputs &p) { p.mqtt.publish_failed_recent = true; } },
    { "mqtt.bindingInvalid|mqtt", [](PluginInputs &p) { p.mqtt.binding_issues = 1; } },
    { "onewire.busDead|ow1", [](PluginInputs &p) { p.onewire.bus_dead.add("ow1"); } },
    { "onewire.config|onewire", [](PluginInputs &p) { p.onewire.enabled = false; p.onewire.config_failed = true; } },
    { "onewire.sensorLost|28FF000000000001", [](PluginInputs &p) { p.onewire.sensor_lost.add("28FF000000000001"); } },
    { "onewire.calFailed|onewire", [](PluginInputs &p) { p.onewire.cal_failed = true; } },
    { "onewire.crcErrors|ow1", [](PluginInputs &p) { p.onewire.crc_errors.add("ow1"); } },
    { "onewire.tooMany|ow2", [](PluginInputs &p) { p.onewire.too_many.add("ow2"); } },
    { "onewire.duplicateRom|ow1", [](PluginInputs &p) { p.onewire.duplicate_rom.add("ow1"); } },
    { "onewire.bindingInvalid|onewire", [](PluginInputs &p) { p.onewire.binding_issues = 2; } },
    { "onewire.pluginNoMemory|onewire", [](PluginInputs &p) { p.onewire.no_memory = true; } },
    { "rs485.busDead|rs485-1", [](PluginInputs &p) { p.rs485.bus[0].dead = true; p.rs485_ok = false; } },
    { "rs485.slaveMapFailed|rs485-1", [](PluginInputs &p) { p.rs485.bus[0].slave_map_failed = true; } },
    { "rs485.noReply|rs485-1", [](PluginInputs &p) { p.rs485.bus[0].no_reply = true; } },
    { "rs485.txErrors|rs485-1", [](PluginInputs &p) { p.rs485.bus[0].error = true; } },
    { "modbus.config|modbus", [](PluginInputs &p) { p.modbus.config_failed = true; } },
    { "modbus.noMemory|modbus", [](PluginInputs &p) { p.modbus.no_memory = true; } },
    { "modbus.noData|modbus", [](PluginInputs &p) { p.modbus.no_data = 3; } },
    { "modbus.channelErrors|modbus", [](PluginInputs &p) { p.modbus.failing = 1; } },
    { "modbus.bindingInvalid|modbus", [](PluginInputs &p) { p.modbus.binding_issues = 1; } },
  };
  return k;
}

// The instances of healthy plugins changed by `set`, joined by ",".
std::string one(const std::function<void(PluginInputs &)> &set)
{
  PluginInputs p = healthy();
  set(p);
  std::string out;
  for (const std::string &g : run(p))
  {
    out += (out.empty() ? "" : ",") + g;
  }
  return out;
}

} // namespace

// Resets nothing: every test builds its own inputs.
void setUp()
{
}

// Nothing to clean up.
void tearDown()
{
}

// Healthy plugins give no instance.
void test_healthy_gives_nothing()
{
  TEST_ASSERT_EQUAL(0, run(healthy()).size());
}

// Without the plugin host nothing, whatever the inputs.
void test_no_plugin_host_gives_nothing()
{
  PluginInputs p = healthy();
  p.present = false;
  p.plugin.board_defaults = p.modbus.no_memory = true;
  p.rs485_ok = false;
  TEST_ASSERT_EQUAL(0, run(p).size());
}

// Without the plugin host a broker session of its own (tfbus image, operator 2026-11-25) still gives the area mqtt:
// broker not reached is reported, the plugin and bus inputs are ignored; no session (mqtt.present false) nothing.
void test_broker_session_without_plugin_host()
{
  PluginInputs p;
  p.mqtt.present = p.mqtt.enabled = true;
  p.mqtt.connected = false;
  p.plugin.board_defaults = p.modbus.no_memory = true;
  const std::vector<std::string> got = run(p);
  TEST_ASSERT_EQUAL(1, got.size());
  TEST_ASSERT_EQUAL_STRING("mqtt.noBroker|mqtt", got[0].c_str());
  p.mqtt.connected = true;
  TEST_ASSERT_EQUAL(0, run(p).size());
  p.mqtt.connected = false;
  p.mqtt.present = false;
  TEST_ASSERT_EQUAL(0, run(p).size());
}

// Every code of the five areas has a case and gives exactly its instance.
void test_every_code_on_alone()
{
  for (const Case &c : cases())
  {
    TEST_ASSERT_EQUAL_STRING_MESSAGE(c.want, one(c.set).c_str(), c.want);
  }
  std::size_t total = 0;
  for (std::size_t i = 0; i < faults::kFullCount; ++i)
  {
    const std::string k = faults::kFull[i].code;
    for (const char *a : { "plugin.", "mqtt.", "onewire.", "rs485.", "modbus." })
    {
      total += k.rfind(a, 0) == 0 ? 1 : 0;
    }
  }
  TEST_ASSERT_EQUAL(total, cases().size() + 1); // + mqtt.pluginNoMemory (own test)
}

// mqtt.pluginNoMemory: the plugin off for memory reports no memory and no broker, never invalid settings.
void test_mqtt_no_memory_with_no_broker()
{
  TEST_ASSERT_EQUAL_STRING("mqtt.noBroker|mqtt,mqtt.pluginNoMemory|mqtt", one([](PluginInputs &p) {
    p.mqtt.no_memory = true;
    p.mqtt.settings_valid = p.mqtt.connected = false;
  }).c_str());
}

// The 1.21.0 health input "a plugin did not start" alone gives plugin.esp32Config once; with the file state too once.
void test_esp32_config_union_with_health()
{
  TEST_ASSERT_EQUAL_STRING("plugin.esp32Config|esp32", one([](PluginInputs &p) { p.not_started = true; }).c_str());
  TEST_ASSERT_EQUAL_STRING("plugin.esp32Config|esp32", one([](PluginInputs &p) {
    p.not_started = p.plugin.esp32_config_failed = true;
  }).c_str());
}

// A rejected plugin file alone (health input "not started" set by it) gives only plugin.fileRejected.
void test_file_rejected_alone_no_esp32_config()
{
  TEST_ASSERT_EQUAL_STRING("plugin.fileRejected|relay", one([](PluginInputs &p) {
    p.not_started = true;
    p.plugin.files_rejected.add("relay");
  }).c_str());
  TEST_ASSERT_EQUAL_STRING("plugin.esp32Config|esp32,plugin.fileRejected|relay", one([](PluginInputs &p) {
    p.not_started = p.plugin.esp32_config_failed = true;
    p.plugin.files_rejected.add("relay");
  }).c_str());
}

// Without the adc_value feature neither ADC nor range codes; without the expander feature no expander code.
void test_feature_gates_of_plugin_area()
{
  TEST_ASSERT_EQUAL_STRING("", one([](PluginInputs &p) {
    p.plugin.adc_value = false;
    p.plugin.adc_errors = 2;
    p.plugin.range_mismatch.add("1:ain0");
    p.plugin.expanders = false;
    p.plugin.expander_no_memory = true;
    p.plugin.expander_no_ack.add("pcf1");
    p.plugin.i2c_failed.add("i2c1");
  }).c_str());
}

// Names beyond the list (and the binding issues beyond the listed ones) become the rest count of their code.
void test_names_extra_becomes_rest()
{
  TEST_ASSERT_EQUAL_STRING("plugin.bindingInvalid|1:a,plugin.bindingInvalid+3", one([](PluginInputs &p) {
    p.plugin.binding_invalid.add("1:a");
    p.plugin.binding_invalid.extra = 3;
  }).c_str());
  TEST_ASSERT_EQUAL_STRING("plugin.fileRejected+1", one([](PluginInputs &p) {
    p.plugin.files_rejected.add(nullptr);
  }).c_str());
}

// MQTT switched off: no page code, even with faulty fields; the health input still gives its code.
void test_mqtt_off_gives_only_health()
{
  TEST_ASSERT_EQUAL_STRING("", one([](PluginInputs &p) {
    p.mqtt.enabled = false;
    p.mqtt.connected = p.mqtt.settings_valid = false;
    p.mqtt.flapping = p.mqtt.no_memory = true;
    p.mqtt.binding_issues = 1;
  }).c_str());
  TEST_ASSERT_EQUAL_STRING("mqtt.noBroker|mqtt", one([](PluginInputs &p) {
    p.mqtt.enabled = false;
    p.mqtt_err = true;
  }).c_str());
}

// Health and page conditions together give each connection code once.
void test_mqtt_connection_union_once()
{
  TEST_ASSERT_EQUAL_STRING("mqtt.noBroker|mqtt", one([](PluginInputs &p) {
    p.mqtt.connected = false;
    p.mqtt_err = true;
  }).c_str());
  TEST_ASSERT_EQUAL_STRING("mqtt.settingsInvalid|mqtt", one([](PluginInputs &p) {
    p.mqtt.settings_valid = false;
    p.mqtt.connected = false;
    p.mqtt_err = p.mqtt_settings_invalid = true;
  }).c_str());
}

// Channels without data are a fault only while connected (the broker item covers them otherwise).
void test_mqtt_no_data_only_connected()
{
  TEST_ASSERT_EQUAL_STRING("mqtt.noBroker|mqtt", one([](PluginInputs &p) {
    p.mqtt.connected = false;
    p.mqtt.no_data = 4;
  }).c_str());
}

// Events lost to a full queue alone are lost messages.
void test_mqtt_events_dropped_lost()
{
  TEST_ASSERT_EQUAL_STRING("mqtt.messagesLost|mqtt", one([](PluginInputs &p) { p.mqtt.events_dropped = 1; }).c_str());
}

// The 1-Wire health level alone gives one onewire.busDead "onewire"; with a dead bus listed only the bus instance.
void test_onewire_dead_union()
{
  TEST_ASSERT_EQUAL_STRING("onewire.busDead|onewire", one([](PluginInputs &p) { p.onewire_err = true; }).c_str());
  TEST_ASSERT_EQUAL_STRING("onewire.busDead|ow1", one([](PluginInputs &p) {
    p.onewire_err = true;
    p.onewire.bus_dead.add("ow1");
  }).c_str());
}

// A broken 1-Wire file is a fault only while the plugin is off (a working configuration replaced it otherwise);
// binding issues only while on; lost sensors also while off.
void test_onewire_on_off_gates()
{
  TEST_ASSERT_EQUAL_STRING("", one([](PluginInputs &p) { p.onewire.config_failed = true; }).c_str());
  TEST_ASSERT_EQUAL_STRING("onewire.sensorLost|mqtt", one([](PluginInputs &p) {
    p.onewire.enabled = false;
    p.onewire.binding_issues = 1;
    p.onewire.sensor_lost.add("mqtt");
  }).c_str());
}

// Without the 1-Wire feature only the health code can appear.
void test_onewire_absent()
{
  TEST_ASSERT_EQUAL_STRING("", one([](PluginInputs &p) {
    p.onewire.present = false;
    p.onewire.no_memory = true;
    p.onewire.crc_errors.add("ow1");
  }).c_str());
}

// The 1.21.0 RS485 health input alone gives one rs485.busDead "rs485"; a dead bus listed only its instance.
void test_rs485_dead_union()
{
  TEST_ASSERT_EQUAL_STRING("rs485.busDead|rs485", one([](PluginInputs &p) { p.rs485_ok = false; }).c_str());
  TEST_ASSERT_EQUAL_STRING("rs485.busDead|rs485-1", one([](PluginInputs &p) { p.rs485.bus[0].dead = true; }).c_str());
}

// Transmission errors: recent below the window, not at or above it, never together with no reply.
void test_rs485_tx_errors_window()
{
  const auto at = [](uint32_t age) {
    return one([age](PluginInputs &p) {
      p.rs485.bus[0].error = true;
      p.rs485.bus[0].error_age_s = age;
    });
  };
  TEST_ASSERT_EQUAL_STRING("rs485.txErrors|rs485-1", at(599).c_str());
  TEST_ASSERT_EQUAL_STRING("", at(600).c_str());
  TEST_ASSERT_EQUAL_STRING("", at(601).c_str());
  TEST_ASSERT_EQUAL_STRING("rs485.noReply|rs485-1", one([](PluginInputs &p) {
    p.rs485.bus[0].error = p.rs485.bus[0].no_reply = true;
  }).c_str());
}

// Every bus up to the count is evaluated with its own id; buses beyond it are not.
void test_rs485_buses_by_count()
{
  TEST_ASSERT_EQUAL_STRING("rs485.slaveMapFailed|rs485-1,rs485.slaveMapFailed|rs485-2", one([](PluginInputs &p) {
    p.rs485.count = 2;
    p.rs485.bus[1].id = "rs485-2";
    p.rs485.bus[0].slave_map_failed = p.rs485.bus[1].slave_map_failed = true;
    p.rs485.bus[2].id = "x";
    p.rs485.bus[2].slave_map_failed = true;
  }).c_str());
}

// Without the Modbus feature no modbus code.
void test_modbus_absent()
{
  TEST_ASSERT_EQUAL_STRING("", one([](PluginInputs &p) {
    p.modbus.present = false;
    p.modbus.no_memory = true;
  }).c_str());
}

// The first read never rises; a rise holds below the window and ends at it; an equal or lower value is no rise.
void test_rose_within()
{
  faults::CounterRise r;
  TEST_ASSERT_FALSE(faults::rose_within(r, 5, 1000, 5000));
  TEST_ASSERT_FALSE(faults::rose_within(r, 5, 2000, 5000));
  TEST_ASSERT_TRUE(faults::rose_within(r, 6, 3000, 5000));
  TEST_ASSERT_TRUE(faults::rose_within(r, 6, 7999, 5000));
  TEST_ASSERT_FALSE(faults::rose_within(r, 6, 8000, 5000));
  TEST_ASSERT_FALSE(faults::rose_within(r, 4, 9000, 5000));
  TEST_ASSERT_TRUE(faults::rose_within(r, 5, 10000, 5000));
}

// The pool copies and cuts at 23 characters, formats, and gives nullptr once full.
void test_text_pool()
{
  faults::TextPool pool;
  TEST_ASSERT_EQUAL_STRING("abcdefghijklmnopqrstuvw", pool.copy("abcdefghijklmnopqrstuvwxyz"));
  TEST_ASSERT_EQUAL_STRING("12:din0", pool.format("%u:%s", 12u, "din0"));
  TEST_ASSERT_EQUAL_STRING("", pool.copy(nullptr));
  // 21 ASCII characters and a 3-byte character at bytes 22-24: the partial character goes.
  TEST_ASSERT_EQUAL_STRING("abcdefghijklmnopqrstu", pool.copy("abcdefghijklmnopqrstu\xE2\x82\xAC"));
  // 21 ASCII characters and a 2-byte character at bytes 22-23: it fits whole.
  TEST_ASSERT_EQUAL_STRING("abcdefghijklmnopqrstu\xC5\x82", pool.copy("abcdefghijklmnopqrstu\xC5\x82x"));
  while (pool.used < faults::kPoolTexts)
  {
    TEST_ASSERT_NOT_NULL(pool.copy("x"));
  }
  TEST_ASSERT_NULL(pool.copy("y"));
}

// Runs every test of this file.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_healthy_gives_nothing);
  RUN_TEST(test_no_plugin_host_gives_nothing);
  RUN_TEST(test_broker_session_without_plugin_host);
  RUN_TEST(test_every_code_on_alone);
  RUN_TEST(test_mqtt_no_memory_with_no_broker);
  RUN_TEST(test_esp32_config_union_with_health);
  RUN_TEST(test_file_rejected_alone_no_esp32_config);
  RUN_TEST(test_feature_gates_of_plugin_area);
  RUN_TEST(test_names_extra_becomes_rest);
  RUN_TEST(test_mqtt_off_gives_only_health);
  RUN_TEST(test_mqtt_connection_union_once);
  RUN_TEST(test_mqtt_no_data_only_connected);
  RUN_TEST(test_mqtt_events_dropped_lost);
  RUN_TEST(test_onewire_dead_union);
  RUN_TEST(test_onewire_on_off_gates);
  RUN_TEST(test_onewire_absent);
  RUN_TEST(test_rs485_dead_union);
  RUN_TEST(test_rs485_tx_errors_window);
  RUN_TEST(test_rs485_buses_by_count);
  RUN_TEST(test_modbus_absent);
  RUN_TEST(test_rose_within);
  RUN_TEST(test_text_pool);
  return UNITY_END();
}

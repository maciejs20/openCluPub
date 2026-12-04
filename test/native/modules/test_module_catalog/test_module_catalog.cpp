// Module catalogue of plan step 4.2: ANALOG_DIN, DIGITAL_INPUT_MINI_FM and 1-Wire sensors (ONE_WIRE)
// in the module list - identity, ports and value channels, the hub rule (at most 25 sensors per hub),
// the 32-bit sensor SN, devices.json round trip with `hub`, the order and format of config.txt
// against the production CLU (config.txt of CLU220000001 of a real installation: `05f5e105:19:02:01`,
// `05f5e106:37:02:01`, then `035f8451:ff:28:03`), CONFIG.JSON without sensors, the AnalogOUT value
// channel and the "no data" list of the dashboard; since 0.1.257 a paused source (not "no data"), the sensor
// devices of the hub table (add, save and load, remove) and the 48-entry limit with sensors.
// Run: bash .claude/skills/openclu-coding/test.sh test_module_catalog
#include <unity.h>

#include "grenton_descriptors.h"
#include "grenton_devices.h"

#include <ArduinoJson.h>

#include <cstdio>
#include <cstring>
#include <string>

using grenton::devices::Error;
using grenton::devices::List;
using grenton::devices::ObjectClass;
using grenton::devices::PortKind;
using grenton::devices::PortView;
using grenton::devices::TypeView;
using grenton::devices::ValueInfo;
using grenton::devices::ValueKind;

namespace
{

constexpr uint32_t kCluSn = 100000002;

// Output state of the refresh tests (reset by every test that uses it).
grenton::devices::Outputs s_outputs;

// The production modules: ANALOG_DIN 100000005, DIGITAL_INPUT_MINI_FM 100000006 and its sensor 56591441.
const char *kProduction =
    "{\"schema\":1,\"modules\":["
    "{\"type\":\"ANALOG_DIN\",\"sn\":100000005,\"name\":\"Anal1\"},"
    "{\"type\":\"ONE_WIRE\",\"sn\":56591441,\"name\":\"OW_tempKuchnia\",\"hub\":100000006},"
    "{\"type\":\"DIGITAL_INPUT_MINI_FM\",\"sn\":100000006,\"name\":\"Mini\"}]}";

// Parses `json` and applies it onto an empty base (file path, no rev check).
grenton::devices::ValidationResult apply(const char *json, List &out)
{
  JsonDocument doc;
  TEST_ASSERT_TRUE_MESSAGE(deserializeJson(doc, json) == DeserializationError::Ok, json);
  return grenton::devices::apply_json(kCluSn, grenton::devices::make_empty(), doc.as<JsonObjectConst>(), out,
                                      false);
}

// Asserts the error code and field of `got`.
void expect_error(Error error, const char *field, const grenton::devices::ValidationResult &got)
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(error), static_cast<int>(got.error));
  TEST_ASSERT_EQUAL_STRING(field, got.field);
}

// JSON with one mini hub (SN 1000) and `sensors` sensors on it (SN 2000, 2001, ...).
std::string hub_with_sensors(int sensors)
{
  std::string json = "{\"modules\":[{\"type\":\"DIGITAL_INPUT_MINI_FM\",\"sn\":1000,\"name\":\"H\"}";
  for (int i = 0; i < sensors; ++i)
  {
    char item[128];
    std::snprintf(item, sizeof item, ",{\"type\":\"ONE_WIRE\",\"sn\":%d,\"name\":\"S%d\",\"hub\":1000}", 2000 + i, i);
    json += item;
  }
  return json + "]}";
}

} // namespace

void setUp() {}
void tearDown() {}

// TF-Bus identity of the new types (hwType, hwVer, fwType, fwApiVer, fwVer from CONFIG.JSON of the
// production CLU) and their port lists.
void test_new_types_identity_and_ports()
{
  TypeView type;
  TEST_ASSERT_TRUE(grenton::devices::find_type("ANALOG_DIN", type));
  TEST_ASSERT_EQUAL_UINT8(0x19, type.hw_type);
  TEST_ASSERT_EQUAL_UINT8(2, type.hw_ver);
  TEST_ASSERT_EQUAL_UINT8(0x02, type.fw_type);
  TEST_ASSERT_EQUAL_UINT16(0x01, type.fw_api_ver);
  TEST_ASSERT_EQUAL_STRING("1.2.13", type.fw_ver);
  TEST_ASSERT_EQUAL_UINT8(11, type.port_count);
  TEST_ASSERT_TRUE(type.hub);
  TEST_ASSERT_FALSE(type.one_wire);

  TEST_ASSERT_TRUE(grenton::devices::find_type("DIGITAL_INPUT_MINI_FM", type));
  TEST_ASSERT_EQUAL_UINT8(0x37, type.hw_type);
  TEST_ASSERT_EQUAL_STRING("1.1.10", type.fw_ver);
  TEST_ASSERT_EQUAL_UINT8(3, type.port_count);
  TEST_ASSERT_TRUE(type.hub);

  TEST_ASSERT_TRUE(grenton::devices::find_type("ONE_WIRE", type));
  TEST_ASSERT_EQUAL_UINT8(0xff, type.hw_type);
  TEST_ASSERT_EQUAL_UINT8(0x28, type.fw_type);
  TEST_ASSERT_EQUAL_UINT16(0x03, type.fw_api_ver);
  TEST_ASSERT_TRUE(type.one_wire);
  TEST_ASSERT_FALSE(type.hub);

  PortView port;
  TEST_ASSERT_TRUE(grenton::devices::port_at("ANALOG_DIN", 6, port));
  TEST_ASSERT_EQUAL_STRING("ain6", port.id);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PortKind::Value), static_cast<int>(port.kind));
  TEST_ASSERT_TRUE(grenton::devices::port_at("ANALOG_DIN", 10, port));
  TEST_ASSERT_EQUAL_STRING("aout3", port.id);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PortKind::ValueOut), static_cast<int>(port.kind));
  TEST_ASSERT_FALSE(grenton::devices::port_at("ANALOG_DIN", 11, port));
  TEST_ASSERT_TRUE(grenton::devices::port_at("DIGITAL_INPUT_MINI_FM", 1, port));
  TEST_ASSERT_EQUAL_STRING("din1", port.id);
  TEST_ASSERT_TRUE(grenton::devices::port_at("ONE_WIRE", 0, port));
  TEST_ASSERT_EQUAL_STRING("temp", port.id);
}

// Value channels: kind, unit and range of every numeric port; DIN ports have none; kind names of the API.
void test_value_info_of_numeric_ports()
{
  ValueInfo info;
  TEST_ASSERT_TRUE(grenton::devices::value_info("ANALOG_DIN", 0, info));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ValueKind::AnalogIn), static_cast<int>(info.kind));
  TEST_ASSERT_EQUAL_STRING("V", info.unit);
  TEST_ASSERT_EQUAL_FLOAT(10.0f, static_cast<float>(info.max));
  TEST_ASSERT_TRUE(grenton::devices::value_info("ANALOG_DIN", 7, info));
  TEST_ASSERT_EQUAL_STRING("analog_out", grenton::devices::value_kind_name(info.kind));
  TEST_ASSERT_TRUE(grenton::devices::value_info("ONE_WIRE", 0, info));
  TEST_ASSERT_EQUAL_STRING("temperature", grenton::devices::value_kind_name(info.kind));
  TEST_ASSERT_EQUAL_STRING("°C", info.unit);
  TEST_ASSERT_EQUAL_FLOAT(-55.0f, static_cast<float>(info.min));
  TEST_ASSERT_EQUAL_FLOAT(125.0f, static_cast<float>(info.max));
  TEST_ASSERT_TRUE(grenton::devices::value_info("DIGITAL_INPUT_MINI_FM", 2, info));
  TEST_ASSERT_EQUAL_STRING("voltage", grenton::devices::value_kind_name(info.kind));
  TEST_ASSERT_FALSE(grenton::devices::value_info("DIGITAL_INPUT_MINI_FM", 0, info));
  TEST_ASSERT_FALSE(grenton::devices::value_info("IO_MODULE_DIN_8", 0, info));
  TEST_ASSERT_TRUE(grenton::devices::value_info("IO_MODULE_DIN_8", 16, info));
  TEST_ASSERT_EQUAL_STRING("light", grenton::devices::value_kind_name(ValueKind::Light));
  TEST_ASSERT_EQUAL_STRING("", grenton::devices::value_kind_name(ValueKind::None));
}

// Port <-> Lua object: ain3 is AnalogIN 3 (class 12), aout1 is AnalogOUT 1 (class 13), the sensor port
// is ONEW_SENSOR 0 (class 23), DIN of the mini are DIN 0/1, the mini voltage has no element number.
void test_objects_of_new_ports()
{
  ObjectClass cls = ObjectClass::Dout;
  uint8_t number = 9;
  TEST_ASSERT_TRUE(grenton::devices::object_of_port("ANALOG_DIN", 3, cls, number));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ObjectClass::AnalogIn), static_cast<int>(cls));
  TEST_ASSERT_EQUAL_UINT8(3, number);
  TEST_ASSERT_EQUAL_UINT8(12, grenton::devices::lua_class_of(cls));
  TEST_ASSERT_TRUE(grenton::devices::object_of_port("ANALOG_DIN", 8, cls, number));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ObjectClass::AnalogOut), static_cast<int>(cls));
  TEST_ASSERT_EQUAL_UINT8(1, number);
  TEST_ASSERT_EQUAL_UINT8(13, grenton::devices::lua_class_of(cls));
  TEST_ASSERT_TRUE(grenton::devices::object_of_port("ONE_WIRE", 0, cls, number));
  TEST_ASSERT_EQUAL_UINT8(23, grenton::devices::lua_class_of(cls));
  TEST_ASSERT_EQUAL_UINT8(0, number);
  TEST_ASSERT_TRUE(grenton::devices::object_of_port("DIGITAL_INPUT_MINI_FM", 1, cls, number));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ObjectClass::Din), static_cast<int>(cls));
  TEST_ASSERT_EQUAL_UINT8(1, number);
  TEST_ASSERT_FALSE(grenton::devices::object_of_port("DIGITAL_INPUT_MINI_FM", 2, cls, number));
  uint8_t position = 0;
  TEST_ASSERT_TRUE(grenton::devices::port_of_object("ANALOG_DIN", ObjectClass::AnalogOut, 3, position));
  TEST_ASSERT_EQUAL_UINT8(10, position);
  TEST_ASSERT_FALSE(grenton::devices::port_of_object("ANALOG_DIN", ObjectClass::AnalogOut, 4, position));
}

// The production list loads; save -> load from scratch keeps type, SN, name and hub.
void test_production_list_round_trip_with_hub()
{
  static List list;
  TEST_ASSERT_TRUE(apply(kProduction, list).ok());
  TEST_ASSERT_EQUAL_UINT8(3, list.count);
  TEST_ASSERT_EQUAL_UINT32(100000006u, list.modules[1].hub);
  TEST_ASSERT_EQUAL_UINT32(0u, list.modules[0].hub);
  JsonDocument doc;
  grenton::devices::to_json(list, doc.to<JsonObject>());
  TEST_ASSERT_FALSE(doc["modules"][0]["hub"].is<uint32_t>());
  char text[1024];
  serializeJson(doc, text, sizeof text);
  static List again;
  TEST_ASSERT_TRUE(apply(text, again).ok());
  TEST_ASSERT_EQUAL_STRING("ONE_WIRE", again.modules[1].type);
  TEST_ASSERT_EQUAL_UINT32(56591441u, again.modules[1].sn);
  TEST_ASSERT_EQUAL_UINT32(100000006u, again.modules[1].hub);
  TEST_ASSERT_EQUAL_STRING("OW_tempKuchnia", again.modules[1].name);
}

// A file of the old format (no hub, schema 1) still loads.
void test_old_file_still_loads()
{
  static List list;
  TEST_ASSERT_TRUE(apply("{\"schema\":1,\"rev\":4,\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,"
                         "\"name\":\"A\",\"ports\":{\"din0\":\"esp32/gpio6\"}}]}",
                         list)
                       .ok());
  TEST_ASSERT_EQUAL_UINT8(1, list.count);
  TEST_ASSERT_EQUAL_UINT32(4u, list.rev);
}

// Hub rule: missing hub, a hub that is not on the list or not a hub type, a hub on a TF-Bus module.
void test_hub_rule_rejections()
{
  static List list;
  expect_error(Error::HubMissing, "modules[0].hub",
               apply("{\"modules\":[{\"type\":\"ONE_WIRE\",\"sn\":7,\"name\":\"S\"}]}", list));
  expect_error(Error::HubInvalid, "modules[0].hub",
               apply("{\"modules\":[{\"type\":\"ONE_WIRE\",\"sn\":7,\"name\":\"S\",\"hub\":9}]}", list));
  expect_error(Error::HubInvalid, "modules[1].hub",
               apply("{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":9,\"name\":\"D\"},"
                     "{\"type\":\"ONE_WIRE\",\"sn\":7,\"name\":\"S\",\"hub\":9}]}",
                     list));
  expect_error(Error::HubNotAllowed, "modules[0].hub",
               apply("{\"modules\":[{\"type\":\"ANALOG_DIN\",\"sn\":9,\"name\":\"A\",\"hub\":9}]}", list));
  expect_error(Error::TypeMismatch, "modules[0].hub",
               apply("{\"modules\":[{\"type\":\"ONE_WIRE\",\"sn\":7,\"name\":\"S\",\"hub\":\"x\"}]}", list));
  // A sensor may name an ANALOG_DIN listed after it.
  TEST_ASSERT_TRUE(apply("{\"modules\":[{\"type\":\"ONE_WIRE\",\"sn\":7,\"name\":\"S\",\"hub\":9},"
                         "{\"type\":\"ANALOG_DIN\",\"sn\":9,\"name\":\"A\"}]}",
                         list)
                       .ok());
}

// A client write may not change the type of a module already on the list (operator 2026-10-13); a new SN may
// have any type, and loading a file (no base) is not checked.
void test_type_change_refused()
{
  static List base;
  static List out;
  TEST_ASSERT_TRUE(apply("{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"D\"}]}", base).ok());
  JsonDocument doc;
  deserializeJson(doc, "{\"modules\":[{\"type\":\"DIGITAL_INPUT_MINI_FM\",\"sn\":5,\"name\":\"D\"}]}");
  expect_error(Error::TypeChanged, "modules[0].type",
               grenton::devices::apply_json(kCluSn, base, doc.as<JsonObjectConst>(), out, true));
  deserializeJson(doc, "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"D\"},"
                       "{\"type\":\"DIGITAL_INPUT_MINI_FM\",\"sn\":6,\"name\":\"M\"}]}");
  TEST_ASSERT_TRUE(grenton::devices::apply_json(kCluSn, base, doc.as<JsonObjectConst>(), out, true).ok());
}

// Loading with an OrphanFix (operator 2026-10-13): a sensor without a hub goes to the first hub with room, a
// sensor naming no hub on the list too; without any hub with room it is removed and the rest keeps its order.
void test_orphan_sensors_fixed_on_load()
{
  static List list;
  JsonDocument doc;
  grenton::devices::OrphanFix fix;
  // Old separate sensor (no hub) next to a mini hub and an ANALOG_DIN: the first hub in list order takes it.
  deserializeJson(doc, "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"D\"},"
                       "{\"type\":\"ONE_WIRE\",\"sn\":264246700,\"name\":\"Old\"},"
                       "{\"type\":\"DIGITAL_INPUT_MINI_FM\",\"sn\":1000,\"name\":\"M\"},"
                       "{\"type\":\"ANALOG_DIN\",\"sn\":2000,\"name\":\"A\"},"
                       "{\"type\":\"ONE_WIRE\",\"sn\":7,\"name\":\"S\",\"hub\":99}]}");
  TEST_ASSERT_TRUE(grenton::devices::apply_json(kCluSn, grenton::devices::make_empty(),
                                                doc.as<JsonObjectConst>(), list, false, &fix)
                       .ok());
  TEST_ASSERT_EQUAL_UINT8(5, list.count);
  TEST_ASSERT_EQUAL_UINT32(1000u, list.modules[1].hub);
  TEST_ASSERT_EQUAL_UINT32(1000u, list.modules[4].hub);
  TEST_ASSERT_EQUAL_UINT32(2u, static_cast<uint32_t>(fix.moved));
  TEST_ASSERT_EQUAL_UINT32(264246700u, fix.moved_sn[0]);
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<uint32_t>(fix.dropped));
  // No hub module at all: the sensor is removed, the module after it moves down.
  deserializeJson(doc, "{\"modules\":[{\"type\":\"ONE_WIRE\",\"sn\":7,\"name\":\"S\"},"
                       "{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"D\"}]}");
  TEST_ASSERT_TRUE(grenton::devices::apply_json(kCluSn, grenton::devices::make_empty(),
                                                doc.as<JsonObjectConst>(), list, false, &fix)
                       .ok());
  TEST_ASSERT_EQUAL_UINT8(1, list.count);
  TEST_ASSERT_EQUAL_UINT32(5u, list.modules[0].sn);
  TEST_ASSERT_EQUAL_UINT32(1u, static_cast<uint32_t>(fix.dropped));
  TEST_ASSERT_EQUAL_UINT32(7u, fix.dropped_sn[0]);
  // A full hub (25 sensors) has no room: the orphan goes to the next hub.
  std::string json = hub_with_sensors(25);
  json.insert(json.size() - 2, ",{\"type\":\"ANALOG_DIN\",\"sn\":3000,\"name\":\"A\"},"
                               "{\"type\":\"ONE_WIRE\",\"sn\":8,\"name\":\"X\"}");
  deserializeJson(doc, json);
  TEST_ASSERT_TRUE(grenton::devices::apply_json(kCluSn, grenton::devices::make_empty(),
                                                doc.as<JsonObjectConst>(), list, false, &fix)
                       .ok());
  TEST_ASSERT_EQUAL_UINT32(3000u, list.modules[list.count - 1].hub);
}

// 25 sensors on one hub are accepted, the 26th is refused (HubFull on the 26th sensor; A-30, op. 2026-12-02).
void test_twenty_sensors_per_hub()
{
  static List list;
  TEST_ASSERT_TRUE(apply(hub_with_sensors(24).c_str(), list).ok());
  TEST_ASSERT_TRUE(apply(hub_with_sensors(25).c_str(), list).ok());
  TEST_ASSERT_EQUAL_UINT8(26, list.count);
  expect_error(Error::HubFull, "modules[26].hub", apply(hub_with_sensors(26).c_str(), list));
  TEST_ASSERT_EQUAL_STRING("czujnik 1-Wire: najwyżej 25 czujników na jednym module",
                           grenton::devices::error_message(Error::HubFull));
}

// A sensor SN is the low 32 bits of the ROM serial: 2989587498 (production ONE2630) is accepted for
// ONE_WIRE, refused for a TF-Bus module (limit 2147483647).
void test_sensor_sn_up_to_32_bits()
{
  static List list;
  TEST_ASSERT_TRUE(apply("{\"modules\":[{\"type\":\"DIGITAL_INPUT_MINI_FM\",\"sn\":9,\"name\":\"H\"},"
                         "{\"type\":\"ONE_WIRE\",\"sn\":2989587498,\"name\":\"S\",\"hub\":9}]}",
                         list)
                       .ok());
  TEST_ASSERT_TRUE(apply("{\"modules\":[{\"type\":\"DIGITAL_INPUT_MINI_FM\",\"sn\":9,\"name\":\"H\"},"
                         "{\"type\":\"ONE_WIRE\",\"sn\":4294967295,\"name\":\"S\",\"hub\":9}]}",
                         list)
                       .ok());
  expect_error(Error::SnInvalid, "modules[0].sn",
               apply("{\"modules\":[{\"type\":\"ANALOG_DIN\",\"sn\":2989587498,\"name\":\"A\"}]}", list));
}

// The SN error text names the range of the module type: 1-Wire up to 4294967295, TF-Bus up to 2147483647.
void test_sn_error_text_by_type()
{
  static List list;
  char text[96];
  const auto one_wire = apply("{\"modules\":[{\"type\":\"DIGITAL_INPUT_MINI_FM\",\"sn\":9,\"name\":\"H\"},"
                              "{\"type\":\"ONE_WIRE\",\"sn\":0,\"name\":\"S\",\"hub\":9}]}",
                              list);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::SnInvalid), static_cast<int>(one_wire.error));
  grenton::devices::describe_error(one_wire, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("numer seryjny: liczba od 1 do 4294967295", text);
  const auto tf_bus = apply("{\"modules\":[{\"type\":\"ANALOG_DIN\",\"sn\":2989587498,\"name\":\"A\"}]}", list);
  grenton::devices::describe_error(tf_bus, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("numer seryjny: liczba od 1 do 2147483647", text);
}

// config.txt of a project with the production devices: TF-Bus lines in list order, then the 1-Wire
// line `035f8451:ff:28:03` (no bit-7 masking), as in config.txt of CLU220000001; CONFIG.JSON and the
// diagnostic JSON list only the TF-Bus devices.
void test_config_txt_like_production_clu()
{
  static List list;
  TEST_ASSERT_TRUE(apply(kProduction, list).ok());
  grenton::devices::BusModule bus[grenton::devices::kMaxModules];
  size_t count = 0;
  TEST_ASSERT_TRUE(grenton::devices::export_bus(list, bus, grenton::devices::kMaxModules, count));
  TEST_ASSERT_EQUAL_UINT(3, count);
  grenton::proto::TfbusModule rows[3];
  for (size_t i = 0; i < count; ++i)
  {
    rows[i].sn = bus[i].sn;
    rows[i].hw_type = bus[i].hw_type;
    rows[i].hw_ver = bus[i].hw_ver;
    rows[i].fw_type = bus[i].fw_type;
    rows[i].fw_api_ver = bus[i].fw_api_ver;
    rows[i].fw_ver = bus[i].fw_ver;
    rows[i].one_wire = bus[i].one_wire;
  }
  grenton::proto::CluIdentity id;
  id.sn = 0x0d1cef01;
  const uint8_t mac[6] = {0x04, 0x91, 0x62, 0xd7, 0x5d, 0xa9};
  std::memcpy(id.mac, mac, sizeof mac);
  id.ip = "10.77.12.100";
  id.fw_ver = "5.15.12-2607";
  uint8_t out[grenton::proto::config_txt_bytes(3)];
  size_t written = 0;
  TEST_ASSERT_TRUE(grenton::proto::write_config_txt(id, std::span<const grenton::proto::TfbusModule>(rows, count),
                                                    std::span<uint8_t>(out, sizeof out), written));
  const std::string text(reinterpret_cast<const char *>(out), written);
  TEST_ASSERT_EQUAL_STRING("00000000\r\n0d1cef01\r\n04:91:62:d7:5d:a9\r\n00000003\r\n00000203\r\n00000013\r\n"
                           "00000001\r\n05f5e105:19:02:01\r\n05f5e106:37:02:01\r\n035f8451:ff:28:03\r\n",
                           text.c_str());

  JsonDocument doc;
  TEST_ASSERT_TRUE(grenton::proto::write_config_json(
      id, std::span<const grenton::proto::TfbusModule>(rows, count), doc));
  TEST_ASSERT_EQUAL_UINT(2, doc["tfbusDevices"].size());
  TEST_ASSERT_EQUAL_UINT32(100000005u, doc["tfbusDevices"][0]["sn"].as<uint32_t>());
  TEST_ASSERT_EQUAL_UINT(2, doc["tfbusDevices"][1]["hwVer"].as<unsigned>());
  TEST_ASSERT_EQUAL_STRING("1.1.10", doc["tfbusDevices"][1]["fwVer"].as<const char *>());
  JsonDocument diag;
  TEST_ASSERT_TRUE(grenton::proto::write_diagnostic_json(
      id, std::span<const grenton::proto::TfbusModule>(rows, count), diag));
  TEST_ASSERT_EQUAL_UINT(2, diag["tfbusDiagnostic"].size());
}

// AnalogOUT value channel: set_output_level stores the volts at the aout port; refresh keeps it by SN
// and AnalogOUT number; an unknown SN or number is refused.
void test_analog_out_level_survives_refresh()
{
  static List list;
  TEST_ASSERT_TRUE(apply(kProduction, list).ok());
  s_outputs = grenton::devices::Outputs{};
  TEST_ASSERT_TRUE(grenton::devices::refresh_outputs(list, s_outputs));
  TEST_ASSERT_TRUE(grenton::devices::set_output_level(s_outputs, 100000005u, 1, 7.5));
  TEST_ASSERT_EQUAL_FLOAT(7.5f, static_cast<float>(s_outputs.modules[0].level[8]));
  TEST_ASSERT_FALSE(grenton::devices::set_output_level(s_outputs, 100000005u, 4, 1.0));
  TEST_ASSERT_FALSE(grenton::devices::set_output_level(s_outputs, 1u, 0, 1.0));
  // Same list again in another order: the level follows the module.
  static List moved;
  TEST_ASSERT_TRUE(apply("{\"modules\":[{\"type\":\"DIGITAL_INPUT_MINI_FM\",\"sn\":100000006,\"name\":\"Mini\"},"
                         "{\"type\":\"ANALOG_DIN\",\"sn\":100000005,\"name\":\"Anal1\"}]}",
                         moved)
                       .ok());
  TEST_ASSERT_TRUE(grenton::devices::refresh_outputs(moved, s_outputs));
  TEST_ASSERT_EQUAL_FLOAT(7.5f, static_cast<float>(s_outputs.modules[1].level[8]));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, static_cast<float>(s_outputs.modules[1].level[7]));
}

// Dashboard list: every analog input but the unbound supply AnalogIN7 (fixed 24.0 V) and the sensor have no data
// (6 + 1), the voltage of the mini is a constant reading (not listed), a reported port leaves the list; `cap` limits
// the entries only.
void test_value_port_issues_list_no_data()
{
  static List list;
  TEST_ASSERT_TRUE(apply(kProduction, list).ok());
  s_outputs = grenton::devices::Outputs{};
  TEST_ASSERT_TRUE(grenton::devices::refresh_outputs(list, s_outputs));
  grenton::devices::ValueIssue issues[4];
  size_t total = 0;
  TEST_ASSERT_EQUAL_UINT(4, grenton::devices::value_port_issues(s_outputs, issues, 4, total));
  TEST_ASSERT_EQUAL_UINT(7, total);
  TEST_ASSERT_EQUAL_UINT32(100000005u, issues[0].sn);
  TEST_ASSERT_EQUAL_UINT8(0, issues[0].position);
  s_outputs.modules[0].reported[0] = true;
  grenton::devices::ValueIssue all[16];
  TEST_ASSERT_EQUAL_UINT(6, grenton::devices::value_port_issues(s_outputs, all, 16, total));
  TEST_ASSERT_EQUAL_UINT32(56591441u, all[5].sn);
  TEST_ASSERT_EQUAL_UINT8(1, all[5].module);
  // A rebuilt list forgets the reports.
  TEST_ASSERT_TRUE(grenton::devices::refresh_outputs(list, s_outputs));
  grenton::devices::value_port_issues(s_outputs, all, 16, total);
  TEST_ASSERT_EQUAL_UINT(7, total);
}

// A data source marks a value input as reported and back ("no data" after its timeout); the supply
// voltage, an output port and an unknown SN are refused.
void test_set_value_reported()
{
  static List list;
  TEST_ASSERT_TRUE(apply(kProduction, list).ok());
  s_outputs = grenton::devices::Outputs{};
  TEST_ASSERT_TRUE(grenton::devices::refresh_outputs(list, s_outputs));
  size_t total = 0;
  TEST_ASSERT_TRUE(grenton::devices::set_value_reported(s_outputs, 100000005u, 2, true));
  TEST_ASSERT_TRUE(s_outputs.modules[0].reported[2]);
  grenton::devices::value_port_issues(s_outputs, nullptr, 0, total);
  TEST_ASSERT_EQUAL_UINT(6, total);
  TEST_ASSERT_TRUE(grenton::devices::set_value_reported(s_outputs, 100000005u, 2, false));
  grenton::devices::value_port_issues(s_outputs, nullptr, 0, total);
  TEST_ASSERT_EQUAL_UINT(7, total);
  TEST_ASSERT_FALSE(grenton::devices::set_value_reported(s_outputs, 100000005u, 8, true)); // aout1
  TEST_ASSERT_FALSE(grenton::devices::set_value_reported(s_outputs, 100000006u, 2, true)); // voltage
  TEST_ASSERT_FALSE(grenton::devices::set_value_reported(s_outputs, 1u, 0, true));
  TEST_ASSERT_FALSE(grenton::devices::set_value_reported(s_outputs, 100000005u, 40, true));
}

// A paused data source (Z-178): the port is neither reported nor "no data"; resumed, it is listed again; a
// rebuilt list clears the flag; the voltage and an unknown SN are refused.
// A bound supply AnalogIN7 of ANALOG_DIN (target set) without a report is "no data" like any other value input.
void test_bound_supply_input_counts_no_data()
{
  static List list;
  TEST_ASSERT_TRUE(apply(kProduction, list).ok());
  s_outputs = grenton::devices::Outputs{};
  TEST_ASSERT_TRUE(grenton::devices::refresh_outputs(list, s_outputs));
  uint8_t supply = 0;
  TEST_ASSERT_TRUE(grenton::devices::port_of_object("ANALOG_DIN", grenton::devices::ObjectClass::AnalogIn,
                                                    grenton::devices::kAnalogDinSupplyInput, supply));
  TEST_ASSERT_TRUE(grenton::devices::unbound_supply_port(s_outputs.modules[0], supply));
  std::snprintf(s_outputs.modules[0].target[supply], sizeof s_outputs.modules[0].target[supply], "mqtt:psu");
  TEST_ASSERT_FALSE(grenton::devices::unbound_supply_port(s_outputs.modules[0], supply));
  size_t total = 0;
  grenton::devices::value_port_issues(s_outputs, nullptr, 0, total);
  TEST_ASSERT_EQUAL_UINT(8, total);
}

// devices.json load outcome: not read, not parsed, refused, applied.
void test_classify_file_load()
{
  using grenton::devices::FileLoad;
  grenton::devices::ValidationResult ok;
  grenton::devices::ValidationResult bad;
  bad.error = Error::TypeUnknown;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FileLoad::NoFile),
                        static_cast<int>(grenton::devices::classify_file_load(false, false, bad)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FileLoad::ParseError),
                        static_cast<int>(grenton::devices::classify_file_load(true, false, ok)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FileLoad::Rejected),
                        static_cast<int>(grenton::devices::classify_file_load(true, true, bad)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FileLoad::Loaded),
                        static_cast<int>(grenton::devices::classify_file_load(true, true, ok)));
}

// A paused value port is neither reported nor counted as no data.
void test_paused_port_not_no_data()
{
  static List list;
  TEST_ASSERT_TRUE(apply(kProduction, list).ok());
  s_outputs = grenton::devices::Outputs{};
  TEST_ASSERT_TRUE(grenton::devices::refresh_outputs(list, s_outputs));
  size_t total = 0;
  // The sensor 56591441 (module 1, port 0 "temp") never had data and its MQTT channel is paused.
  TEST_ASSERT_TRUE(grenton::devices::set_value_paused(s_outputs, 56591441u, 0, true));
  grenton::devices::ValueIssue all[16];
  TEST_ASSERT_EQUAL_UINT(6, grenton::devices::value_port_issues(s_outputs, all, 16, total));
  TEST_ASSERT_EQUAL_UINT(6, total);
  for (size_t i = 0; i < 6; ++i)
  {
    TEST_ASSERT_NOT_EQUAL(56591441u, all[i].sn);
  }
  TEST_ASSERT_FALSE(s_outputs.modules[1].reported[0]); // paused is not reported
  TEST_ASSERT_TRUE(grenton::devices::set_value_paused(s_outputs, 56591441u, 0, false));
  grenton::devices::value_port_issues(s_outputs, nullptr, 0, total);
  TEST_ASSERT_EQUAL_UINT(7, total);
  TEST_ASSERT_TRUE(grenton::devices::set_value_paused(s_outputs, 56591441u, 0, true));
  TEST_ASSERT_TRUE(grenton::devices::refresh_outputs(list, s_outputs));
  TEST_ASSERT_FALSE(s_outputs.modules[1].paused[0]);
  TEST_ASSERT_FALSE(grenton::devices::set_value_paused(s_outputs, 100000006u, 2, true)); // voltage
  TEST_ASSERT_FALSE(grenton::devices::set_value_paused(s_outputs, 1u, 0, true));
}

// "Podepnij" of the hub table adds a ONE_WIRE device with the generated name, the hub and the temperature
// binding (MQTT channel or bus ROM); the list saves and loads back; "Odepnij" removes it again.
void test_hub_table_sensor_add_remove_round_trip()
{
  static List list;
  TEST_ASSERT_TRUE(apply("{\"modules\":[{\"type\":\"DIGITAL_INPUT_MINI_FM\",\"sn\":100000006,\"name\":\"Mini\"},"
                         "{\"type\":\"ONE_WIRE\",\"sn\":2990262196,\"name\":\"1W 28b4c73bb222074a\","
                         "\"hub\":100000006,\"ports\":{\"temp\":\"mqtt/kc-28b4\"}},"
                         "{\"type\":\"ONE_WIRE\",\"sn\":12345,\"name\":\"1W 12345\",\"hub\":100000006,"
                         "\"ports\":{\"temp\":\"onewire/2851a3f20b0000cd\"}}]}",
                         list)
                       .ok());
  JsonDocument doc;
  grenton::devices::to_json(list, doc.to<JsonObject>());
  TEST_ASSERT_EQUAL_STRING("mqtt/kc-28b4", doc["modules"][1]["ports"]["temp"]);
  TEST_ASSERT_EQUAL_UINT32(100000006u, doc["modules"][2]["hub"].as<uint32_t>());
  char text[1024];
  serializeJson(doc, text, sizeof text);
  static List again;
  TEST_ASSERT_TRUE(apply(text, again).ok());
  TEST_ASSERT_EQUAL_UINT8(3, again.count);
  TEST_ASSERT_EQUAL_STRING("1W 28b4c73bb222074a", again.modules[1].name);
  TEST_ASSERT_EQUAL_STRING("onewire/2851a3f20b0000cd", again.modules[2].target[0]);
  // Odepnij: the same list without the sensor.
  TEST_ASSERT_TRUE(apply("{\"modules\":[{\"type\":\"DIGITAL_INPUT_MINI_FM\",\"sn\":100000006,\"name\":\"Mini\"},"
                         "{\"type\":\"ONE_WIRE\",\"sn\":12345,\"name\":\"1W 12345\",\"hub\":100000006}]}",
                         again)
                       .ok());
  TEST_ASSERT_EQUAL_UINT8(2, again.count);
  // The SN of a sensor is unique among all devices (a typed SN equal to the hub is refused).
  expect_error(Error::SnDuplicate, "modules[1].sn",
               apply("{\"modules\":[{\"type\":\"DIGITAL_INPUT_MINI_FM\",\"sn\":9,\"name\":\"H\"},"
                     "{\"type\":\"ONE_WIRE\",\"sn\":9,\"name\":\"1W 9\",\"hub\":9}]}",
                     again));
  expect_error(Error::SnIsPanel, "modules[1].sn",
               apply("{\"modules\":[{\"type\":\"DIGITAL_INPUT_MINI_FM\",\"sn\":9,\"name\":\"H\"},"
                     "{\"type\":\"ONE_WIRE\",\"sn\":100000002,\"name\":\"1W 100000002\",\"hub\":9}]}",
                     again));
}

// Sensors do not count against the 48 TF-Bus modules (P-11, Z-172 closed): 3 hubs with 15 sensors each and one more
// sensor load; 46 more modules (49 TF-Bus modules) are refused with TooMany on "modules".
void test_module_list_limit_counts_sensors()
{
  std::string json = "{\"modules\":[";
  for (int h = 0; h < 3; ++h)
  {
    char item[128];
    std::snprintf(item, sizeof item, "%s{\"type\":\"ANALOG_DIN\",\"sn\":%d,\"name\":\"H%d\"}", h ? "," : "",
                  100 + h, h);
    json += item;
    for (int i = 0; i < 15; ++i)
    {
      std::snprintf(item, sizeof item, ",{\"type\":\"ONE_WIRE\",\"sn\":%d,\"name\":\"S\",\"hub\":%d}",
                    1000 + h * 100 + i, 100 + h);
      json += item;
    }
  }
  json += ",{\"type\":\"ONE_WIRE\",\"sn\":5000,\"name\":\"S\",\"hub\":100}";
  static List list;
  TEST_ASSERT_TRUE(apply((json + "]}").c_str(), list).ok());
  TEST_ASSERT_EQUAL_UINT8(49, list.count);
  for (int i = 0; i < 46; ++i)
  {
    char item[96];
    std::snprintf(item, sizeof item, ",{\"type\":\"IO_MODULE_DIN_8\",\"sn\":%d,\"name\":\"D\"}", 7000 + i);
    json += item;
  }
  const grenton::devices::ValidationResult over = apply((json + "]}").c_str(), list);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::TooMany), static_cast<int>(over.error));
  TEST_ASSERT_EQUAL_STRING("modules", over.field);
}

// Value of a data source -> Lua report: AnalogIN in 1/100 V, ONEW_SENSOR in 1/100 degree (rounded, the hub
// truncates later; 21.37 as a float gives exactly 2137), the
// SmartPanel sensors as they come; the voltage, an output and a DIN have no sink.
void test_value_report_sinks()
{
  grenton::devices::ValueReport r;
  TEST_ASSERT_TRUE(grenton::devices::value_report("ANALOG_DIN", 3, 7.256, r));
  TEST_ASSERT_TRUE(r.sink == grenton::devices::ValueSink::AnalogIn);
  TEST_ASSERT_EQUAL_UINT8(3, r.number);
  TEST_ASSERT_EQUAL_INT32(726, r.scaled);
  TEST_ASSERT_TRUE(grenton::devices::value_report("ONE_WIRE", 0, -12.34, r));
  TEST_ASSERT_TRUE(r.sink == grenton::devices::ValueSink::OneWire);
  TEST_ASSERT_EQUAL_INT32(-1234, r.scaled);
  TEST_ASSERT_TRUE(grenton::devices::value_report("ONE_WIRE", 0, static_cast<double>(21.37f), r));
  TEST_ASSERT_EQUAL_INT32(2137, r.scaled);
  TEST_ASSERT_TRUE(grenton::devices::value_report("SMART_PANEL_FM_4", 0, 21.5, r));
  TEST_ASSERT_TRUE(r.sink == grenton::devices::ValueSink::PanelTemp);
  TEST_ASSERT_EQUAL_FLOAT(21.5f, static_cast<float>(r.value));
  TEST_ASSERT_TRUE(grenton::devices::value_report("SMART_PANEL_FM_4", 1, 40, r));
  TEST_ASSERT_TRUE(r.sink == grenton::devices::ValueSink::PanelLight);
  TEST_ASSERT_FALSE(grenton::devices::value_report("DIGITAL_INPUT_MINI_FM", 2, 24, r)); // voltage
  TEST_ASSERT_FALSE(grenton::devices::value_report("ANALOG_DIN", 7, 1, r));             // aout0
  TEST_ASSERT_FALSE(grenton::devices::value_report("IO_MODULE_DIN_8", 8, 1, r));        // din0
  TEST_ASSERT_FALSE(grenton::devices::value_report("NOPE", 0, 1, r));
}

// A devices.json that exists and could not be read is ReadError, whatever the other steps said, and blocks saves;
// every other outcome allows them (Z-891).
void test_file_read_failure_keeps_the_file()
{
  using grenton::devices::FileLoad;
  grenton::devices::ValidationResult ok;
  TEST_ASSERT_TRUE(grenton::devices::classify_file_load(false, true, false, ok) == FileLoad::ReadError);
  TEST_ASSERT_TRUE(grenton::devices::classify_file_load(false, false, false, ok) == FileLoad::NoFile);
  TEST_ASSERT_TRUE(grenton::devices::classify_file_load(true, false, true, ok) == FileLoad::Loaded);
  TEST_ASSERT_FALSE(grenton::devices::file_save_allowed(FileLoad::ReadError));
  TEST_ASSERT_TRUE(grenton::devices::file_save_allowed(FileLoad::NoFile));
  TEST_ASSERT_TRUE(grenton::devices::file_save_allowed(FileLoad::Loaded));
  TEST_ASSERT_TRUE(grenton::devices::file_save_allowed(FileLoad::ParseError));
  TEST_ASSERT_TRUE(grenton::devices::file_save_allowed(FileLoad::Rejected));
}

// Runs every catalogue test.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_file_read_failure_keeps_the_file);
  RUN_TEST(test_new_types_identity_and_ports);
  RUN_TEST(test_value_info_of_numeric_ports);
  RUN_TEST(test_objects_of_new_ports);
  RUN_TEST(test_production_list_round_trip_with_hub);
  RUN_TEST(test_old_file_still_loads);
  RUN_TEST(test_hub_rule_rejections);
  RUN_TEST(test_twenty_sensors_per_hub);
  RUN_TEST(test_sensor_sn_up_to_32_bits);
  RUN_TEST(test_sn_error_text_by_type);
  RUN_TEST(test_config_txt_like_production_clu);
  RUN_TEST(test_analog_out_level_survives_refresh);
  RUN_TEST(test_value_port_issues_list_no_data);
  RUN_TEST(test_set_value_reported);
  RUN_TEST(test_paused_port_not_no_data);
  RUN_TEST(test_bound_supply_input_counts_no_data);
  RUN_TEST(test_classify_file_load);
  RUN_TEST(test_hub_table_sensor_add_remove_round_trip);
  RUN_TEST(test_module_list_limit_counts_sensors);
  RUN_TEST(test_value_report_sinks);
  RUN_TEST(test_orphan_sensors_fixed_on_load);
  RUN_TEST(test_type_change_refused);
  return UNITY_END();
}

// Module list tests: serial number generation, catalogue identity, JSON round-trip,
// rev counter behaviour and file-load regression (rev must survive restart), the conversion
// between port positions and object numbers, and the refresh of the published outputs.
// Run: bash .claude/skills/openclu-coding/test.sh test_grenton_devices
#include <unity.h>

#include <cstdio>

#include "grenton_descriptors.h"
#include "grenton_devices.h"
#include "sensor_autobind.h"

#include <ArduinoJson.h>

#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>

using grenton::devices::BusModule;
using grenton::devices::Error;
using grenton::devices::List;
using grenton::devices::PortKind;
using grenton::devices::PortView;
using grenton::devices::TypeView;

namespace
{

static_assert(grenton::devices::kMaxBusModules == grenton::proto::kMaxTfBusModules);

constexpr uint32_t kCluSn = 0x01020304;

// Asserts that `got` matches the expected error code and field path.
void expect_error(Error error, const char *field, const grenton::devices::ValidationResult &got)
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(error), static_cast<int>(got.error));
  TEST_ASSERT_EQUAL_STRING(grenton::devices::error_message(error), grenton::devices::error_message(got.error));
  TEST_ASSERT_EQUAL_STRING(field, got.field);
}

// Parses `json` and applies it onto an empty base (check_rev=true, default).
// Used for PUT-path tests.
grenton::devices::ValidationResult apply(uint32_t clu_sn, const char *json, List &out)
{
  JsonDocument doc;
  TEST_ASSERT_TRUE_MESSAGE(deserializeJson(doc, json) == DeserializationError::Ok, json);
  return grenton::devices::apply_json(clu_sn, grenton::devices::make_empty(), doc.as<JsonObjectConst>(), out);
}

// Parses `json` and applies it onto an empty base with check_rev=false (file-load path).
grenton::devices::ValidationResult apply_from_file(uint32_t clu_sn, const char *json, List &out)
{
  JsonDocument doc;
  TEST_ASSERT_TRUE_MESSAGE(deserializeJson(doc, json) == DeserializationError::Ok, json);
  return grenton::devices::apply_json(clu_sn, grenton::devices::make_empty(), doc.as<JsonObjectConst>(),
                                      out, false);
}

} // namespace

// Unity hook: nothing to set up.
void setUp() {}

// Verifies that default_sn follows the slot formula from device.js and
// add_module assigns matching SNs.
void test_default_sn_matches_device_js()
{
  TEST_ASSERT_EQUAL_UINT32(0x01020305u, grenton::devices::default_sn(0x01020304u, 1));
  TEST_ASSERT_EQUAL_UINT32(0x01020306u, grenton::devices::default_sn(0x01020304u, 2));
  TEST_ASSERT_EQUAL_UINT32(0x01020334u, grenton::devices::default_sn(0x01020304u, 48));
  TEST_ASSERT_EQUAL_UINT32(1u, grenton::devices::default_sn(0x7fffffffu, 1));
  TEST_ASSERT_EQUAL_UINT32(0x7fffffffu, grenton::devices::default_sn(0x7ffffffeu, 1));
  TEST_ASSERT_EQUAL_UINT32(1u, grenton::devices::default_sn(0x7ffffffeu, 2));
  TEST_ASSERT_EQUAL_UINT32(1u, grenton::devices::default_sn(0u, 1));
  TEST_ASSERT_EQUAL_UINT32(2u, grenton::devices::default_sn(1u, 1));
  TEST_ASSERT_EQUAL_UINT32(1u, grenton::devices::default_sn(5u, 0x7ffffffbu));

  List list = grenton::devices::make_empty();
  for (uint32_t slot = 1; slot <= grenton::devices::kMaxBusModules; ++slot)
  {
    const grenton::devices::ValidationResult added =
        grenton::devices::add_module(list, kCluSn, "IO_MODULE_DIN_8");
    TEST_ASSERT_TRUE(added.ok());
    TEST_ASSERT_EQUAL_UINT32(grenton::devices::default_sn(kCluSn, slot), list.modules[slot - 1].sn);
    TEST_ASSERT_NOT_EQUAL_UINT32(kCluSn, list.modules[slot - 1].sn);
  }
  TEST_ASSERT_EQUAL_UINT(grenton::devices::kMaxBusModules, list.count);
  const grenton::devices::ValidationResult full = grenton::devices::add_module(list, kCluSn, "IO_MODULE_DIN_8");
  expect_error(Error::TooMany, "modules", full);
  TEST_ASSERT_EQUAL_UINT(grenton::devices::kMaxBusModules, list.count);
}

// Verifies the type catalogue contents and bus export for IO_MODULE_DIN_8.
// SmartPanel adds a second type; see test_smart_panel_in_catalogue for its check.
void test_catalog_and_bus_identity()
{
  TypeView type;
  TEST_ASSERT_TRUE(grenton::devices::find_type("IO_MODULE_DIN_8", type));
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", type.name);
  TEST_ASSERT_EQUAL_UINT8(0x1e, type.hw_type);
  TEST_ASSERT_EQUAL_UINT8(1, type.hw_ver);
  TEST_ASSERT_EQUAL_UINT8(0x02, type.fw_type);
  TEST_ASSERT_EQUAL_UINT16(0x02, type.fw_api_ver);
  TEST_ASSERT_EQUAL_STRING("2.0.2", type.fw_ver);
  TEST_ASSERT_EQUAL_UINT8(17, type.port_count);
  TEST_ASSERT_FALSE(grenton::devices::find_type("RELAY_DIN_4", type));

  PortView dout;
  PortView din;
  PortView voltage;
  TEST_ASSERT_TRUE(grenton::devices::port_at("IO_MODULE_DIN_8", 0, dout));
  TEST_ASSERT_EQUAL_STRING("dout0", dout.id);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PortKind::Out), static_cast<int>(dout.kind));
  TEST_ASSERT_TRUE(grenton::devices::port_at("IO_MODULE_DIN_8", 8, din));
  TEST_ASSERT_EQUAL_STRING("din0", din.id);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PortKind::In), static_cast<int>(din.kind));
  TEST_ASSERT_TRUE(grenton::devices::port_at("IO_MODULE_DIN_8", 16, voltage));
  TEST_ASSERT_EQUAL_STRING("voltage", voltage.id);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PortKind::Value), static_cast<int>(voltage.kind));
  TEST_ASSERT_FALSE(grenton::devices::port_at("IO_MODULE_DIN_8", 17, voltage));

  List list = grenton::devices::make_empty();
  TEST_ASSERT_TRUE(grenton::devices::add_module(list, kCluSn, "IO_MODULE_DIN_8").ok());
  BusModule bus[1];
  size_t count = 99;
  TEST_ASSERT_TRUE(grenton::devices::export_bus(list, bus, 1, count));
  TEST_ASSERT_EQUAL_UINT(1, count);
  TEST_ASSERT_EQUAL_UINT32(0x01020305u, bus[0].sn);
  TEST_ASSERT_EQUAL_UINT8(0x1e, bus[0].hw_type);
  TEST_ASSERT_EQUAL_STRING("2.0.2", bus[0].fw_ver);

  count = 7;
  TEST_ASSERT_FALSE(grenton::devices::export_bus(list, bus, 0, count));
  TEST_ASSERT_EQUAL_UINT(0, count);
}

// Verifies that to_json + apply_json is idempotent and that invalid inputs
// are rejected with the correct error and field.
void test_json_round_trip_and_rejections()
{
  List list;
  const char *json =
      "{\"schema\":1,\"ignored\":true,\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,"
      "\"name\":\"Wejścia\",\"note\":1,\"ports\":{\"din0\":\"button0\",\"dout3\":\"led.3\",\"voltage\":\"\"}}]}";
  const grenton::devices::ValidationResult applied = apply(kCluSn, json, list);
  TEST_ASSERT_TRUE(applied.ok());
  TEST_ASSERT_EQUAL_UINT(1, list.count);
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", list.modules[0].type);
  TEST_ASSERT_EQUAL_UINT32(5, list.modules[0].sn);
  TEST_ASSERT_EQUAL_STRING("Wejścia", list.modules[0].name);
  TEST_ASSERT_EQUAL_STRING("button0", list.modules[0].target[8]);
  TEST_ASSERT_EQUAL_STRING("led.3", list.modules[0].target[3]);
  TEST_ASSERT_EQUAL_STRING("", list.modules[0].target[16]);
  TEST_ASSERT_EQUAL_STRING("", list.modules[0].target[0]);

  JsonDocument doc;
  grenton::devices::to_json(list, doc.to<JsonObject>());
  List again;
  // Używamy list jako base (ta sama rev=1) – round-trip musi pasować
  const grenton::devices::ValidationResult back =
      grenton::devices::apply_json(kCluSn, list, doc.as<JsonObjectConst>(), again);
  TEST_ASSERT_TRUE(back.ok());
  TEST_ASSERT_EQUAL_UINT(1, again.count);
  TEST_ASSERT_EQUAL_STRING("button0", again.modules[0].target[8]);
  TEST_ASSERT_EQUAL_STRING("led.3", again.modules[0].target[3]);
  TEST_ASSERT_EQUAL_STRING("", again.modules[0].target[16]);

  List keep;
  TEST_ASSERT_TRUE(grenton::devices::copy_list(list, keep));
  const char *bad[] = {
      "{\"schema\":2,\"modules\":[]}",
      "{\"modules\":[{\"sn\":5,\"name\":\"A\"}]}",
      "{\"modules\":[{\"type\":\"NOPE\",\"sn\":5,\"name\":\"A\"}]}",
      "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":0,\"name\":\"A\"}]}",
      "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":16909060,\"name\":\"A\"}]}",
      "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"name\":\"A\"}]}",
      "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"\"}]}",
      "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"A\",\"ports\":{\"din9\":\"x\"}}]}",
      "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"A\",\"ports\":{\"din0\":\"zly cel\"}}]}",
      "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"A\"},{\"type\":\"IO_MODULE_DIN_8\","
      "\"sn\":5,\"name\":\"B\"}]}",
      "{\"modules\":\"x\"}",
  };
  const Error errors[] = {
      Error::Schema,     Error::FieldMissing, Error::TypeUnknown, Error::SnInvalid, Error::SnIsPanel,
      Error::FieldMissing, Error::NameInvalid, Error::PortUnknown, Error::TargetInvalid, Error::SnDuplicate,
      Error::TypeMismatch,
  };
  const char *fields[] = {
      "schema", "modules[0].type", "modules[0].type", "modules[0].sn", "modules[0].sn", "modules[0].sn",
      "modules[0].name", "modules[0].ports.din9", "modules[0].ports.din0", "modules[1].sn", "modules",
  };
  for (size_t i = 0; i < sizeof errors / sizeof errors[0]; ++i)
  {
    List out;
    TEST_ASSERT_TRUE(grenton::devices::copy_list(keep, out));
    const grenton::devices::ValidationResult got = apply(kCluSn, bad[i], out);
    expect_error(errors[i], fields[i], got);
    TEST_ASSERT_EQUAL_UINT32(keep.modules[0].sn, out.modules[0].sn);
    TEST_ASSERT_EQUAL_STRING(keep.modules[0].name, out.modules[0].name);
  }
}

// Verifies that a JSON object without a "modules" key preserves the base list.
void test_missing_modules_keeps_base()
{
  List base = grenton::devices::make_empty();
  TEST_ASSERT_TRUE(grenton::devices::add_module(base, kCluSn, "IO_MODULE_DIN_8").ok());
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, "{\"schema\":1}") == DeserializationError::Ok);
  List out = grenton::devices::make_empty();
  const grenton::devices::ValidationResult got =
      grenton::devices::apply_json(kCluSn, base, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_TRUE(got.ok());
  TEST_ASSERT_EQUAL_UINT(1, out.count);
  TEST_ASSERT_EQUAL_UINT32(base.modules[0].sn, out.modules[0].sn);

  grenton::devices::Module &second = *grenton::devices::append_module(base, "IO_MODULE_DIN_8");
  second.sn = base.modules[0].sn;
  std::strcpy(second.name, base.modules[0].name);
  base.modules[0].sn = grenton::devices::default_sn(kCluSn, 3);
  // Slot 3 (count + 1) is taken: add_module takes the first free default SN instead (slot 2, free_default_sn).
  second.sn = grenton::devices::default_sn(kCluSn, 1);
  const grenton::devices::ValidationResult added = grenton::devices::add_module(base, kCluSn, "IO_MODULE_DIN_8");
  TEST_ASSERT_TRUE(added.ok());
  TEST_ASSERT_EQUAL_UINT(3, base.count);
  TEST_ASSERT_EQUAL_UINT32(grenton::devices::default_sn(kCluSn, 2), base.modules[2].sn);
}

// A binding to a channel that does not exist or does not fit the port is saved (docs/clu-plugins.md
// 4.4): the module list checks only the syntax; the plugin host reports the irregularity.
void test_binding_to_missing_channel_is_not_save_error()
{
  List list;
  const char *json =
      "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"A\","
      "\"ports\":{\"din0\":\"esp32/gpio99\",\"dout0\":\"esp32/gpio6\",\"din1\":\"pcf1/p0\"}}]}";
  TEST_ASSERT_TRUE(apply(kCluSn, json, list).ok());
  TEST_ASSERT_EQUAL_STRING("esp32/gpio99", list.modules[0].target[8]);
  TEST_ASSERT_EQUAL_STRING("pcf1/p0", list.modules[0].target[9]);
}

// Verifies that kTargetMax is 33, that plugin/channel targets are accepted,
// and that a 34-character target is rejected.
void test_target_max_33_and_slash()
{
  // kTargetMax wzrósł z 16 do 33 (16+'/'+16)
  TEST_ASSERT_EQUAL_UINT(33, grenton::devices::kTargetMax);

  // target z '/' – format wtyczka/kanał
  List list;
  const char *json_slash =
      "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"A\","
      "\"ports\":{\"din0\":\"esp32/gpio6\"}}]}";
  const grenton::devices::ValidationResult r1 = apply(kCluSn, json_slash, list);
  TEST_ASSERT_TRUE(r1.ok());
  TEST_ASSERT_EQUAL_STRING("esp32/gpio6", list.modules[0].target[8]);

  // target 33 znaków – granica (16+'/'+16)
  List list2;
  const char *json_33 =
      "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"A\","
      "\"ports\":{\"din0\":\"aaaaaaaaaaaaaaaa/bbbbbbbbbbbbbbbb\"}}]}";
  TEST_ASSERT_TRUE(apply(kCluSn, json_33, list2).ok());

  // target 34 znaków – odrzucony (16+'/'+17)
  List list3;
  const char *json_34 =
      "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"A\","
      "\"ports\":{\"din0\":\"aaaaaaaaaaaaaaaa/bbbbbbbbbbbbbbbbb\"}}]}";
  const grenton::devices::ValidationResult r3 = apply(kCluSn, json_34, list3);
  expect_error(grenton::devices::Error::TargetInvalid, "modules[0].ports.din0", r3);
}

// Verifies that rev increments on each apply and that a stale rev is rejected.
void test_rev_increments_and_mismatch()
{
  // rev zaczyna od 0
  List list;
  const char *json_a1 = "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"A\"}]}";
  TEST_ASSERT_TRUE(apply(kCluSn, json_a1, list).ok());
  TEST_ASSERT_EQUAL_UINT32(1, list.rev);

  // Kolejny apply bez rev → rev wzrasta do 2
  List list2;
  JsonDocument doc2;
  grenton::devices::to_json(list, doc2.to<JsonObject>());
  // Usuń pole rev z JSON, żeby sprawdzić że brak rev jest OK
  doc2.remove("rev");
  List out2;
  TEST_ASSERT_TRUE(grenton::devices::apply_json(kCluSn, list, doc2.as<JsonObjectConst>(), out2).ok());
  TEST_ASSERT_EQUAL_UINT32(2, out2.rev);

  // apply z poprawnym rev → ok, rev wzrasta
  List list3;
  JsonDocument doc3;
  grenton::devices::to_json(list, doc3.to<JsonObject>());
  List out3;
  TEST_ASSERT_TRUE(grenton::devices::apply_json(kCluSn, list, doc3.as<JsonObjectConst>(), out3).ok());
  TEST_ASSERT_EQUAL_UINT32(2, out3.rev);

  // apply z nieaktualnym rev → RevMismatch; out nie jest modyfikowane
  List out4; // a copy, to check that out is unchanged after the error
  TEST_ASSERT_TRUE(grenton::devices::copy_list(list, out4));
  JsonDocument doc4;
  doc4["rev"] = 99; // nieaktualne
  doc4["modules"] = doc3["modules"];
  const grenton::devices::ValidationResult r4 =
      grenton::devices::apply_json(kCluSn, list, doc4.as<JsonObjectConst>(), out4);
  expect_error(grenton::devices::Error::RevMismatch, "rev", r4);
  TEST_ASSERT_EQUAL_UINT32(list.rev, out4.rev); // out4 niezmienione
}

// MD-2: a PUT applied into a separate list leaves the live list and its rev untouched, so after a dropped commit
// (failed publish or save) the next PUT with the old rev is accepted.
void test_apply_into_separate_list_keeps_base()
{
  List live;
  TEST_ASSERT_TRUE(
      apply(kCluSn, "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"A\"}]}", live).ok());
  const uint32_t rev = live.rev;
  JsonDocument doc;
  grenton::devices::to_json(live, doc.to<JsonObject>());
  doc["modules"][0]["name"] = "B";
  {
    List next;
    TEST_ASSERT_TRUE(grenton::devices::apply_json(kCluSn, live, doc.as<JsonObjectConst>(), next).ok());
    TEST_ASSERT_EQUAL_UINT32(rev + 1u, next.rev);
    TEST_ASSERT_EQUAL_STRING("B", next.modules[0].name);
  } // the commit failed: `next` is dropped
  TEST_ASSERT_EQUAL_UINT32(rev, live.rev);
  TEST_ASSERT_EQUAL_STRING("A", live.modules[0].name);
  List again;
  TEST_ASSERT_TRUE(grenton::devices::apply_json(kCluSn, live, doc.as<JsonObjectConst>(), again).ok());
  TEST_ASSERT_EQUAL_UINT32(rev + 1u, again.rev);
}

// A1: save → load from empty state (check_rev=false) preserves the same list and
// the same rev value.  This is the file-load path that broke in 0.1.90-0.1.92.
void test_save_then_load_from_file_keeps_rev()
{
  // Build a list via a client PUT (check_rev=true, empty base → rev becomes 1).
  List saved;
  TEST_ASSERT_TRUE(apply(kCluSn, "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"A\","
                                   "\"ports\":{\"din0\":\"esp32/gpio6\"}}]}", saved).ok());
  TEST_ASSERT_EQUAL_UINT32(1, saved.rev);

  // Simulate what to_json + file write produces.
  JsonDocument doc;
  grenton::devices::to_json(saved, doc.to<JsonObject>());

  // File load: empty base, check_rev=false → must accept the file and keep rev=1.
  List loaded;
  const grenton::devices::ValidationResult r =
      grenton::devices::apply_json(kCluSn, grenton::devices::make_empty(), doc.as<JsonObjectConst>(), loaded, false);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL_UINT32(saved.count, loaded.count);
  TEST_ASSERT_EQUAL_UINT32(saved.modules[0].sn, loaded.modules[0].sn);
  TEST_ASSERT_EQUAL_STRING(saved.modules[0].name, loaded.modules[0].name);
  TEST_ASSERT_EQUAL_STRING(saved.modules[0].target[8], loaded.modules[0].target[8]);
  // Rev must match the saved value, not reset to 0.
  TEST_ASSERT_EQUAL_UINT32(saved.rev, loaded.rev);
}

// A1: a file saved by firmware <= 0.1.89 (no "rev" field) must load successfully.
void test_file_without_rev_loads_ok()
{
  const char *old_json =
      "{\"schema\":1,\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":7,\"name\":\"Old\"}]}";
  List loaded;
  const grenton::devices::ValidationResult r = apply_from_file(kCluSn, old_json, loaded);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL_UINT32(1, loaded.count);
  TEST_ASSERT_EQUAL_UINT32(7, loaded.modules[0].sn);
  // No rev in JSON → rev defaults to 0.
  TEST_ASSERT_EQUAL_UINT32(0, loaded.rev);
}

// A1: PUT with a stale rev (client's copy is outdated) must return RevMismatch.
void test_put_with_stale_rev_is_rejected()
{
  // Server has rev=1.
  List server;
  const char *json_s1 = "{\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"A\"}]}";
  TEST_ASSERT_TRUE(apply(kCluSn, json_s1, server).ok());
  TEST_ASSERT_EQUAL_UINT32(1, server.rev);

  // Client sends rev=0 (stale) → must fail.
  List out;
  TEST_ASSERT_TRUE(grenton::devices::copy_list(server, out));
  JsonDocument doc;
  doc["rev"] = 0;
  JsonArray mods = doc["modules"].to<JsonArray>();
  JsonObject m = mods.add<JsonObject>();
  m["type"] = "IO_MODULE_DIN_8";
  m["sn"] = 5;
  m["name"] = "B";
  const grenton::devices::ValidationResult r =
      grenton::devices::apply_json(kCluSn, server, doc.as<JsonObjectConst>(), out);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::devices::Error::RevMismatch), static_cast<int>(r.error));
  // out must be unchanged.
  TEST_ASSERT_EQUAL_UINT32(server.rev, out.rev);
  TEST_ASSERT_EQUAL_STRING("A", out.modules[0].name);
}

// E2: list position -> (class, number in class).  `din0` is position 8 but DIN number 0;
// `dout3` is position 3 and DOUT number 3 (equal only by accident for outputs).
void test_object_of_port_din_and_dout()
{
  using grenton::devices::ObjectClass;
  ObjectClass cls = ObjectClass::Dout;
  uint8_t number = 99;
  TEST_ASSERT_TRUE(grenton::devices::object_of_port("IO_MODULE_DIN_8", 8, cls, number));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ObjectClass::Din), static_cast<int>(cls));
  TEST_ASSERT_EQUAL_UINT8(0, number);
  TEST_ASSERT_TRUE(grenton::devices::object_of_port("IO_MODULE_DIN_8", 15, cls, number));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ObjectClass::Din), static_cast<int>(cls));
  TEST_ASSERT_EQUAL_UINT8(7, number);
  TEST_ASSERT_TRUE(grenton::devices::object_of_port("IO_MODULE_DIN_8", 3, cls, number));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ObjectClass::Dout), static_cast<int>(cls));
  TEST_ASSERT_EQUAL_UINT8(3, number);
}

// E2: the inverse direction, for the same elements.
void test_port_of_object_din_and_dout()
{
  using grenton::devices::ObjectClass;
  uint8_t position = 99;
  TEST_ASSERT_TRUE(grenton::devices::port_of_object("IO_MODULE_DIN_8", ObjectClass::Din, 0, position));
  TEST_ASSERT_EQUAL_UINT8(8, position);
  TEST_ASSERT_TRUE(grenton::devices::port_of_object("IO_MODULE_DIN_8", ObjectClass::Din, 7, position));
  TEST_ASSERT_EQUAL_UINT8(15, position);
  TEST_ASSERT_TRUE(grenton::devices::port_of_object("IO_MODULE_DIN_8", ObjectClass::Dout, 3, position));
  TEST_ASSERT_EQUAL_UINT8(3, position);
  // The conversion round-trips for every bridge port of the type.
  for (uint8_t pos = 0; pos < 16; ++pos)
  {
    ObjectClass cls = ObjectClass::Dout;
    uint8_t number = 0;
    uint8_t back = 255;
    TEST_ASSERT_TRUE(grenton::devices::object_of_port("IO_MODULE_DIN_8", pos, cls, number));
    TEST_ASSERT_TRUE(grenton::devices::port_of_object("IO_MODULE_DIN_8", cls, number, back));
    TEST_ASSERT_EQUAL_UINT8(pos, back);
  }
}

// E2: `voltage` is not a bridge port; a position outside the list, an unknown type and a
// number outside the class are errors, and the output arguments stay untouched.
void test_object_port_conversion_rejects_invalid()
{
  using grenton::devices::ObjectClass;
  ObjectClass cls = ObjectClass::Din;
  uint8_t number = 77;
  TEST_ASSERT_FALSE(grenton::devices::object_of_port("IO_MODULE_DIN_8", 16, cls, number)); // voltage
  TEST_ASSERT_FALSE(grenton::devices::object_of_port("IO_MODULE_DIN_8", 17, cls, number)); // past the list
  TEST_ASSERT_FALSE(grenton::devices::object_of_port("NO_SUCH_TYPE", 0, cls, number));
  TEST_ASSERT_FALSE(grenton::devices::object_of_port(nullptr, 0, cls, number));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ObjectClass::Din), static_cast<int>(cls));
  TEST_ASSERT_EQUAL_UINT8(77, number);
  uint8_t position = 77;
  TEST_ASSERT_FALSE(grenton::devices::port_of_object("IO_MODULE_DIN_8", ObjectClass::Din, 8, position));
  TEST_ASSERT_FALSE(grenton::devices::port_of_object("IO_MODULE_DIN_8", ObjectClass::Dout, 8, position));
  TEST_ASSERT_FALSE(grenton::devices::port_of_object("NO_SUCH_TYPE", ObjectClass::Din, 0, position));
  TEST_ASSERT_EQUAL_UINT8(77, position);
}

// Builds a list of IO_MODULE_DIN_8 modules with the given serial numbers.
List list_of(std::initializer_list<uint32_t> serials)
{
  List list;
  for (uint32_t sn : serials)
  {
    grenton::devices::Module *module = grenton::devices::append_module(list, "IO_MODULE_DIN_8");
    TEST_ASSERT_NOT_NULL(module);
    module->sn = sn;
  }
  return list;
}

// Appends a module of `type` with `sn` and `hub` to `list` and returns it (the test fails without memory).
grenton::devices::Module &add(List &list, const char *type, uint32_t sn, uint32_t hub = 0)
{
  grenton::devices::Module *module = grenton::devices::append_module(list, type);
  TEST_ASSERT_NOT_NULL(module);
  module->sn = sn;
  module->hub = hub;
  return *module;
}

// Output state of the refresh tests.
grenton::devices::Outputs s_outputs;

// E4: a list change with DOUT 3 = 1 keeps 1.  The module stays on the list (a second module
// is added), so the physical output must not go dark.
void test_refresh_keeps_dout_value_when_list_changes()
{
  using grenton::devices::refresh_outputs;
  s_outputs = grenton::devices::Outputs{};
  refresh_outputs(list_of({10}), s_outputs);
  s_outputs.modules[0].value[3] = 1; // dout3, what update_output_value() stores

  refresh_outputs(list_of({10, 20}), s_outputs);
  TEST_ASSERT_EQUAL_UINT8(2, s_outputs.count);
  TEST_ASSERT_EQUAL_UINT32(10, s_outputs.modules[0].sn);
  TEST_ASSERT_EQUAL_INT32(1, s_outputs.modules[0].value[3]);
  for (int p = 0; p < 17; ++p)
  {
    TEST_ASSERT_EQUAL_INT32(0, s_outputs.modules[1].value[p]); // new module: safe 0
  }
}

// The snapshot carries the hub of a 1-Wire sensor (the 1-Wire plugin reports it as HubSerialNumber) and 0
// for a module without one.
void test_refresh_copies_hub()
{
  using grenton::devices::refresh_outputs;
  s_outputs = grenton::devices::Outputs{};
  List list = list_of({10, 20});
  list.modules[1].hub = 10;
  refresh_outputs(list, s_outputs);
  TEST_ASSERT_EQUAL_UINT32(0, s_outputs.modules[0].hub);
  TEST_ASSERT_EQUAL_UINT32(10, s_outputs.modules[1].hub);
}

// E4: values follow the serial number, not the place in the list.  A removed module takes its
// values with it, and a module added back later starts at 0.
void test_refresh_matches_values_by_serial_number()
{
  using grenton::devices::refresh_outputs;
  s_outputs = grenton::devices::Outputs{};
  refresh_outputs(list_of({10, 20}), s_outputs);
  s_outputs.modules[0].value[0] = 1;
  s_outputs.modules[1].value[7] = 1;

  refresh_outputs(list_of({20, 10}), s_outputs); // order swapped
  TEST_ASSERT_EQUAL_INT32(1, s_outputs.modules[0].value[7]); // module 20
  TEST_ASSERT_EQUAL_INT32(1, s_outputs.modules[1].value[0]); // module 10
  TEST_ASSERT_EQUAL_INT32(0, s_outputs.modules[0].value[0]);

  refresh_outputs(list_of({20}), s_outputs); // module 10 removed
  TEST_ASSERT_EQUAL_UINT8(1, s_outputs.count);
  TEST_ASSERT_EQUAL_INT32(1, s_outputs.modules[0].value[7]);

  refresh_outputs(list_of({20, 10}), s_outputs); // module 10 back
  TEST_ASSERT_EQUAL_INT32(1, s_outputs.modules[0].value[7]);
  TEST_ASSERT_EQUAL_INT32(0, s_outputs.modules[1].value[0]);
}

// E4: only outputs carry a value over.  Input and voltage positions are reset to 0 even when
// the previous state held something there, and an empty previous state gives all zeros.
void test_refresh_resets_everything_that_is_not_an_output()
{
  using grenton::devices::refresh_outputs;
  s_outputs = grenton::devices::Outputs{};
  refresh_outputs(list_of({10}), s_outputs);
  s_outputs.modules[0].value[2] = 1;   // dout2
  s_outputs.modules[0].value[8] = 1;   // din0: not an output
  s_outputs.modules[0].value[16] = 24; // voltage: not an output

  refresh_outputs(list_of({10}), s_outputs);
  TEST_ASSERT_EQUAL_INT32(1, s_outputs.modules[0].value[2]);
  TEST_ASSERT_EQUAL_INT32(0, s_outputs.modules[0].value[8]);
  TEST_ASSERT_EQUAL_INT32(0, s_outputs.modules[0].value[16]);

  s_outputs = grenton::devices::Outputs{};
  refresh_outputs(list_of({10}), s_outputs);
  for (int p = 0; p < 17; ++p)
  {
    TEST_ASSERT_EQUAL_INT32(0, s_outputs.modules[0].value[p]);
  }
}

// E4: targets, types and serial numbers always come from the new list, so a changed target
// is published even though the value of that output is kept.
void test_refresh_takes_targets_from_the_new_list()
{
  using grenton::devices::refresh_outputs;
  s_outputs = grenton::devices::Outputs{};
  List list = list_of({10});
  std::strcpy(list.modules[0].target[1], "esp32/gpio4");
  refresh_outputs(list, s_outputs);
  s_outputs.modules[0].value[1] = 1;
  TEST_ASSERT_EQUAL_STRING("esp32/gpio4", s_outputs.modules[0].target[1]);

  std::strcpy(list.modules[0].target[1], "esp32/gpio5");
  refresh_outputs(list, s_outputs);
  TEST_ASSERT_EQUAL_STRING("esp32/gpio5", s_outputs.modules[0].target[1]);
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", s_outputs.modules[0].type);
  TEST_ASSERT_EQUAL_INT32(1, s_outputs.modules[0].value[1]);
}

// Fake allocator of the no-memory test: refuses while s_refuse is set.
bool s_refuse = false;

// Allocator hook that refuses while s_refuse is set.
void *refusing_alloc(size_t bytes)
{
  return s_refuse ? nullptr : std::malloc(bytes);
}

// Unity hook: a failed assert longjmps out of the test and skips its inline restore, so drop the refusing
// allocator here to keep later tests independent.
void tearDown()
{
  s_refuse = false;
  grenton::devices::set_allocator(nullptr, nullptr);
}

// Z-24: without memory the refresh does not happen and the previous state stays as it was (count, serial numbers,
// targets and values), even though the new list differs.
void test_refresh_without_memory_keeps_old_state()
{
  using grenton::devices::refresh_outputs;
  s_outputs = grenton::devices::Outputs{};
  TEST_ASSERT_TRUE(refresh_outputs(list_of({10}), s_outputs));
  s_outputs.modules[0].value[3] = 1;

  List list = list_of({20, 30});
  std::strcpy(list.modules[0].target[1], "esp32/gpio4");
  grenton::devices::set_allocator(&refusing_alloc, &std::free);
  s_refuse = true;
  TEST_ASSERT_FALSE(refresh_outputs(list, s_outputs));
  s_refuse = false;
  grenton::devices::set_allocator(nullptr, nullptr);
  TEST_ASSERT_EQUAL_UINT8(1, s_outputs.count);
  TEST_ASSERT_EQUAL_UINT32(10, s_outputs.modules[0].sn);
  TEST_ASSERT_EQUAL_INT32(1, s_outputs.modules[0].value[3]);
  TEST_ASSERT_EQUAL_STRING("", s_outputs.modules[0].target[1]);
}

// copy_outputs gives an equal state and reuses the blocks of an earlier copy of the same shape.
void test_copy_outputs_reuses_blocks()
{
  grenton::devices::Outputs src;
  TEST_ASSERT_TRUE(grenton::devices::refresh_outputs(list_of({10, 20}), src));
  src.modules[1].value[2] = 1;
  grenton::devices::Outputs dst;
  TEST_ASSERT_TRUE(grenton::devices::copy_outputs(src, dst));
  const int32_t *block = dst.modules[1].value;
  TEST_ASSERT_EQUAL_INT32(1, dst.modules[1].value[2]);
  src.modules[1].value[2] = 0;
  TEST_ASSERT_TRUE(grenton::devices::copy_outputs(src, dst));
  TEST_ASSERT_EQUAL_PTR(block, dst.modules[1].value);
  TEST_ASSERT_EQUAL_INT32(0, dst.modules[1].value[2]);
  TEST_ASSERT_TRUE(grenton::devices::copy_outputs(grenton::devices::Outputs{}, dst));
  TEST_ASSERT_EQUAL_UINT8(0, dst.count);
}

// P-11: 48 TF-Bus modules (8 hubs) and 160 sensors (20 per hub) are accepted and survive the JSON round trip; a
// sensor takes one port row; the 49th module and the 161st sensor are refused with their field.
void test_limits_48_modules_160_sensors()
{
  JsonDocument doc;
  JsonArray mods = doc["modules"].to<JsonArray>();
  for (int i = 0; i < 48; ++i)
  {
    JsonObject m = mods.add<JsonObject>();
    m["type"] = i < 8 ? "DIGITAL_INPUT_MINI_FM" : "IO_MODULE_DIN_8";
    m["sn"] = 1000 + i;
    m["name"] = "M";
  }
  for (int i = 0; i < 160; ++i)
  {
    JsonObject m = mods.add<JsonObject>();
    m["type"] = "ONE_WIRE";
    m["sn"] = 5000 + i;
    m["name"] = "S";
    m["hub"] = 1000 + i / 20;
  }
  List list;
  TEST_ASSERT_TRUE(grenton::devices::apply_json(kCluSn, grenton::devices::make_empty(), doc.as<JsonObjectConst>(),
                                                list).ok());
  TEST_ASSERT_EQUAL_UINT(208, list.count);
  TEST_ASSERT_EQUAL_UINT8(1, list.modules[207].port_count);
  JsonDocument back;
  grenton::devices::to_json(list, back.to<JsonObject>());
  List again;
  TEST_ASSERT_TRUE(grenton::devices::apply_json(kCluSn, list, back.as<JsonObjectConst>(), again).ok());
  TEST_ASSERT_EQUAL_UINT(208, again.count);
  grenton::devices::BusModule rows[grenton::devices::kMaxModules];
  size_t n = 0;
  TEST_ASSERT_TRUE(grenton::devices::export_bus(again, rows, grenton::devices::kMaxModules, n));
  TEST_ASSERT_EQUAL_size_t(208, n);
  TEST_ASSERT_TRUE(rows[48].one_wire);

  // 9 hubs with 161 sensors: the sensor limit; 49 modules: the module limit.
  JsonDocument sensors_doc;
  JsonArray sensor_mods = sensors_doc["modules"].to<JsonArray>();
  for (int i = 0; i < 9; ++i)
  {
    JsonObject m = sensor_mods.add<JsonObject>();
    m["type"] = "DIGITAL_INPUT_MINI_FM";
    m["sn"] = 1000 + i;
    m["name"] = "M";
  }
  for (int i = 0; i < 161; ++i)
  {
    JsonObject m = sensor_mods.add<JsonObject>();
    m["type"] = "ONE_WIRE";
    m["sn"] = 5000 + i;
    m["name"] = "S";
    m["hub"] = 1000 + i / 20;
  }
  List out;
  expect_error(Error::TooMany, "sensors",
               grenton::devices::apply_json(kCluSn, grenton::devices::make_empty(),
                                            sensors_doc.as<JsonObjectConst>(), out));
  JsonDocument modules_doc;
  JsonArray module_mods = modules_doc["modules"].to<JsonArray>();
  for (int i = 0; i < 49; ++i)
  {
    JsonObject m = module_mods.add<JsonObject>();
    m["type"] = "IO_MODULE_DIN_8";
    m["sn"] = 1000 + i;
    m["name"] = "M";
  }
  expect_error(Error::TooMany, "modules",
               grenton::devices::apply_json(kCluSn, grenton::devices::make_empty(),
                                            modules_doc.as<JsonObjectConst>(), out));
}

// SMART_PANEL_FM_4 must appear in the type catalogue with correct TF-Bus identity.
// hwType 0x03, fwType 03, fwApiVer 07 like the house module (P-3, op. 2026-11-06).
void test_smart_panel_in_catalogue()
{
  TEST_ASSERT_EQUAL_UINT(5, grenton::devices::type_count());
  TypeView type;
  TEST_ASSERT_TRUE(grenton::devices::find_type("SMART_PANEL_FM_4", type));
  TEST_ASSERT_EQUAL_STRING("SMART_PANEL_FM_4", type.name);
  TEST_ASSERT_EQUAL_UINT8(0x03, type.hw_type);
  TEST_ASSERT_EQUAL_UINT8(0x03, type.fw_type);
  TEST_ASSERT_EQUAL_UINT16(0x07, type.fw_api_ver);
  // The two sensors are value ports since 0.1.250 (MQTT data source).
  TEST_ASSERT_EQUAL_UINT8(2, type.port_count);
}

// SMART_PANEL_FM_4 sensors: value ports "temp" (0-45 °C, PANELSENSTEMP class 20) and "light"
// (0-100 %, PANELSENSLIGHT class 21), from the Value features of the XML object table.
void test_smart_panel_sensor_ports()
{
  grenton::devices::PortView port;
  TEST_ASSERT_TRUE(grenton::devices::port_at("SMART_PANEL_FM_4", 0, port));
  TEST_ASSERT_EQUAL_STRING("temp", port.id);
  TEST_ASSERT_TRUE(port.kind == grenton::devices::PortKind::Value);
  TEST_ASSERT_TRUE(grenton::devices::port_at("SMART_PANEL_FM_4", 1, port));
  TEST_ASSERT_EQUAL_STRING("light", port.id);
  grenton::devices::ValueInfo info;
  TEST_ASSERT_TRUE(grenton::devices::value_info("SMART_PANEL_FM_4", 0, info));
  TEST_ASSERT_TRUE(info.kind == grenton::devices::ValueKind::Temperature);
  TEST_ASSERT_EQUAL_STRING("°C", info.unit);
  TEST_ASSERT_EQUAL_FLOAT(0, info.min);
  TEST_ASSERT_EQUAL_FLOAT(45, info.max);
  TEST_ASSERT_TRUE(grenton::devices::value_info("SMART_PANEL_FM_4", 1, info));
  TEST_ASSERT_TRUE(info.kind == grenton::devices::ValueKind::Light);
  TEST_ASSERT_EQUAL_STRING("%", info.unit);
  TEST_ASSERT_EQUAL_FLOAT(100, info.max);
  grenton::devices::ObjectClass cls{};
  uint8_t number = 9;
  TEST_ASSERT_TRUE(grenton::devices::object_of_port("SMART_PANEL_FM_4", 0, cls, number));
  TEST_ASSERT_TRUE(cls == grenton::devices::ObjectClass::PanelSensTemp);
  TEST_ASSERT_EQUAL_UINT8(0, number);
  TEST_ASSERT_EQUAL_UINT8(20, grenton::devices::lua_class_of(cls));
  TEST_ASSERT_TRUE(grenton::devices::object_of_port("SMART_PANEL_FM_4", 1, cls, number));
  TEST_ASSERT_TRUE(cls == grenton::devices::ObjectClass::PanelSensLight);
  TEST_ASSERT_EQUAL_UINT8(0, number);
  TEST_ASSERT_EQUAL_UINT8(21, grenton::devices::lua_class_of(cls));
  uint8_t position = 9;
  TEST_ASSERT_TRUE(grenton::devices::port_of_object("SMART_PANEL_FM_4", grenton::devices::ObjectClass::PanelSensLight,
                                                    0, position));
  TEST_ASSERT_EQUAL_UINT8(1, position);
}

// One SMART_PANEL_FM_4 is accepted; a second is refused with SmartPanelDuplicate (D-26).
void test_smart_panel_at_most_one()
{
  List list = grenton::devices::make_empty();
  TEST_ASSERT_TRUE(grenton::devices::add_module(list, kCluSn, "SMART_PANEL_FM_4").ok());
  TEST_ASSERT_EQUAL_UINT8(1, list.count);
  // Second SmartPanel must be refused.
  const grenton::devices::ValidationResult r =
      grenton::devices::add_module(list, kCluSn, "SMART_PANEL_FM_4");
  expect_error(Error::SmartPanelDuplicate, "modules", r);
  TEST_ASSERT_EQUAL_UINT8(1, list.count); // list not changed on error
}

// A mask without SMART_PANEL_FM_4 refuses the panel module with ModuleTypeNotOnBoard (field = that module, type
// named in the Polish message); the same file is accepted with the full mask; add_module follows the mask too.
void test_module_type_not_on_board()
{
  const char *json = "{\"schema\":1,\"modules\":[{\"type\":\"IO_MODULE_DIN_8\",\"sn\":5,\"name\":\"A\"},"
                     "{\"type\":\"SMART_PANEL_FM_4\",\"sn\":6,\"name\":\"P\"}]}";
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, json) == DeserializationError::Ok);
  const grenton::devices::TypeMask no_panel = grenton::devices::type_mask(false);
  List out;
  const grenton::devices::ValidationResult r = grenton::devices::apply_json(
      kCluSn, grenton::devices::make_empty(), doc.as<JsonObjectConst>(), out, true, nullptr, no_panel);
  expect_error(Error::ModuleTypeNotOnBoard, "modules[1]", r);
  TEST_ASSERT_EQUAL_STRING("SMART_PANEL_FM_4", r.type);
  TEST_ASSERT_EQUAL_UINT8(0, out.count);
  char text[96];
  grenton::devices::describe_error(r, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("Typ modułu SMART_PANEL_FM_4 jest niedostępny na tej płytce", text);
  grenton::devices::describe_error(grenton::devices::ValidationResult{}, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("ok", text);

  const grenton::devices::ValidationResult accepted = grenton::devices::apply_json(
      kCluSn, grenton::devices::make_empty(), doc.as<JsonObjectConst>(), out, true, nullptr,
      grenton::devices::type_mask(true));
  TEST_ASSERT_TRUE(accepted.ok());
  TEST_ASSERT_EQUAL_UINT8(2, out.count);

  List list = grenton::devices::make_empty();
  expect_error(Error::ModuleTypeNotOnBoard, "modules[0]",
               grenton::devices::add_module(list, kCluSn, "SMART_PANEL_FM_4", no_panel));
  TEST_ASSERT_EQUAL_UINT8(0, list.count);
  TEST_ASSERT_TRUE(grenton::devices::add_module(list, kCluSn, "IO_MODULE_DIN_8", no_panel).ok());
}

// The type list of the API follows the mask: without the SmartPanel feature every type but SMART_PANEL_FM_4;
// with it every type; an index past the catalogue is never allowed.
void test_type_mask_lists_board_types()
{
  const grenton::devices::TypeMask no_panel = grenton::devices::type_mask(false);
  const grenton::devices::TypeMask all = grenton::devices::type_mask(true);
  size_t listed_no_panel = 0;
  size_t listed_all = 0;
  for (size_t i = 0; i < grenton::devices::type_count(); ++i)
  {
    grenton::devices::TypeView type{};
    TEST_ASSERT_TRUE(grenton::devices::type_at(i, type));
    const bool panel = std::strcmp(type.name, "SMART_PANEL_FM_4") == 0;
    TEST_ASSERT_EQUAL(!panel, grenton::devices::type_allowed(no_panel, i));
    TEST_ASSERT_TRUE(grenton::devices::type_allowed(all, i));
    listed_no_panel += grenton::devices::type_allowed(no_panel, i) ? 1 : 0;
    listed_all += grenton::devices::type_allowed(all, i) ? 1 : 0;
  }
  TEST_ASSERT_EQUAL_UINT(grenton::devices::type_count() - 1, listed_no_panel);
  TEST_ASSERT_EQUAL_UINT(grenton::devices::type_count(), listed_all);
  TEST_ASSERT_FALSE(grenton::devices::type_allowed(all, grenton::devices::type_count()));
}

// SmartPanel exports the bus row of the house module (P-3, op. 2026-10-13 and 2026-11-06): hwType 3, hwVer 1,
// fwType 3, fwApiVer 7, fwVer "7.0.3", no supply measurement; config.txt line <SN>:03:03:07.
void test_smart_panel_bus_identity()
{
  List list = grenton::devices::make_empty();
  TEST_ASSERT_TRUE(grenton::devices::add_module(list, kCluSn, "SMART_PANEL_FM_4").ok());
  BusModule bus[1];
  size_t count = 99;
  TEST_ASSERT_TRUE(grenton::devices::export_bus(list, bus, 1, count));
  TEST_ASSERT_EQUAL_UINT(1, count);
  TEST_ASSERT_EQUAL_UINT8(0x03, bus[0].hw_type);
  TEST_ASSERT_EQUAL_UINT8(0x03, bus[0].fw_type);
  TEST_ASSERT_EQUAL_UINT16(0x07, bus[0].fw_api_ver);
  TEST_ASSERT_EQUAL_UINT8(1, bus[0].hw_ver);
  TEST_ASSERT_EQUAL_STRING("7.0.3", bus[0].fw_ver);
  TEST_ASSERT_TRUE(bus[0].no_supply);
}


// Inertion transport: the byte goes to the DIN port (din2 = position 10), every send counts (also an equal
// byte); the counter skips 0 after 255; an unknown module or DIN number is refused; clear zeroes everything.
void test_din_inertia_set_and_clear()
{
  using grenton::devices::refresh_outputs;
  s_outputs = grenton::devices::Outputs{};
  refresh_outputs(list_of({10}), s_outputs);
  TEST_ASSERT_TRUE(grenton::devices::set_din_inertia(s_outputs, 10, 2, 50));
  TEST_ASSERT_EQUAL_UINT8(50, s_outputs.modules[0].inertia[10]);
  TEST_ASSERT_EQUAL_UINT8(1, s_outputs.modules[0].inertia_seq[10]);
  TEST_ASSERT_TRUE(grenton::devices::set_din_inertia(s_outputs, 10, 2, 50));
  TEST_ASSERT_EQUAL_UINT8(2, s_outputs.modules[0].inertia_seq[10]);
  s_outputs.modules[0].inertia_seq[10] = 255;
  TEST_ASSERT_TRUE(grenton::devices::set_din_inertia(s_outputs, 10, 2, 7));
  TEST_ASSERT_EQUAL_UINT8(1, s_outputs.modules[0].inertia_seq[10]);
  TEST_ASSERT_FALSE(grenton::devices::set_din_inertia(s_outputs, 11, 2, 7));
  TEST_ASSERT_FALSE(grenton::devices::set_din_inertia(s_outputs, 10, 8, 7));
  grenton::devices::clear_din_inertia(s_outputs);
  TEST_ASSERT_EQUAL_UINT8(0, s_outputs.modules[0].inertia[10]);
  TEST_ASSERT_EQUAL_UINT8(0, s_outputs.modules[0].inertia_seq[10]);
}

// A list change keeps the Inertion byte and counter of a module that stays (a CLU re-sends it on reconnect).
void test_refresh_keeps_din_inertia()
{
  using grenton::devices::refresh_outputs;
  s_outputs = grenton::devices::Outputs{};
  refresh_outputs(list_of({10}), s_outputs);
  grenton::devices::set_din_inertia(s_outputs, 10, 0, 50);
  refresh_outputs(list_of({20, 10}), s_outputs);
  TEST_ASSERT_EQUAL_UINT8(50, s_outputs.modules[1].inertia[8]);
  TEST_ASSERT_EQUAL_UINT8(1, s_outputs.modules[1].inertia_seq[8]);
  TEST_ASSERT_EQUAL_UINT8(0, s_outputs.modules[0].inertia_seq[8]);
}

// DIN state for the MQTT mirror: din2 = position 10 gets 1, then 0; an unknown module or DIN number is refused; a
// list change resets it like every input.
void test_din_value_set_and_reset()
{
  using grenton::devices::refresh_outputs;
  s_outputs = grenton::devices::Outputs{};
  refresh_outputs(list_of({10}), s_outputs);
  TEST_ASSERT_TRUE(grenton::devices::set_din_value(s_outputs, 10, 2, true));
  TEST_ASSERT_EQUAL_INT32(1, s_outputs.modules[0].value[10]);
  TEST_ASSERT_FALSE(grenton::devices::set_din_value(s_outputs, 11, 2, true));
  TEST_ASSERT_FALSE(grenton::devices::set_din_value(s_outputs, 10, 8, true));
  TEST_ASSERT_TRUE(grenton::devices::set_din_value(s_outputs, 10, 2, false));
  TEST_ASSERT_EQUAL_INT32(0, s_outputs.modules[0].value[10]);
  grenton::devices::set_din_value(s_outputs, 10, 2, true);
  refresh_outputs(list_of({20, 10}), s_outputs);
  TEST_ASSERT_EQUAL_INT32(0, s_outputs.modules[1].value[10]);
}

// Last value of a value input: stored at its position (ain1 of ANALOG_DIN), refused for the supply voltage, an
// output or an unknown module.
void test_value_level_set()
{
  List list;
  add(list, "ANALOG_DIN", 100);
  add(list, "IO_MODULE_DIN_8", 200);
  s_outputs = grenton::devices::Outputs{};
  grenton::devices::refresh_outputs(list, s_outputs);
  TEST_ASSERT_TRUE(grenton::devices::set_value_level(s_outputs, 100, 1, 4.25));
  TEST_ASSERT_EQUAL_FLOAT(4.25f, static_cast<float>(s_outputs.modules[0].level[1]));
  TEST_ASSERT_FALSE(grenton::devices::set_value_level(s_outputs, 100, 7, 1.0));
  TEST_ASSERT_FALSE(grenton::devices::set_value_level(s_outputs, 200, 16, 1.0));
  TEST_ASSERT_FALSE(grenton::devices::set_value_level(s_outputs, 300, 1, 1.0));
}

// Hub type of a sensor: from the type of the module its `hub` names; None without a hub on the list.
void test_sensor_hub_type()
{
  using grenton::devices::HubType;
  List list;
  add(list, "ANALOG_DIN", 100);
  add(list, "DIGITAL_INPUT_MINI_FM", 200);
  add(list, "ONE_WIRE", 300, 100);
  add(list, "ONE_WIRE", 400, 200);
  add(list, "ONE_WIRE", 500, 999);
  s_outputs = grenton::devices::Outputs{};
  grenton::devices::refresh_outputs(list, s_outputs);
  TEST_ASSERT_TRUE(grenton::devices::sensor_hub_type(s_outputs, 300) == HubType::AnalogDin);
  TEST_ASSERT_TRUE(grenton::devices::sensor_hub_type(s_outputs, 400) == HubType::DigitalInputMini);
  TEST_ASSERT_TRUE(grenton::devices::sensor_hub_type(s_outputs, 500) == HubType::None);
  TEST_ASSERT_TRUE(grenton::devices::sensor_hub_type(s_outputs, 100) == HubType::None);
}

// ANALOG_DIN supply AnalogIN (number 6, port ain6): listed only while it has no binding source.
void test_unbound_supply_inputs()
{
  List list;
  add(list, "ANALOG_DIN", 100);
  std::strcpy(add(list, "ANALOG_DIN", 101).target[6], "mqtt/supply");
  add(list, "IO_MODULE_DIN_8", 102);
  s_outputs = grenton::devices::Outputs{};
  grenton::devices::refresh_outputs(list, s_outputs);
  uint32_t sn[4] = {};
  TEST_ASSERT_EQUAL_size_t(1, grenton::devices::unbound_supply_inputs(s_outputs, sn, 4));
  TEST_ASSERT_EQUAL_UINT32(100, sn[0]);
  TEST_ASSERT_EQUAL_size_t(0, grenton::devices::unbound_supply_inputs(s_outputs, sn, 0));
}

// Held source values: reported ports only, a paused port and a OneWire sensor left out, `cap` limits the copy but
// not the count.
void test_held_value_reports()
{
  using grenton::devices::ValueSink;
  List list;
  grenton::devices::Module &adin = add(list, "ANALOG_DIN", 100);
  std::strcpy(adin.target[1], "mqtt/a1");
  std::strcpy(adin.target[2], "mqtt/a2");
  std::strcpy(adin.target[3], "mqtt/a3");
  grenton::devices::Module &panel = add(list, "SMART_PANEL_FM_4", 200);
  std::strcpy(panel.target[0], "mqtt/t");
  std::strcpy(panel.target[1], "mqtt/l");
  std::strcpy(add(list, "ONE_WIRE", 300, 100).target[0], "mqtt/w");
  s_outputs = grenton::devices::Outputs{};
  grenton::devices::refresh_outputs(list, s_outputs);
  TEST_ASSERT_EQUAL_size_t(0, grenton::devices::held_value_reports(s_outputs, nullptr, 0));
  TEST_ASSERT_TRUE(grenton::devices::set_value_level(s_outputs, 100, 1, 4.25));
  TEST_ASSERT_TRUE(grenton::devices::set_value_reported(s_outputs, 100, 1, true));
  TEST_ASSERT_TRUE(grenton::devices::set_value_level(s_outputs, 100, 2, 1.0));
  TEST_ASSERT_TRUE(grenton::devices::set_value_reported(s_outputs, 100, 2, true));
  TEST_ASSERT_TRUE(grenton::devices::set_value_paused(s_outputs, 100, 2, true));
  TEST_ASSERT_TRUE(grenton::devices::set_value_level(s_outputs, 200, 0, 23.5));
  TEST_ASSERT_TRUE(grenton::devices::set_value_reported(s_outputs, 200, 0, true));
  TEST_ASSERT_TRUE(grenton::devices::set_value_level(s_outputs, 300, 0, 20.0));
  TEST_ASSERT_TRUE(grenton::devices::set_value_reported(s_outputs, 300, 0, true));
  grenton::devices::HeldValueReport held[4];
  TEST_ASSERT_EQUAL_size_t(2, grenton::devices::held_value_reports(s_outputs, held, 4));
  TEST_ASSERT_EQUAL_UINT32(100, held[0].sn);
  TEST_ASSERT_TRUE(held[0].report.sink == ValueSink::AnalogIn);
  TEST_ASSERT_EQUAL_UINT8(1, held[0].report.number);
  TEST_ASSERT_EQUAL_INT32(425, held[0].report.scaled);
  TEST_ASSERT_EQUAL_UINT32(200, held[1].sn);
  TEST_ASSERT_TRUE(held[1].report.sink == ValueSink::PanelTemp);
  TEST_ASSERT_EQUAL_FLOAT(23.5f, static_cast<float>(held[1].report.value));
  grenton::devices::HeldValueReport one[1];
  TEST_ASSERT_EQUAL_size_t(2, grenton::devices::held_value_reports(s_outputs, one, 1));
  TEST_ASSERT_EQUAL_UINT32(100, one[0].sn);
}

// Board limit counters: TF-Bus modules and 1-Wire sensors are counted apart; an empty list counts nothing.
void test_count_kinds()
{
  List list;
  size_t bus = 9;
  size_t sensors = 9;
  grenton::devices::count_kinds(list, bus, sensors);
  TEST_ASSERT_EQUAL_size_t(0, bus);
  TEST_ASSERT_EQUAL_size_t(0, sensors);
  add(list, "ANALOG_DIN", 100);
  add(list, "IO_MODULE_DIN_8", 101);
  add(list, "ONE_WIRE", 300, 100);
  grenton::devices::count_kinds(list, bus, sensors);
  TEST_ASSERT_EQUAL_size_t(2, bus);
  TEST_ASSERT_EQUAL_size_t(1, sensors);
}


// add() with a valid name, so validate() reaches the count and hub rules.
void add_named(List &list, const char *type, uint32_t sn, uint32_t hub = 0)
{
  grenton::devices::Module &module = add(list, type, sn, hub);
  std::snprintf(module.name, sizeof module.name, "M%u", static_cast<unsigned>(sn));
}

// Board limits 2 TF-Bus modules, 8 sensors, 8 per hub (small board limits): the third TF-Bus module is refused with
// TooManyModules on that module and the text names the limit; the CLU bounds (48/160/25) come back afterwards.
void test_board_limit_modules()
{
  grenton::devices::set_limits(grenton::devices::Limits{2, 8, 8});
  List list = grenton::devices::make_empty();
  add_named(list, "IO_MODULE_DIN_8", 1001);
  add_named(list, "IO_MODULE_DIN_8", 1002);
  TEST_ASSERT_TRUE(grenton::devices::validate(kCluSn, list).ok());
  add_named(list, "IO_MODULE_DIN_8", 1003);
  const grenton::devices::ValidationResult over = grenton::devices::validate(kCluSn, list);
  expect_error(Error::TooManyModules, "modules[2]", over);
  char text[96];
  grenton::devices::describe_error(over, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("Limit tej płytki: 2 moduły TF-Bus", text);
  const grenton::devices::ValidationResult added = grenton::devices::add_module(list, kCluSn, "IO_MODULE_DIN_8");
  expect_error(Error::TooManyModules, "modules[2]", added);
  grenton::devices::clear_list(list);
  grenton::devices::set_limits(grenton::devices::Limits{});
  TEST_ASSERT_EQUAL_UINT(48, grenton::devices::limits().bus_modules);
  TEST_ASSERT_EQUAL_UINT(160, grenton::devices::limits().sensors);
  TEST_ASSERT_EQUAL_UINT(25, grenton::devices::limits().sensors_per_hub);
  grenton::devices::set_limits(grenton::devices::Limits{200, 200, 200});
  TEST_ASSERT_EQUAL_UINT(48, grenton::devices::limits().bus_modules);
  grenton::devices::set_limits(grenton::devices::Limits{});
}

// Sensors with the board numbers: 8 per hub (the 9th HubFull, text names 8) and 8 in all (TooMany "sensors").
void test_board_limit_sensors()
{
  grenton::devices::set_limits(grenton::devices::Limits{2, 8, 8});
  List list = grenton::devices::make_empty();
  add_named(list, "DIGITAL_INPUT_MINI_FM", 1001);
  for (uint32_t i = 0; i < 8; ++i)
  {
    add_named(list, "ONE_WIRE", 5000 + i, 1001);
  }
  TEST_ASSERT_TRUE(grenton::devices::validate(kCluSn, list).ok());
  add_named(list, "ONE_WIRE", 5008, 1001);
  const grenton::devices::ValidationResult full = grenton::devices::validate(kCluSn, list);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::TooMany), static_cast<int>(full.error));
  TEST_ASSERT_EQUAL_STRING("sensors", full.field);
  grenton::devices::clear_list(list);
  add_named(list, "DIGITAL_INPUT_MINI_FM", 1001);
  add_named(list, "DIGITAL_INPUT_MINI_FM", 1002);
  for (uint32_t i = 0; i < 4; ++i)
  {
    add_named(list, "ONE_WIRE", 5000 + i, 1002);
  }
  for (uint32_t i = 0; i < 5; ++i)
  {
    add_named(list, "ONE_WIRE", 6000 + i, 1001);
  }
  expect_error(Error::TooMany, "sensors", grenton::devices::validate(kCluSn, list));
  grenton::devices::clear_list(list);
  grenton::devices::set_limits(grenton::devices::Limits{2, 9, 8});
  add_named(list, "DIGITAL_INPUT_MINI_FM", 1001);
  for (uint32_t i = 0; i < 9; ++i)
  {
    add_named(list, "ONE_WIRE", 5000 + i, 1001);
  }
  const grenton::devices::ValidationResult hub = grenton::devices::validate(kCluSn, list);
  expect_error(Error::HubFull, "modules[9].hub", hub);
  char text[96];
  grenton::devices::describe_error(hub, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("czujnik 1-Wire: najwyżej 8 czujników na jednym module", text);
  grenton::devices::clear_list(list);
  grenton::devices::set_limits(grenton::devices::Limits{});
}

// GATE mode keeps the module list dormant (devices.json neither read nor written, no default module); the CLU
// identity uses all three.
void test_list_policy_keeps_list_untouched_in_gate_mode()
{
  const grenton::devices::ListPolicy gate = grenton::devices::list_policy(true);
  TEST_ASSERT_FALSE(gate.load_file);
  TEST_ASSERT_FALSE(gate.default_module);
  TEST_ASSERT_FALSE(gate.accept_put);
  const grenton::devices::ListPolicy clu = grenton::devices::list_policy(false);
  TEST_ASSERT_TRUE(clu.load_file);
  TEST_ASSERT_TRUE(clu.default_module);
  TEST_ASSERT_TRUE(clu.accept_put);
}

// The port 24 TF-Bus requests per catalogue type: FORCE_GET_STATUS forces the voltage of IO_MODULE_DIN_8 only; RESET
// resets the IO8 outputs and inputs, reports the voltage of IO8 and the mini, resets the ANALOG_DIN outputs; the
// SmartPanel and unknown types do nothing.
void test_bus_request_effects()
{
  TEST_ASSERT_TRUE(grenton::devices::force_status_effect("IO_MODULE_DIN_8").supply_report);
  TEST_ASSERT_FALSE(grenton::devices::force_status_effect("DIGITAL_INPUT_MINI_FM").supply_report);
  TEST_ASSERT_FALSE(grenton::devices::force_status_effect("ANALOG_DIN").supply_report);
  TEST_ASSERT_FALSE(grenton::devices::force_status_effect(nullptr).supply_report);
  const grenton::devices::BusRequestEffect io8 = grenton::devices::reset_effect("IO_MODULE_DIN_8");
  TEST_ASSERT_TRUE(io8.io8_reset && io8.supply_report && !io8.analog_out_reset);
  const grenton::devices::BusRequestEffect mini = grenton::devices::reset_effect("DIGITAL_INPUT_MINI_FM");
  TEST_ASSERT_TRUE(!mini.io8_reset && mini.supply_report && !mini.analog_out_reset);
  const grenton::devices::BusRequestEffect ana = grenton::devices::reset_effect("ANALOG_DIN");
  TEST_ASSERT_TRUE(!ana.io8_reset && !ana.supply_report && ana.analog_out_reset);
  const grenton::devices::BusRequestEffect sp = grenton::devices::reset_effect("SMART_PANEL_FM_4");
  TEST_ASSERT_TRUE(!sp.io8_reset && !sp.supply_report && !sp.analog_out_reset);
  TEST_ASSERT_FALSE(grenton::devices::reset_effect(nullptr).supply_report);
}

// port_is_input: the DIN ports of IO_MODULE_DIN_8 and DIGITAL_INPUT_MINI_FM are inputs; a DOUT, the supply voltage, an
// unknown port or type is not (Z-717 factory inputs).
void test_port_is_input()
{
  TEST_ASSERT_TRUE(grenton::devices::port_is_input("IO_MODULE_DIN_8", "din0"));
  TEST_ASSERT_TRUE(grenton::devices::port_is_input("DIGITAL_INPUT_MINI_FM", "din1"));
  TEST_ASSERT_FALSE(grenton::devices::port_is_input("IO_MODULE_DIN_8", "dout0"));
  TEST_ASSERT_FALSE(grenton::devices::port_is_input("IO_MODULE_DIN_8", "nope"));
  TEST_ASSERT_FALSE(grenton::devices::port_is_input("NOPE", "din0"));
  TEST_ASSERT_FALSE(grenton::devices::port_is_input("IO_MODULE_DIN_8", nullptr));
}

// type_name_of_hw: the four TF-Bus / 1-Wire types of the catalogue by their hardware type; nothing for another one.
void test_type_name_of_hw()
{
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", grenton::devices::type_name_of_hw(0x1e));
  TEST_ASSERT_EQUAL_STRING("DIGITAL_INPUT_MINI_FM", grenton::devices::type_name_of_hw(0x37));
  TEST_ASSERT_EQUAL_STRING("ONE_WIRE", grenton::devices::type_name_of_hw(0xff));
  TEST_ASSERT_EQUAL_STRING("ANALOG_DIN", grenton::devices::type_name_of_hw(0x19));
  TEST_ASSERT_NULL(grenton::devices::type_name_of_hw(0x42));
}

// Z-772: applies `body` once parsed whole and once parsed through put_filter() (with restore_modules_kind() fed the
// first byte of the raw `modules` value) onto `base`; both must give the same result and the same list.
void expect_filtered_same(const List &base, const char *body, char modules_first)
{
  JsonDocument raw;
  TEST_ASSERT_TRUE_MESSAGE(deserializeJson(raw, body) == DeserializationError::Ok, body);
  JsonDocument filter;
  grenton::devices::put_filter(filter);
  JsonDocument filtered;
  TEST_ASSERT_TRUE_MESSAGE(deserializeJson(filtered, body, DeserializationOption::Filter(filter)) ==
                               DeserializationError::Ok,
                           body);
  grenton::devices::restore_modules_kind(filtered.as<JsonObject>(), modules_first);
  List out_raw = grenton::devices::make_empty();
  List out_filtered = grenton::devices::make_empty();
  const grenton::devices::ValidationResult a =
      grenton::devices::apply_json(kCluSn, base, raw.as<JsonObjectConst>(), out_raw);
  const grenton::devices::ValidationResult b =
      grenton::devices::apply_json(kCluSn, base, filtered.as<JsonObjectConst>(), out_filtered);
  TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(a.error), static_cast<int>(b.error), body);
  TEST_ASSERT_EQUAL_STRING_MESSAGE(a.field, b.field, body);
  JsonDocument ja;
  JsonDocument jb;
  grenton::devices::to_json(out_raw, ja.to<JsonObject>());
  grenton::devices::to_json(out_filtered, jb.to<JsonObject>());
  std::string sa;
  std::string sb;
  serializeJson(ja, sa);
  serializeJson(jb, sb);
  TEST_ASSERT_EQUAL_STRING_MESSAGE(sa.c_str(), sb.c_str(), body);
}

// Z-772: the filtered parse of a client write gives apply_json() the same answer as the whole body: a GET reply sent
// back (type catalogue, tree names, other root members), a stale rev, a bad schema, modules of every wrong kind and
// a module that is not an object.
void test_put_filter_same_result()
{
  List base = grenton::devices::make_empty();
  TEST_ASSERT_TRUE(grenton::devices::add_module(base, kCluSn, "IO_MODULE_DIN_8").ok());
  JsonDocument stored;
  grenton::devices::to_json(base, stored.to<JsonObject>());
  JsonDocument get;
  get["schema"] = 1;
  get["panel_sn"] = kCluSn;
  get["types"].add<JsonObject>()["name"] = "IO_MODULE_DIN_8";
  get["fixed"] = false;
  get["rev"] = base.rev;
  get["modules"] = stored["modules"];
  get["modules"][0]["names"]["din0"] = "x_DIN_01";
  get["modules"][0]["name"] = "renamed";
  std::string body;
  serializeJson(get, body);
  expect_filtered_same(base, body.c_str(), '[');
  get["rev"] = base.rev + 1;
  body.clear();
  serializeJson(get, body);
  expect_filtered_same(base, body.c_str(), '[');
  expect_filtered_same(base, "{\"schema\":2,\"rev\":0,\"modules\":[]}", '[');
  expect_filtered_same(base, "{\"schema\":1,\"modules\":\"x\"}", '"');
  expect_filtered_same(base, "{\"schema\":1,\"modules\":{\"a\":[1]}}", '{');
  expect_filtered_same(base, "{\"schema\":1,\"modules\":7}", '7');
  expect_filtered_same(base, "{\"schema\":1,\"modules\":true}", 't');
  expect_filtered_same(base, "{\"schema\":1,\"modules\":null}", 'n');
  expect_filtered_same(base, "{\"schema\":1}", '\0');
  expect_filtered_same(base, "{\"schema\":1,\"modules\":[1,{\"type\":\"IO_MODULE_DIN_8\"}]}", '[');
  expect_filtered_same(base, "{\"schema\":1,\"modules\":[[{\"type\":\"IO_MODULE_DIN_8\"}]]}", '[');
}

// Z-772: early refusal only for schema 1 and a plain-digit rev other than the list's; every other text waits for
// the whole body.
void test_stale_rev_early()
{
  TEST_ASSERT_TRUE(grenton::devices::stale_rev_early("1", "1", 2));
  TEST_ASSERT_TRUE(grenton::devices::stale_rev_early("1", "0", 2));
  TEST_ASSERT_TRUE(grenton::devices::stale_rev_early("1", "4294967295", 2));
  TEST_ASSERT_TRUE(grenton::devices::stale_rev_early("1", "9999999999", 2));
  TEST_ASSERT_FALSE(grenton::devices::stale_rev_early("1", "2", 2));
  TEST_ASSERT_FALSE(grenton::devices::stale_rev_early("1", "4294967295", 4294967295u));
  TEST_ASSERT_FALSE(grenton::devices::stale_rev_early(nullptr, "1", 2));
  TEST_ASSERT_FALSE(grenton::devices::stale_rev_early("1", nullptr, 2));
  TEST_ASSERT_FALSE(grenton::devices::stale_rev_early("2", "1", 2));
  TEST_ASSERT_FALSE(grenton::devices::stale_rev_early("1.0", "1", 2));
  TEST_ASSERT_FALSE(grenton::devices::stale_rev_early("1", "", 2));
  TEST_ASSERT_FALSE(grenton::devices::stale_rev_early("1", "01", 2));
  TEST_ASSERT_FALSE(grenton::devices::stale_rev_early("1", "-1", 2));
  TEST_ASSERT_FALSE(grenton::devices::stale_rev_early("1", "1.5", 2));
  TEST_ASSERT_FALSE(grenton::devices::stale_rev_early("1", "1e3", 2));
  TEST_ASSERT_FALSE(grenton::devices::stale_rev_early("1", "12345678901", 2));
  TEST_ASSERT_FALSE(grenton::devices::stale_rev_early("1", "null", 2));
}

// sn_from_mac: the last four MAC bytes, big-endian.
void test_sn_from_mac_last_four_bytes()
{
  const uint8_t mac[6] = {0xaa, 0xbb, 0x12, 0x34, 0x56, 0x78};
  TEST_ASSERT_EQUAL_HEX32(0x12345678u, grenton::devices::sn_from_mac(mac));
}

// sn_from_mac: bit 31 is cleared.
void test_sn_from_mac_clears_bit_31()
{
  const uint8_t mac[6] = {0, 0, 0x92, 0x34, 0x56, 0x78};
  TEST_ASSERT_EQUAL_HEX32(0x12345678u, grenton::devices::sn_from_mac(mac));
}

// sn_from_mac: all-zero bytes give 1.
void test_sn_from_mac_zero_becomes_one()
{
  const uint8_t mac[6] = {0xff, 0xff, 0, 0, 0, 0};
  TEST_ASSERT_EQUAL_UINT32(1u, grenton::devices::sn_from_mac(mac));
}

// sn_from_mac: 0x80000000 masks to 0 and so gives 1.
void test_sn_from_mac_0x80000000_becomes_one()
{
  const uint8_t mac[6] = {0, 0, 0x80, 0, 0, 0};
  TEST_ASSERT_EQUAL_UINT32(1u, grenton::devices::sn_from_mac(mac));
}

// sn_from_mac: all-ones bytes give kSnMax.
void test_sn_from_mac_max_is_ksnmax()
{
  const uint8_t mac[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
  TEST_ASSERT_EQUAL_UINT32(grenton::devices::kSnMax, grenton::devices::sn_from_mac(mac));
}

// ------------------------------------------------------------------ automatic binding (A-131)

namespace
{

using grenton::devices::AutoBind;
using grenton::devices::SensorBind;

// The bind input of a thermometer with SN `sn` and ROM text `rom` ("1W <rom>", "onewire/<rom>"); the texts live in
// the caller's buffers.
SensorBind bind_of(uint32_t sn, const char *rom, char (&name)[40], char (&target)[40])
{
  std::snprintf(name, sizeof name, "1W %s", rom);
  std::snprintf(target, sizeof target, "onewire/%s", rom);
  return SensorBind{sn, name, target};
}

// `n` ONE_WIRE sensors on hub `hub` with SNs from `first`.
void add_sensors(List &list, uint32_t hub, int n, uint32_t first)
{
  for (int i = 0; i < n; ++i)
  {
    add_named(list, "ONE_WIRE", first + static_cast<uint32_t>(i), hub);
  }
}

// Asserts the result of auto_bind_sensor().
void expect_bind(AutoBind want, AutoBind got)
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(want), static_cast<int>(got));
}

} // namespace

// Added: the entry goes to the first hub (list order) with its SN, name "1W <rom>", hub and port temp bound to
// "onewire/<rom>"; it validates and survives the JSON round trip.
void test_auto_bind_added_round_trip()
{
  List list = grenton::devices::make_empty();
  add_named(list, "IO_MODULE_DIN_8", 100);
  add_named(list, "DIGITAL_INPUT_MINI_FM", 200);
  add_named(list, "ANALOG_DIN", 300);
  char name[40];
  char target[40];
  expect_bind(AutoBind::Added,
              grenton::devices::auto_bind_sensor(list, bind_of(3069829962u, "28b4c73bb222074a", name, target)));
  TEST_ASSERT_EQUAL_UINT8(4, list.count);
  const grenton::devices::Module &m = list.modules[3];
  TEST_ASSERT_EQUAL_STRING("ONE_WIRE", m.type);
  TEST_ASSERT_EQUAL_UINT32(3069829962u, m.sn);
  TEST_ASSERT_EQUAL_UINT32(200, m.hub);
  TEST_ASSERT_EQUAL_STRING("1W 28b4c73bb222074a", m.name);
  TEST_ASSERT_EQUAL_STRING("onewire/28b4c73bb222074a", m.target[0]);
  TEST_ASSERT_TRUE(grenton::devices::validate(kCluSn, list).ok());
  JsonDocument doc;
  grenton::devices::to_json(list, doc.to<JsonObject>());
  List back;
  TEST_ASSERT_TRUE(grenton::devices::apply_json(kCluSn, grenton::devices::make_empty(), doc.as<JsonObjectConst>(),
                                                back, false).ok());
  TEST_ASSERT_EQUAL_UINT8(4, back.count);
  TEST_ASSERT_EQUAL_UINT32(200, back.modules[3].hub);
  TEST_ASSERT_EQUAL_STRING("onewire/28b4c73bb222074a", back.modules[3].target[0]);
  TEST_ASSERT_EQUAL_STRING("added", grenton::devices::autobind_reason(AutoBind::Added));
}

// Known: a port that already names the target (also on another module type), or a module with the SN; the list
// stays as it was.
void test_auto_bind_known()
{
  List list = grenton::devices::make_empty();
  add_named(list, "DIGITAL_INPUT_MINI_FM", 200);
  grenton::devices::Module &s = add(list, "ONE_WIRE", 777, 200);
  std::snprintf(s.target[0], sizeof s.target[0], "onewire/28b4c73bb222074a");
  char name[40];
  char target[40];
  expect_bind(AutoBind::Known,
              grenton::devices::auto_bind_sensor(list, bind_of(1, "28b4c73bb222074a", name, target)));
  expect_bind(AutoBind::Known,
              grenton::devices::auto_bind_sensor(list, bind_of(777, "2800000000000001", name, target)));
  TEST_ASSERT_EQUAL_UINT8(2, list.count);
  TEST_ASSERT_EQUAL_STRING("known", grenton::devices::autobind_reason(AutoBind::Known));
}

// NoHub: no hub module at all (empty list, or only an IO_MODULE_DIN_8); nothing added.
void test_auto_bind_no_hub()
{
  List list = grenton::devices::make_empty();
  char name[40];
  char target[40];
  expect_bind(AutoBind::NoHub, grenton::devices::auto_bind_sensor(list, bind_of(5, "2800000000000005", name, target)));
  add_named(list, "IO_MODULE_DIN_8", 100);
  expect_bind(AutoBind::NoHub, grenton::devices::auto_bind_sensor(list, bind_of(5, "2800000000000005", name, target)));
  TEST_ASSERT_EQUAL_UINT8(1, list.count);
  TEST_ASSERT_EQUAL_STRING("no_hub", grenton::devices::autobind_reason(AutoBind::NoHub));
}

// Per hub (25, A-30): a hub with 24 sensors takes the 25th; with 25 the next goes to the second hub; with both full
// HubFull and nothing added.
void test_auto_bind_hub_limit()
{
  TEST_ASSERT_EQUAL_UINT(25, grenton::devices::limits().sensors_per_hub);
  List list = grenton::devices::make_empty();
  add_named(list, "DIGITAL_INPUT_MINI_FM", 200);
  add_sensors(list, 200, 24, 1000);
  char name[40];
  char target[40];
  expect_bind(AutoBind::Added, grenton::devices::auto_bind_sensor(list, bind_of(5, "2800000000000005", name, target)));
  TEST_ASSERT_EQUAL_UINT32(200, list.modules[list.count - 1].hub);
  TEST_ASSERT_TRUE(grenton::devices::validate(kCluSn, list).ok());
  expect_bind(AutoBind::HubFull,
              grenton::devices::auto_bind_sensor(list, bind_of(6, "2800000000000006", name, target)));
  TEST_ASSERT_EQUAL_UINT8(26, list.count);
  add_named(list, "ANALOG_DIN", 300);
  expect_bind(AutoBind::Added, grenton::devices::auto_bind_sensor(list, bind_of(6, "2800000000000006", name, target)));
  TEST_ASSERT_EQUAL_UINT32(300, list.modules[list.count - 1].hub);
  add_sensors(list, 300, 24, 2000);
  expect_bind(AutoBind::HubFull,
              grenton::devices::auto_bind_sensor(list, bind_of(7, "2800000000000007", name, target)));
  TEST_ASSERT_EQUAL_STRING("hub_full", grenton::devices::autobind_reason(AutoBind::HubFull));
}

// Whole list (160 sensors, F-91): 159 take one more, 160 refuse with ListFull (also with room on a hub); a board
// limit below the CLU bound counts the same way.
void test_auto_bind_list_limit()
{
  List list = grenton::devices::make_empty();
  for (uint32_t h = 0; h < 7; ++h)
  {
    add(list, "DIGITAL_INPUT_MINI_FM", 200 + h);
  }
  for (uint32_t h = 0; h < 7; ++h)
  {
    add_sensors(list, 200 + h, h < 6 ? 25 : 9, 1000 + h * 100);
  }
  size_t bus = 0;
  size_t sensors = 0;
  grenton::devices::count_kinds(list, bus, sensors);
  TEST_ASSERT_EQUAL_size_t(159, sensors);
  char name[40];
  char target[40];
  expect_bind(AutoBind::Added, grenton::devices::auto_bind_sensor(list, bind_of(5, "2800000000000005", name, target)));
  expect_bind(AutoBind::ListFull,
              grenton::devices::auto_bind_sensor(list, bind_of(6, "2800000000000006", name, target)));
  TEST_ASSERT_EQUAL_UINT8(167, list.count);
  TEST_ASSERT_EQUAL_STRING("list_full", grenton::devices::autobind_reason(AutoBind::ListFull));
  grenton::devices::set_limits(grenton::devices::Limits{48, 2, 25});
  List small = grenton::devices::make_empty();
  add(small, "DIGITAL_INPUT_MINI_FM", 200);
  add_sensors(small, 200, 1, 1000);
  expect_bind(AutoBind::Added, grenton::devices::auto_bind_sensor(small, bind_of(5, "2800000000000005", name, target)));
  expect_bind(AutoBind::ListFull,
              grenton::devices::auto_bind_sensor(small, bind_of(6, "2800000000000006", name, target)));
  grenton::devices::set_limits(grenton::devices::Limits{});
}

// NoMemory: the allocator refuses the grown array; the list stays.
void test_auto_bind_no_memory()
{
  List list = grenton::devices::make_empty();
  add_named(list, "DIGITAL_INPUT_MINI_FM", 200);
  grenton::devices::set_allocator(&refusing_alloc, &std::free);
  s_refuse = true;
  char name[40];
  char target[40];
  const AutoBind r = grenton::devices::auto_bind_sensor(list, bind_of(5, "2800000000000005", name, target));
  s_refuse = false;
  grenton::devices::set_allocator(nullptr, nullptr);
  expect_bind(AutoBind::NoMemory, r);
  TEST_ASSERT_EQUAL_UINT8(1, list.count);
  TEST_ASSERT_EQUAL_STRING("no_memory", grenton::devices::autobind_reason(AutoBind::NoMemory));
  TEST_ASSERT_EQUAL_STRING("save_failed", grenton::devices::autobind_reason(AutoBind::SaveFailed));
}

namespace
{

// has_object of the new_sensor() tests: the project has an object only for SN 42.
bool object_42(uint32_t sn)
{
  return sn == 42;
}

} // namespace

// new_sensor: a ONE_WIRE entry bound to the bus without a project object is new (its ROM text returned); one with
// an object, one fed from MQTT, an unbound one and a hub are not; without a project every bus sensor is new.
void test_auto_bind_new_sensor()
{
  List list = grenton::devices::make_empty();
  add_named(list, "DIGITAL_INPUT_MINI_FM", 200);
  grenton::devices::Module &a = add(list, "ONE_WIRE", 41, 200);
  std::snprintf(a.target[0], sizeof a.target[0], "onewire/28b4c73bb222074a");
  grenton::devices::Module &b = add(list, "ONE_WIRE", 42, 200);
  std::snprintf(b.target[0], sizeof b.target[0], "onewire/2800000000000001");
  grenton::devices::Module &c = add(list, "ONE_WIRE", 43, 200);
  std::snprintf(c.target[0], sizeof c.target[0], "mqtt/t1");
  add(list, "ONE_WIRE", 44, 200);
  char rom[17] = {};
  TEST_ASSERT_TRUE(grenton::devices::new_sensor(list.modules[1], &object_42, rom, sizeof rom));
  TEST_ASSERT_EQUAL_STRING("28b4c73bb222074a", rom);
  TEST_ASSERT_FALSE(grenton::devices::new_sensor(list.modules[2], &object_42, rom, sizeof rom));
  TEST_ASSERT_FALSE(grenton::devices::new_sensor(list.modules[3], &object_42, rom, sizeof rom));
  TEST_ASSERT_FALSE(grenton::devices::new_sensor(list.modules[4], &object_42, rom, sizeof rom));
  TEST_ASSERT_FALSE(grenton::devices::new_sensor(list.modules[0], &object_42, rom, sizeof rom));
  TEST_ASSERT_TRUE(grenton::devices::new_sensor(list.modules[2], nullptr, rom, sizeof rom));
  TEST_ASSERT_EQUAL_STRING("2800000000000001", rom);
}

// check_auto_bind on a board without a module set: validate() decides (a sensor past the hub limit is refused).
void test_auto_bind_check_validates()
{
  List base = grenton::devices::make_empty();
  add_named(base, "DIGITAL_INPUT_MINI_FM", 200);
  List next;
  TEST_ASSERT_TRUE(grenton::devices::copy_list(base, next));
  add_sensors(next, 200, 25, 1000);
  TEST_ASSERT_TRUE(grenton::devices::check_auto_bind(kCluSn, base, next).ok());
  add_sensors(next, 200, 1, 2000);
  expect_error(Error::HubFull, "modules[26].hub", grenton::devices::check_auto_bind(kCluSn, base, next));
}

// A failed save turns only Added into SaveFailed; every result but Added and Known is listed as unbound.
void test_auto_bind_save_failed_outcome()
{
  expect_bind(AutoBind::SaveFailed, grenton::devices::bind_outcome(AutoBind::Added, false));
  expect_bind(AutoBind::Added, grenton::devices::bind_outcome(AutoBind::Added, true));
  expect_bind(AutoBind::NoHub, grenton::devices::bind_outcome(AutoBind::NoHub, false));
  expect_bind(AutoBind::Known, grenton::devices::bind_outcome(AutoBind::Known, false));
  TEST_ASSERT_FALSE(grenton::devices::listed_unbound(AutoBind::Added));
  TEST_ASSERT_FALSE(grenton::devices::listed_unbound(AutoBind::Known));
  TEST_ASSERT_TRUE(grenton::devices::listed_unbound(AutoBind::SaveFailed));
  TEST_ASSERT_TRUE(grenton::devices::listed_unbound(AutoBind::HubFull));
}

// Op. 2026-12-02: without any hub module and with create_hub, a DIGITAL_INPUT_MINI_FM with the first free default SN
// (slot 1 here: the IO module has SN 100) and no bound input is added, the sensor goes onto it, and the list validates.
void test_auto_bind_creates_hub()
{
  List list = grenton::devices::make_empty();
  add_named(list, "IO_MODULE_DIN_8", 100);
  char name[40];
  char target[40];
  SensorBind in = bind_of(5, "2800000000000005", name, target);
  in.create_hub = true;
  in.clu_sn = kCluSn;
  uint32_t hub = 0;
  expect_bind(AutoBind::Added, grenton::devices::auto_bind_sensor(list, in, &hub));
  TEST_ASSERT_EQUAL_UINT32(grenton::devices::default_sn(kCluSn, 1), hub);
  TEST_ASSERT_EQUAL_UINT8(3, list.count);
  TEST_ASSERT_EQUAL_STRING("DIGITAL_INPUT_MINI_FM", list.modules[1].type);
  TEST_ASSERT_EQUAL_UINT32(hub, list.modules[1].sn);
  for (uint8_t p = 0; p < list.modules[1].port_count; ++p)
  {
    TEST_ASSERT_EQUAL_STRING("", list.modules[1].target[p]);
  }
  TEST_ASSERT_EQUAL_UINT32(hub, list.modules[2].hub);
  TEST_ASSERT_TRUE(grenton::devices::validate(kCluSn, list).ok());
  // A second sensor goes onto the same hub: no second hub.
  SensorBind more = bind_of(6, "2800000000000006", name, target);
  more.create_hub = true;
  more.clu_sn = kCluSn;
  expect_bind(AutoBind::Added, grenton::devices::auto_bind_sensor(list, more, &hub));
  TEST_ASSERT_EQUAL_UINT32(0, hub);
  TEST_ASSERT_EQUAL_UINT8(4, list.count);
}

// The hub takes the first free default SN: [hub clu+1, IO clu+2] minus the hub leaves a gap at clu+1, which the new
// hub fills (not clu+2, which the IO module has); a later module gets clu+3.
void test_auto_bind_hub_sn_fills_gap()
{
  List list = grenton::devices::make_empty();
  add_named(list, "IO_MODULE_DIN_8", grenton::devices::default_sn(kCluSn, 2));
  char name[40];
  char target[40];
  SensorBind in = bind_of(5, "2800000000000005", name, target);
  in.create_hub = true;
  in.clu_sn = kCluSn;
  uint32_t hub = 0;
  expect_bind(AutoBind::Added, grenton::devices::auto_bind_sensor(list, in, &hub));
  TEST_ASSERT_EQUAL_UINT32(grenton::devices::default_sn(kCluSn, 1), hub);
  TEST_ASSERT_TRUE(grenton::devices::validate(kCluSn, list).ok());
  TEST_ASSERT_EQUAL_UINT32(grenton::devices::default_sn(kCluSn, 3), grenton::devices::free_default_sn(kCluSn, list));
}

// The new hub fills the list to kMaxModules: the sensor has no room, ListFull, and the hub is taken off again.
void test_auto_bind_hub_fills_list()
{
  List list = grenton::devices::make_empty();
  for (uint32_t i = 0; i < grenton::devices::kMaxModules - 1; ++i)
  {
    add_named(list, "ONE_WIRE", 9000 + i, 0);
  }
  char name[40];
  char target[40];
  SensorBind in = bind_of(5, "2800000000000005", name, target);
  in.create_hub = true;
  in.clu_sn = kCluSn;
  grenton::devices::set_limits(grenton::devices::Limits{48, 255, 25});
  const AutoBind r = grenton::devices::auto_bind_sensor(list, in);
  grenton::devices::set_limits(grenton::devices::Limits{});
  expect_bind(AutoBind::ListFull, r);
  TEST_ASSERT_EQUAL_UINT8(grenton::devices::kMaxModules - 1, list.count);
}

// Every hub full (25): HubFull, no new hub even with create_hub.
void test_auto_bind_full_hub_no_new_hub()
{
  List list = grenton::devices::make_empty();
  add_named(list, "DIGITAL_INPUT_MINI_FM", 200);
  add_sensors(list, 200, 25, 1000);
  char name[40];
  char target[40];
  SensorBind in = bind_of(5, "2800000000000005", name, target);
  in.create_hub = true;
  in.clu_sn = kCluSn;
  uint32_t hub = 7;
  expect_bind(AutoBind::HubFull, grenton::devices::auto_bind_sensor(list, in, &hub));
  TEST_ASSERT_EQUAL_UINT32(0, hub);
  TEST_ASSERT_EQUAL_UINT8(26, list.count);
}

// The board module limit reached: the hub is refused (ListFull) and the list stays.
void test_auto_bind_create_hub_list_full()
{
  grenton::devices::set_limits(grenton::devices::Limits{1, 160, 25});
  List list = grenton::devices::make_empty();
  add_named(list, "IO_MODULE_DIN_8", 100);
  char name[40];
  char target[40];
  SensorBind in = bind_of(5, "2800000000000005", name, target);
  in.create_hub = true;
  in.clu_sn = kCluSn;
  const AutoBind r = grenton::devices::auto_bind_sensor(list, in);
  grenton::devices::set_limits(grenton::devices::Limits{});
  expect_bind(AutoBind::ListFull, r);
  TEST_ASSERT_EQUAL_UINT8(1, list.count);
}

namespace
{

// present() of the removal tests: only ROM 2800000000000001 answers.
bool answers_1(const char *rom)
{
  return std::strcmp(rom, "2800000000000001") == 0;
}

// A hub (SN 200) with a present bus sensor (SN 41), a lost one (42) and an MQTT one (43).
List removal_base()
{
  List list = grenton::devices::make_empty();
  add_named(list, "DIGITAL_INPUT_MINI_FM", 200);
  const char *targets[] = {"onewire/2800000000000001", "onewire/2800000000000002", "mqtt/t1"};
  for (uint32_t i = 0; i < 3; ++i)
  {
    grenton::devices::Module &m = add(list, "ONE_WIRE", 41 + i, 200);
    std::snprintf(m.target[0], sizeof m.target[0], "%s", targets[i]);
  }
  return list;
}

// `base` without module `skip`.
List without(const List &base, uint8_t skip)
{
  List out = grenton::devices::make_empty();
  for (uint8_t i = 0; i < base.count; ++i)
  {
    if (i == skip)
    {
      continue;
    }
    grenton::devices::Module &m = add(out, base.modules[i].type, base.modules[i].sn, base.modules[i].hub);
    std::snprintf(m.target[0], sizeof m.target[0], "%s", base.modules[i].target[0]);
  }
  return out;
}

} // namespace

// Op. 2026-12-02: removing a bus thermometer that answers is refused: SensorPresent without a field, the ROM in the
// Polish message.
void test_sensor_removal_present_refused()
{
  const List base = removal_base();
  const grenton::devices::ValidationResult r =
      grenton::devices::check_sensor_removal(base, without(base, 1), &answers_1);
  expect_error(Error::SensorPresent, "", r);
  char text[96];
  grenton::devices::describe_error(r, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("termometr 1-Wire 2800000000000001 odpowiada: odłącz go przed usunięciem", text);
  TEST_ASSERT_TRUE(std::strlen(text) < 80);
}

// A lost bus thermometer, an MQTT sensor, an unchanged list and a null present() pass.
void test_sensor_removal_lost_and_mqtt_allowed()
{
  const List base = removal_base();
  TEST_ASSERT_TRUE(grenton::devices::check_sensor_removal(base, without(base, 2), &answers_1).ok());
  TEST_ASSERT_TRUE(grenton::devices::check_sensor_removal(base, without(base, 3), &answers_1).ok());
  TEST_ASSERT_TRUE(grenton::devices::check_sensor_removal(base, without(base, 9), &answers_1).ok());
  TEST_ASSERT_TRUE(grenton::devices::check_sensor_removal(base, without(base, 1), nullptr).ok());
}

// Removing the hub takes its sensors with it: refused while one of them answers; allowed when none does.
void test_sensor_removal_hub_with_present_sensor()
{
  const List base = removal_base();
  const List empty = grenton::devices::make_empty();
  expect_error(Error::SensorPresent, "", grenton::devices::check_sensor_removal(base, empty, &answers_1));
  const List no_present = without(base, 1);
  TEST_ASSERT_TRUE(grenton::devices::check_sensor_removal(no_present, empty, &answers_1).ok());
}

// Unity entry point.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_put_filter_same_result);
  RUN_TEST(test_stale_rev_early);
  RUN_TEST(test_refresh_keeps_dout_value_when_list_changes);
  RUN_TEST(test_refresh_matches_values_by_serial_number);
  RUN_TEST(test_refresh_resets_everything_that_is_not_an_output);
  RUN_TEST(test_refresh_takes_targets_from_the_new_list);
  RUN_TEST(test_refresh_without_memory_keeps_old_state);
  RUN_TEST(test_copy_outputs_reuses_blocks);
  RUN_TEST(test_limits_48_modules_160_sensors);
  RUN_TEST(test_auto_bind_added_round_trip);
  RUN_TEST(test_auto_bind_known);
  RUN_TEST(test_auto_bind_no_hub);
  RUN_TEST(test_auto_bind_hub_limit);
  RUN_TEST(test_auto_bind_list_limit);
  RUN_TEST(test_auto_bind_no_memory);
  RUN_TEST(test_auto_bind_new_sensor);
  RUN_TEST(test_auto_bind_check_validates);
  RUN_TEST(test_auto_bind_save_failed_outcome);
  RUN_TEST(test_auto_bind_creates_hub);
  RUN_TEST(test_auto_bind_full_hub_no_new_hub);
  RUN_TEST(test_auto_bind_hub_sn_fills_gap);
  RUN_TEST(test_auto_bind_hub_fills_list);
  RUN_TEST(test_auto_bind_create_hub_list_full);
  RUN_TEST(test_sensor_removal_present_refused);
  RUN_TEST(test_sensor_removal_lost_and_mqtt_allowed);
  RUN_TEST(test_sensor_removal_hub_with_present_sensor);
  RUN_TEST(test_object_of_port_din_and_dout);
  RUN_TEST(test_port_of_object_din_and_dout);
  RUN_TEST(test_object_port_conversion_rejects_invalid);
  RUN_TEST(test_default_sn_matches_device_js);
  RUN_TEST(test_catalog_and_bus_identity);
  RUN_TEST(test_json_round_trip_and_rejections);
  RUN_TEST(test_missing_modules_keeps_base);
  RUN_TEST(test_target_max_33_and_slash);
  RUN_TEST(test_rev_increments_and_mismatch);
  RUN_TEST(test_apply_into_separate_list_keeps_base);
  RUN_TEST(test_save_then_load_from_file_keeps_rev);
  RUN_TEST(test_file_without_rev_loads_ok);
  RUN_TEST(test_put_with_stale_rev_is_rejected);
  RUN_TEST(test_binding_to_missing_channel_is_not_save_error);
  RUN_TEST(test_smart_panel_in_catalogue);
  RUN_TEST(test_smart_panel_sensor_ports);
  RUN_TEST(test_smart_panel_at_most_one);
  RUN_TEST(test_smart_panel_bus_identity);
  RUN_TEST(test_refresh_copies_hub);
  RUN_TEST(test_din_inertia_set_and_clear);
  RUN_TEST(test_din_value_set_and_reset);
  RUN_TEST(test_value_level_set);
  RUN_TEST(test_refresh_keeps_din_inertia);
  RUN_TEST(test_sensor_hub_type);
  RUN_TEST(test_unbound_supply_inputs);
  RUN_TEST(test_held_value_reports);
  RUN_TEST(test_count_kinds);
  RUN_TEST(test_module_type_not_on_board);
  RUN_TEST(test_type_mask_lists_board_types);
  RUN_TEST(test_board_limit_modules);
  RUN_TEST(test_board_limit_sensors);
  RUN_TEST(test_list_policy_keeps_list_untouched_in_gate_mode);
  RUN_TEST(test_bus_request_effects);
  RUN_TEST(test_port_is_input);
  RUN_TEST(test_type_name_of_hw);
  RUN_TEST(test_sn_from_mac_last_four_bytes);
  RUN_TEST(test_sn_from_mac_clears_bit_31);
  RUN_TEST(test_sn_from_mac_zero_becomes_one);
  RUN_TEST(test_sn_from_mac_0x80000000_becomes_one);
  RUN_TEST(test_sn_from_mac_max_is_ksnmax);
  return UNITY_END();
}

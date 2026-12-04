// Fixed module set tests (grenton_devices module_set.cpp): the starting list of a board with and without a set, the
// file load brought to the set, and the client writes a locked set (a board whose IO_MODULE_DIN_8 sits on two
// expanders, the layout of a relay board) and an unlocked set refuse or accept; a board without a set (Waveshare spec)
// keeps the configurable list; the KC868-A8 spec's own locked set refuses every binding change the web page used to
// offer (0.5.9: the page shows it read-only).
// Run: bash .claude/skills/openclu-coding/test.sh test_module_set
#include <unity.h>

#include <ArduinoJson.h>

#include <cstdio>
#include <cstring>

#include "bsp/boards/esp32s3_devkit/board_spec.h"
#include "bsp/boards/kc868_a2v3/board_spec.h"
#include "bsp/boards/kc868_a8/board_spec.h"
#include "bsp/boards/waveshare_s3_lcd43/board_spec.h"
#include "grenton_devices.h"
#include "sensor_autobind.h"

namespace devices = grenton::devices;
using devices::Error;
using devices::List;
using devices::ValidationResult;

namespace
{

constexpr uint32_t kCluSn = 100000002;

// Port bindings and module set of an unlocked test board: an IO_MODULE_DIN_8 with din0 bound, then a mini.
constexpr board_model::FixedBinding kOpenBindings[] = { { "din0", "esp32/gpio6" } };
constexpr board_model::FixedModule kOpenModules[] = {
  { "IO_MODULE_DIN_8", "IO_MODULE_DIN_8", kOpenBindings, 1 },
  { "DIGITAL_INPUT_MINI_FM", "DIGITAL_INPUT_MINI_FM", nullptr, 0 },
};
constexpr board_model::ModuleSet kOpenSet{ kOpenModules, 2, false, false };

// Open test board (ModuleSet::open, Z-794, the KC868-A2v3 layout): one IO_MODULE_DIN_8 with two outputs and two inputs
// bound by locked bindings, the set not locked, further modules allowed after it.
constexpr board_model::FixedBinding kGrowBindings[] = {
  { "dout0", "esp32/gpio40", true }, { "dout1", "esp32/gpio39", true }, { "din0", "esp32/gpio16", true },
  { "din1", "esp32/gpio17", true },
};
constexpr board_model::FixedModule kGrowModules[] = { { "IO_MODULE_DIN_8", "IO_MODULE_DIN_8", kGrowBindings, 4 } };
constexpr board_model::ModuleSet kGrowSet{ kGrowModules, 1, false, true, true };

// Locked test board: an IO_MODULE_DIN_8 with its outputs on relay channels rel/k1-k8 and its inputs on din/di1-di8,
// then a DIGITAL_INPUT_MINI_FM, the hub of every 1-Wire sensor, with unbound inputs.
constexpr board_model::FixedBinding kLockedBindings[] = {
  { "dout0", "rel/k1" }, { "dout1", "rel/k2" }, { "dout2", "rel/k3" }, { "dout3", "rel/k4" },
  { "dout4", "rel/k5" }, { "dout5", "rel/k6" }, { "dout6", "rel/k7" }, { "dout7", "rel/k8" },
  { "din0", "din/di1" }, { "din1", "din/di2" }, { "din2", "din/di3" }, { "din3", "din/di4" },
  { "din4", "din/di5" }, { "din5", "din/di6" }, { "din6", "din/di7" }, { "din7", "din/di8" },
};
constexpr board_model::FixedModule kLockedModules[] = {
  { "IO_MODULE_DIN_8", "IO_MODULE_DIN_8", kLockedBindings,
    static_cast<uint8_t>(sizeof kLockedBindings / sizeof kLockedBindings[0]) },
  { "DIGITAL_INPUT_MINI_FM", "DIGITAL_INPUT_MINI_FM", nullptr, 0 },
};
constexpr board_model::ModuleSet kLockedSet{ kLockedModules, 2, true, false };

// Locked open test board (op. 2026-11-09, Z-936): an INTERNAL_IO_MODULE_DIN_8 with the four KC868-A2v3 bindings (not
// marked locked: the locked set implies it) and a fixed hub INTERNAL_MINI; further modules may follow.
constexpr board_model::FixedModule kLockedOpenModules[] = {
  { "IO_MODULE_DIN_8", "INTERNAL_IO_MODULE_DIN_8", kLockedBindings, 4 },
  { "DIGITAL_INPUT_MINI_FM", "INTERNAL_MINI", nullptr, 0 },
};
constexpr board_model::ModuleSet kLockedOpenSet{ kLockedOpenModules, 2, true, false, true };

// Index of port `id` in module `m` of `list` (asserts that it exists).
uint8_t port_index(const List &list, uint8_t m, const char *id)
{
  for (uint8_t p = 0; p < list.modules[m].port_count; ++p)
  {
    devices::PortView view;
    if (devices::port_at(list.modules[m].type, p, view) && std::strcmp(view.id, id) == 0)
    {
      return p;
    }
  }
  TEST_FAIL_MESSAGE(id);
  return 0;
}

// Target of port `id` of module `m` of `list`.
const char *target_of(const List &list, uint8_t m, const char *id)
{
  return list.modules[m].target[port_index(list, m, id)];
}

// Applies `doc` as a client write (check_rev) onto `base`.
ValidationResult put(const List &base, const JsonDocument &doc, List &out)
{
  return devices::apply_json(kCluSn, base, doc.as<JsonObjectConst>(), out);
}

// Serialises `list` into `doc` (the body a page would send back unchanged).
void body_of(const List &list, JsonDocument &doc)
{
  devices::to_json(list, doc.to<JsonObject>());
}

// Asserts error and field of `got`.
void expect(Error error, const char *field, const ValidationResult &got)
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(error), static_cast<int>(got.error));
  TEST_ASSERT_EQUAL_STRING(field, got.field);
}

// The default list of the locked board with one sensor bound on the mini (`base`).
void locked_with_sensor(List &base)
{
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  JsonDocument doc;
  body_of(base, doc);
  JsonObject s = doc["modules"].add<JsonObject>();
  s["type"] = "ONE_WIRE";
  s["sn"] = 3000000001u;
  s["hub"] = base.modules[1].sn;
  s["name"] = "1W 28b4c73bb222074a";
  s["ports"]["temp"] = "onewire/28b4c73bb222074a";
  List next;
  TEST_ASSERT_TRUE(put(base, doc, next).ok());
  base = std::move(next);
}

} // namespace

// Each test starts without a set and with the CLU limits.
void setUp()
{
  devices::set_module_set(board_model::ModuleSet{ nullptr, 0, false, false, false });
  devices::set_limits(devices::Limits{});
}

// The set is cleared after every test so no other test sees it.
void tearDown()
{
  devices::set_module_set(board_model::ModuleSet{ nullptr, 0, false, false, false });
}

// A board without a set (Waveshare spec): the default list is empty like a CLU with an empty bus (P-8,
// op. 2026-10-13), and a write may add modules and bind their ports as before.
void test_board_without_set_keeps_configurable_list()
{
  devices::set_module_set(board_spec::waveshare_s3_lcd43::kSpec.module_set);
  TEST_ASSERT_EQUAL_UINT(0, devices::module_set().count);
  List base;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  TEST_ASSERT_EQUAL_UINT(0, base.count);
  JsonDocument doc;
  body_of(base, doc);
  JsonObject din = doc["modules"].to<JsonArray>().add<JsonObject>();
  din["type"] = "IO_MODULE_DIN_8";
  din["sn"] = devices::default_sn(kCluSn, 1);
  din["name"] = "Wejścia";
  din["ports"]["din0"] = "esp32/gpio6";
  JsonObject added = doc["modules"].add<JsonObject>();
  added["type"] = "ANALOG_DIN";
  added["sn"] = 777;
  added["name"] = "A";
  List next;
  TEST_ASSERT_TRUE(put(base, doc, next).ok());
  TEST_ASSERT_EQUAL_UINT(2, next.count);
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", next.modules[0].type);
  TEST_ASSERT_EQUAL_STRING("esp32/gpio6", target_of(next, 0, "din0"));
}

// Locked board: the default list is IO_MODULE_DIN_8 (slot 1) and DIGITAL_INPUT_MINI_FM (slot 2), named after their
// types, DOUT1-8 on rel/k1..k8, DIN1-8 on din/di1..di8, the mini and the supply voltage ports unbound.
void test_locked_default_list_is_the_board_table()
{
  devices::set_module_set(kLockedSet, devices::kFixedSetHooks);
  List list;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, list).ok());
  TEST_ASSERT_EQUAL_UINT(2, list.count);
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", list.modules[0].type);
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", list.modules[0].name);
  TEST_ASSERT_EQUAL_UINT32(devices::default_sn(kCluSn, 1), list.modules[0].sn);
  TEST_ASSERT_EQUAL_STRING("DIGITAL_INPUT_MINI_FM", list.modules[1].type);
  TEST_ASSERT_EQUAL_UINT32(devices::default_sn(kCluSn, 2), list.modules[1].sn);
  char id[8];
  char want[8];
  for (unsigned i = 0; i < 8; ++i)
  {
    std::snprintf(id, sizeof id, "dout%u", i);
    std::snprintf(want, sizeof want, "rel/k%u", i + 1);
    TEST_ASSERT_EQUAL_STRING(want, target_of(list, 0, id));
    std::snprintf(id, sizeof id, "din%u", i);
    std::snprintf(want, sizeof want, "din/di%u", i + 1);
    TEST_ASSERT_EQUAL_STRING(want, target_of(list, 0, id));
  }
  TEST_ASSERT_EQUAL_STRING("", target_of(list, 0, "voltage"));
  TEST_ASSERT_EQUAL_STRING("", target_of(list, 1, "din0"));
  TEST_ASSERT_EQUAL_STRING("", target_of(list, 1, "din1"));
  TEST_ASSERT_TRUE(devices::validate(kCluSn, list).ok());
}

// Locked board, file load: other modules are dropped, the locked table replaces changed bindings and names, and a
// sensor of a dropped hub moves to the mini.
void test_locked_file_load_is_brought_to_the_set()
{
  devices::set_module_set(kLockedSet, devices::kFixedSetHooks);
  char json[512];
  std::snprintf(json, sizeof json,
                "{\"schema\":1,\"rev\":7,\"modules\":["
                "{\"type\":\"IO_MODULE_DIN_8\",\"sn\":%lu,\"name\":\"X\",\"ports\":{\"din0\":\"esp32/gpio13\"}},"
                "{\"type\":\"ANALOG_DIN\",\"sn\":555,\"name\":\"A\"},"
                "{\"type\":\"ONE_WIRE\",\"sn\":3000000001,\"hub\":555,\"name\":\"1W\","
                "\"ports\":{\"temp\":\"onewire/28b4c73bb222074a\"}}]}",
                static_cast<unsigned long>(devices::default_sn(kCluSn, 1)));
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, json) == DeserializationError::Ok);
  devices::OrphanFix orphans;
  List out;
  TEST_ASSERT_TRUE(
      devices::apply_json(kCluSn, List{}, doc.as<JsonObjectConst>(), out, false, &orphans).ok());
  TEST_ASSERT_EQUAL_UINT(3, out.count);
  TEST_ASSERT_EQUAL_UINT32(7, out.rev);
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", out.modules[0].name);
  TEST_ASSERT_EQUAL_STRING("din/di1", target_of(out, 0, "din0"));
  TEST_ASSERT_EQUAL_STRING("DIGITAL_INPUT_MINI_FM", out.modules[1].type);
  TEST_ASSERT_EQUAL_STRING("ONE_WIRE", out.modules[2].type);
  TEST_ASSERT_EQUAL_UINT32(out.modules[1].sn, out.modules[2].hub);
  TEST_ASSERT_EQUAL_STRING("onewire/28b4c73bb222074a", target_of(out, 2, "temp"));
  TEST_ASSERT_EQUAL_UINT(1, orphans.moved);
}

// Locked board, client writes: an unchanged body passes; a changed binding, a bound mini input, a renamed module,
// another SN, an added module and a missing module are refused with their fields.
void test_locked_write_refuses_changes()
{
  devices::set_module_set(kLockedSet, devices::kFixedSetHooks);
  List base;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  List next;
  JsonDocument doc;
  body_of(base, doc);
  TEST_ASSERT_TRUE(put(base, doc, next).ok());

  body_of(base, doc);
  doc["modules"][0]["ports"]["din0"] = "esp32/gpio13";
  expect(Error::FixedBinding, "modules[0].ports.din0", put(base, doc, next));
  body_of(base, doc);
  doc["modules"][0]["ports"].remove("dout7");
  expect(Error::FixedBinding, "modules[0].ports.dout7", put(base, doc, next));
  body_of(base, doc);
  doc["modules"][1]["ports"]["din0"] = "esp32/gpio32";
  expect(Error::FixedBinding, "modules[1].ports.din0", put(base, doc, next));
  body_of(base, doc);
  doc["modules"][1]["name"] = "Mini";
  expect(Error::FixedModules, "modules[1].name", put(base, doc, next));
  body_of(base, doc);
  doc["modules"][1]["sn"] = 12345;
  expect(Error::FixedModules, "modules[1]", put(base, doc, next));
  body_of(base, doc);
  JsonObject added = doc["modules"].add<JsonObject>();
  added["type"] = "IO_MODULE_DIN_8";
  added["sn"] = 777;
  added["name"] = "IO_MODULE_DIN_8";
  expect(Error::FixedModules, "modules[2]", put(base, doc, next));
  body_of(base, doc);
  doc["modules"].remove(1);
  expect(Error::FixedModules, "modules", put(base, doc, next));
  char text[128];
  devices::describe_error(put(base, doc, next), text, sizeof text);
  TEST_ASSERT_EQUAL_STRING(
      "zestaw modułów tej płytki jest stały – nie można dodać, usunąć ani zmienić modułu", text);
}

// Locked board, sensors: a new sensor may be bound on the mini; a bound one cannot be removed, moved to another source
// or another hub.
void test_locked_sensors_stay_on_the_mini()
{
  devices::set_module_set(kLockedSet, devices::kFixedSetHooks);
  List base;
  locked_with_sensor(base);
  TEST_ASSERT_EQUAL_UINT(3, base.count);
  JsonDocument doc;
  List next;
  body_of(base, doc);
  doc["modules"].remove(2);
  expect(Error::FixedSensor, "modules[2]", put(base, doc, next));
  body_of(base, doc);
  doc["modules"][2]["ports"]["temp"] = "mqtt/t1";
  expect(Error::FixedSensor, "modules[2]", put(base, doc, next));
  body_of(base, doc);
  doc["modules"][2]["hub"] = base.modules[0].sn;
  expect(Error::FixedSensor, "modules[2]", put(base, doc, next));
  char text[128];
  body_of(base, doc);
  doc["modules"].remove(2);
  devices::describe_error(put(base, doc, next), text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("czujnik 1-Wire tej płytki nie może zostać odpięty ani przeniesiony", text);
}

// An unlocked set: the modules stay fixed (an added one is refused) but names and bindings follow the write, and a
// file load keeps the bindings of a module with the set's type and SN; a sensor may be removed.
void test_unlocked_set_keeps_user_bindings()
{
  devices::set_module_set(kOpenSet, devices::kFixedSetHooks);
  List base;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  TEST_ASSERT_EQUAL_STRING("esp32/gpio6", target_of(base, 0, "din0"));
  JsonDocument doc;
  List next;
  body_of(base, doc);
  doc["modules"][0]["ports"]["din0"] = "esp32/gpio7";
  doc["modules"][1]["name"] = "Mini";
  TEST_ASSERT_TRUE(put(base, doc, next).ok());
  TEST_ASSERT_EQUAL_STRING("esp32/gpio7", target_of(next, 0, "din0"));
  devices::OrphanFix orphans;
  List loaded;
  JsonDocument file;
  body_of(next, file);
  TEST_ASSERT_TRUE(devices::apply_json(kCluSn, List{}, file.as<JsonObjectConst>(), loaded, false, &orphans).ok());
  TEST_ASSERT_EQUAL_STRING("esp32/gpio7", target_of(loaded, 0, "din0"));
  TEST_ASSERT_EQUAL_STRING("Mini", loaded.modules[1].name);
  body_of(base, doc);
  JsonObject added = doc["modules"].add<JsonObject>();
  added["type"] = "ANALOG_DIN";
  added["sn"] = 777;
  added["name"] = "A";
  expect(Error::FixedModules, "modules[2]", put(base, doc, next));
}

// Adds a module of `type` with SN `sn` and name `name` at the end of the module array of `doc`.
void add_to(JsonDocument &doc, const char *type, uint32_t sn, const char *name)
{
  JsonObject added = doc["modules"].add<JsonObject>();
  added["type"] = type;
  added["sn"] = sn;
  added["name"] = name;
}

// Open set (Z-794): the default list is the fixed module with its table bindings; a write may add modules after it,
// rename or rebind the fixed one and remove an added one; removing, moving or retyping the fixed module is refused.
void test_open_set_takes_extra_modules()
{
  devices::set_module_set(kGrowSet, devices::kFixedSetHooks);
  List base;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  TEST_ASSERT_EQUAL_UINT8(1, base.count);
  TEST_ASSERT_EQUAL_STRING("esp32/gpio40", target_of(base, 0, "dout0"));
  TEST_ASSERT_EQUAL_STRING("esp32/gpio17", target_of(base, 0, "din1"));
  TEST_ASSERT_EQUAL_STRING("", target_of(base, 0, "din2"));
  JsonDocument doc;
  List next;
  body_of(base, doc);
  add_to(doc, "ANALOG_DIN", 777, "A");
  add_to(doc, "IO_MODULE_DIN_8", 778, "Second");
  doc["modules"][0]["ports"]["din2"] = "esp32/gpio4";
  doc["modules"][0]["name"] = "Board";
  TEST_ASSERT_TRUE(put(base, doc, next).ok());
  TEST_ASSERT_EQUAL_UINT8(3, next.count);
  TEST_ASSERT_EQUAL_STRING("esp32/gpio4", target_of(next, 0, "din2"));
  List grown = std::move(next);
  // An added module may go again.
  body_of(grown, doc);
  doc["modules"].remove(1);
  TEST_ASSERT_TRUE(put(grown, doc, next).ok());
  TEST_ASSERT_EQUAL_UINT8(2, next.count);
  // The fixed module cannot be removed, moved behind an added one or given another type.
  body_of(grown, doc);
  doc["modules"].remove(0);
  expect(Error::FixedModules, "modules[0]", put(grown, doc, next));
  body_of(grown, doc);
  doc["modules"].remove(0);
  add_to(doc, "IO_MODULE_DIN_8", base.modules[0].sn, "IO_MODULE_DIN_8");
  expect(Error::FixedModules, "modules[0]", put(grown, doc, next));
  body_of(grown, doc);
  doc["modules"][0]["type"] = "DIGITAL_INPUT_MINI_FM";
  doc["modules"][0].remove("ports");
  const ValidationResult retyped = put(grown, doc, next);
  TEST_ASSERT_FALSE(retyped.ok());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::TypeChanged), static_cast<int>(retyped.error));
  TEST_ASSERT_EQUAL_STRING("modules[0].type", retyped.field);
  JsonDocument none;
  none["schema"] = 1;
  none["rev"] = grown.rev;
  none["modules"].to<JsonArray>();
  expect(Error::FixedModules, "modules", put(grown, none, next));
}

// Locked bindings (operator 2026-10-23, Z-794): a write that rebinds or unbinds a locked port is refused with
// FixedBinding on that port, an unlocked port of the same module stays free; a file load puts the board target back;
// locked_bindings_to_json() lists the four wired ports and nothing without a set.
void test_locked_bindings_cannot_change()
{
  devices::set_module_set(kGrowSet, devices::kFixedSetHooks);
  List base;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  JsonDocument doc;
  List next;
  body_of(base, doc);
  doc["modules"][0]["ports"]["dout0"] = "esp32/gpio4";
  expect(Error::FixedBinding, "modules[0].ports.dout0", put(base, doc, next));
  body_of(base, doc);
  doc["modules"][0]["ports"].remove("din1");
  expect(Error::FixedBinding, "modules[0].ports.din1", put(base, doc, next));
  body_of(base, doc);
  doc["modules"][0]["ports"]["din1"] = "";
  expect(Error::FixedBinding, "modules[0].ports.din1", put(base, doc, next));
  body_of(base, doc);
  doc["modules"][0]["ports"]["dout2"] = "esp32/gpio5";
  TEST_ASSERT_TRUE(put(base, doc, next).ok());
  JsonDocument file;
  body_of(base, file);
  file["modules"][0]["ports"]["din0"] = "esp32/gpio4";
  file["modules"][0]["ports"]["dout3"] = "esp32/gpio5";
  devices::OrphanFix orphans;
  List loaded;
  TEST_ASSERT_TRUE(devices::apply_json(kCluSn, List{}, file.as<JsonObjectConst>(), loaded, false, &orphans).ok());
  TEST_ASSERT_EQUAL_STRING("esp32/gpio16", target_of(loaded, 0, "din0"));
  TEST_ASSERT_EQUAL_STRING("esp32/gpio5", target_of(loaded, 0, "dout3"));
  JsonDocument out;
  devices::locked_bindings_to_json(out.to<JsonArray>());
  char text[256];
  serializeJson(out, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("[{\"module\":0,\"port\":\"dout0\",\"target\":\"esp32/gpio40\"},"
                           "{\"module\":0,\"port\":\"dout1\",\"target\":\"esp32/gpio39\"},"
                           "{\"module\":0,\"port\":\"din0\",\"target\":\"esp32/gpio16\"},"
                           "{\"module\":0,\"port\":\"din1\",\"target\":\"esp32/gpio17\"}]", text);
  devices::set_module_set(board_model::ModuleSet{ nullptr, 0, false, false, false });
  JsonDocument none;
  devices::locked_bindings_to_json(none.to<JsonArray>());
  serializeJson(none, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("[]", text);
}

// Locked set (Z-936): the default list carries the table names; another name is refused on the fixed module.
void test_locked_name_must_match_table()
{
  devices::set_module_set(kLockedOpenSet, devices::kFixedSetHooks);
  List base;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  TEST_ASSERT_EQUAL_STRING("INTERNAL_IO_MODULE_DIN_8", base.modules[0].name);
  TEST_ASSERT_EQUAL_STRING("INTERNAL_MINI", base.modules[1].name);
  JsonDocument doc;
  List next;
  body_of(base, doc);
  doc["modules"][1]["name"] = "DIGITAL_INPUT_MINI_FM";
  expect(Error::FixedModules, "modules[1].name", put(base, doc, next));
  body_of(base, doc);
  TEST_ASSERT_TRUE(put(base, doc, next).ok());
}

// Locked open set (Z-936): a source on a port the table leaves empty is refused on the fixed module; a user module
// after the fixed ones takes any binding, also on the same port id and channel.
void test_locked_open_set_refuses_unlisted_port()
{
  devices::set_module_set(kLockedOpenSet, devices::kFixedSetHooks);
  List base;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  JsonDocument doc;
  List next;
  body_of(base, doc);
  doc["modules"][0]["ports"]["din5"] = "mqtt/t1";
  expect(Error::FixedBinding, "modules[0].ports.din5", put(base, doc, next));
  body_of(base, doc);
  add_to(doc, "IO_MODULE_DIN_8", 900, "Moje");
  doc["modules"][2]["ports"]["din5"] = "mqtt/t1";
  doc["modules"][2]["ports"]["dout0"] = "rel/k1";
  TEST_ASSERT_TRUE(put(base, doc, next).ok());
  TEST_ASSERT_EQUAL_UINT8(3, next.count);
  TEST_ASSERT_EQUAL_STRING("mqtt/t1", target_of(next, 2, "din5"));
  TEST_ASSERT_EQUAL_STRING("rel/k1", target_of(next, 2, "dout0"));
}

// Locked open set (Z-936): a sensor on a hub the user added can be removed, a sensor on the fixed hub cannot.
void test_locked_open_set_sensor_on_user_hub_free()
{
  devices::set_module_set(kLockedOpenSet, devices::kFixedSetHooks);
  List base;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  JsonDocument doc;
  body_of(base, doc);
  add_to(doc, "ANALOG_DIN", 777, "Hub");
  JsonObject fixed = doc["modules"].add<JsonObject>();
  fixed["type"] = "ONE_WIRE";
  fixed["sn"] = 3000000001u;
  fixed["hub"] = base.modules[1].sn;
  fixed["name"] = "1W a";
  JsonObject user = doc["modules"].add<JsonObject>();
  user["type"] = "ONE_WIRE";
  user["sn"] = 3000000002u;
  user["hub"] = 777;
  user["name"] = "1W b";
  List with;
  TEST_ASSERT_TRUE(put(base, doc, with).ok());
  TEST_ASSERT_EQUAL_UINT8(5, with.count);
  List next;
  body_of(with, doc);
  doc["modules"].remove(4);
  TEST_ASSERT_TRUE(put(with, doc, next).ok());
  TEST_ASSERT_EQUAL_UINT8(4, next.count);
  body_of(with, doc);
  doc["modules"].remove(3);
  expect(Error::FixedSensor, "modules[3]", put(with, doc, next));
}

// Loads `doc` as a file into `out` and returns what the locked set changed (`mig`); the load must pass.
void load_with_migration(const JsonDocument &doc, List &out, devices::FixedMigration &mig)
{
  devices::OrphanFix orphans;
  TEST_ASSERT_TRUE(devices::apply_json(kCluSn, List{}, doc.as<JsonObjectConst>(), out, false, &orphans,
                                       devices::kAllTypes, &mig)
                       .ok());
}

// Migration (Z-936, D6): an unchanged file reports nothing; a stored extra source, a changed table target and a
// changed name are reported (old source, port, module) and replaced by the table.
void test_locked_migration_reports_changes()
{
  devices::set_module_set(kLockedOpenSet, devices::kFixedSetHooks);
  List base;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  JsonDocument file;
  body_of(base, file);
  devices::FixedMigration mig;
  List loaded;
  load_with_migration(file, loaded, mig);
  TEST_ASSERT_EQUAL_UINT(0, mig.bindings);
  TEST_ASSERT_EQUAL_UINT(0, mig.renamed);
  file["modules"][0]["ports"]["dout1"] = "mqtt/x";
  file["modules"][0]["ports"]["din6"] = "modbus/r1";
  file["modules"][1]["name"] = "Mini";
  load_with_migration(file, loaded, mig);
  TEST_ASSERT_EQUAL_UINT(2, mig.bindings);
  TEST_ASSERT_EQUAL_UINT8(0, mig.binding_module[0]);
  TEST_ASSERT_EQUAL_STRING("dout1", mig.binding_port[0]);
  TEST_ASSERT_EQUAL_STRING("mqtt/x", mig.binding_old[0]);
  TEST_ASSERT_EQUAL_STRING("din6", mig.binding_port[1]);
  TEST_ASSERT_EQUAL_STRING("modbus/r1", mig.binding_old[1]);
  TEST_ASSERT_EQUAL_UINT(1, mig.renamed);
  TEST_ASSERT_EQUAL_UINT8(1, mig.renamed_module[0]);
  TEST_ASSERT_EQUAL_STRING("Mini", mig.renamed_old[0]);
  TEST_ASSERT_EQUAL_STRING("rel/k2", target_of(loaded, 0, "dout1"));
  TEST_ASSERT_EQUAL_STRING("", target_of(loaded, 0, "din6"));
  TEST_ASSERT_EQUAL_STRING("INTERNAL_MINI", loaded.modules[1].name);
}

// Migration cap (Z-936): with every port of the fixed IO8 on another source only kCap entries are kept, the count
// counts them all.
void test_locked_migration_cap_keeps_full_count()
{
  devices::set_module_set(kLockedOpenSet, devices::kFixedSetHooks);
  List base;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  JsonDocument file;
  body_of(base, file);
  const uint8_t ports = base.modules[0].port_count;
  for (uint8_t p = 0; p < ports; ++p)
  {
    devices::PortView view;
    TEST_ASSERT_TRUE(devices::port_at(base.modules[0].type, p, view));
    file["modules"][0]["ports"][view.id] = "mqtt/x";
  }
  devices::FixedMigration mig;
  List loaded;
  load_with_migration(file, loaded, mig);
  TEST_ASSERT_EQUAL_UINT(ports, mig.bindings);
  TEST_ASSERT_TRUE(mig.bindings > devices::FixedMigration::kCap);
  TEST_ASSERT_EQUAL_STRING("mqtt/x", mig.binding_old[devices::FixedMigration::kCap - 1]);
}

// The KC868-A2v3 spec's set (Z-794, locked since Z-936): the default list is its INTERNAL_IO_MODULE_DIN_8 with the
// four board bindings; a relay rebound and a source on an unlisted port are refused, a module added after it passes.
void test_kc868_a2v3_spec_set()
{
  devices::set_module_set(board_spec::kc868_a2v3::kSpec.module_set, devices::kFixedSetHooks);
  List base;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  TEST_ASSERT_EQUAL_UINT8(1, base.count);
  TEST_ASSERT_EQUAL_STRING("esp32/gpio40", target_of(base, 0, "dout0"));
  TEST_ASSERT_EQUAL_STRING("esp32/gpio39", target_of(base, 0, "dout1"));
  TEST_ASSERT_EQUAL_STRING("esp32/gpio16", target_of(base, 0, "din0"));
  TEST_ASSERT_EQUAL_STRING("esp32/gpio17", target_of(base, 0, "din1"));
  TEST_ASSERT_EQUAL_STRING("INTERNAL_IO_MODULE_DIN_8", base.modules[0].name);
  JsonDocument doc;
  List next;
  body_of(base, doc);
  doc["modules"][0]["ports"]["dout1"] = "esp32/gpio38";
  expect(Error::FixedBinding, "modules[0].ports.dout1", put(base, doc, next));
  body_of(base, doc);
  doc["modules"][0]["ports"]["din2"] = "esp32/gpio4";
  expect(Error::FixedBinding, "modules[0].ports.din2", put(base, doc, next));
  body_of(base, doc);
  add_to(doc, "DIGITAL_INPUT_MINI_FM", 900, "Mini");
  TEST_ASSERT_TRUE(put(base, doc, next).ok());
  TEST_ASSERT_EQUAL_UINT8(2, next.count);
}

// Open set, file load: the fixed module comes first with the loaded name and bindings, the added modules follow in
// their order; a file without the fixed module gets it from the table, the added module kept.
void test_open_set_file_load_keeps_extra_modules()
{
  devices::set_module_set(kGrowSet, devices::kFixedSetHooks);
  List base;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  JsonDocument file;
  body_of(base, file);
  file["modules"][0]["name"] = "Board";
  add_to(file, "ANALOG_DIN", 777, "A");
  devices::OrphanFix orphans;
  List loaded;
  TEST_ASSERT_TRUE(devices::apply_json(kCluSn, List{}, file.as<JsonObjectConst>(), loaded, false, &orphans).ok());
  TEST_ASSERT_EQUAL_UINT8(2, loaded.count);
  TEST_ASSERT_EQUAL_STRING("Board", loaded.modules[0].name);
  TEST_ASSERT_EQUAL_STRING("ANALOG_DIN", loaded.modules[1].type);
  TEST_ASSERT_EQUAL_UINT32(777, loaded.modules[1].sn);
  file["modules"].remove(0);
  TEST_ASSERT_TRUE(devices::apply_json(kCluSn, List{}, file.as<JsonObjectConst>(), loaded, false, &orphans).ok());
  TEST_ASSERT_EQUAL_UINT8(2, loaded.count);
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", loaded.modules[0].name);
  TEST_ASSERT_EQUAL_STRING("esp32/gpio40", target_of(loaded, 0, "dout0"));
  TEST_ASSERT_EQUAL_UINT32(777, loaded.modules[1].sn);
}

// The same set without `open` still refuses an added module and drops one from a loaded file.
void test_closed_set_refuses_extra_modules()
{
  board_model::ModuleSet closed = kGrowSet;
  closed.open = false;
  devices::set_module_set(closed, devices::kFixedSetHooks);
  List base;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  JsonDocument doc;
  List next;
  body_of(base, doc);
  add_to(doc, "ANALOG_DIN", 777, "A");
  expect(Error::FixedModules, "modules[1]", put(base, doc, next));
  devices::OrphanFix orphans;
  List loaded;
  TEST_ASSERT_TRUE(devices::apply_json(kCluSn, List{}, doc.as<JsonObjectConst>(), loaded, false, &orphans).ok());
  TEST_ASSERT_EQUAL_UINT8(1, loaded.count);
}

// The KC868-A8 spec (the set the firmware installs, board.module_set fixed and locked): an unchanged body passes; a
// relay or input rebound, a bound MDI input moved to another pin, an unbound port, a renamed module and an unbound or
// moved 1-Wire sensor are refused; an own module added after the fixed ones passes (open set, Z-1010).
void test_kc868_spec_refuses_binding_writes()
{
  const board_model::ModuleSet &set = board_spec::kc868_a8::kSpec.module_set;
  TEST_ASSERT_TRUE(set.count > 0 && set.locked);
  devices::set_module_set(set, devices::kFixedSetHooks);
  List base;
  locked_with_sensor(base);
  JsonDocument doc;
  List next;
  body_of(base, doc);
  TEST_ASSERT_TRUE(put(base, doc, next).ok());
  body_of(base, doc);
  doc["modules"][0]["ports"]["dout0"] = "rel/k2";
  expect(Error::FixedBinding, "modules[0].ports.dout0", put(base, doc, next));
  body_of(base, doc);
  doc["modules"][0]["ports"].remove("din7");
  expect(Error::FixedBinding, "modules[0].ports.din7", put(base, doc, next));
  body_of(base, doc);
  doc["modules"][1]["ports"]["din0"] = "esp32/gpio33";
  expect(Error::FixedBinding, "modules[1].ports.din0", put(base, doc, next));
  body_of(base, doc);
  doc["modules"][0]["name"] = "IO8";
  expect(Error::FixedModules, "modules[0].name", put(base, doc, next));
  body_of(base, doc);
  JsonObject added = doc["modules"].add<JsonObject>();
  added["type"] = "IO_MODULE_DIN_8";
  added["sn"] = devices::free_default_sn(kCluSn, base);
  added["name"] = "IO_MODULE_DIN_8";
  // Open set since 2.0.0 (Z-1010, op. 2026-12-03): an own module after the fixed ones is accepted.
  TEST_ASSERT_TRUE(put(base, doc, next).ok());
  body_of(base, doc);
  doc["modules"].remove(2);
  expect(Error::FixedSensor, "modules[2]", put(base, doc, next));
  body_of(base, doc);
  doc["modules"][2]["hub"] = base.modules[0].sn;
  expect(Error::FixedSensor, "modules[2]", put(base, doc, next));
}

// The Waveshare and DevKitC specs have no fixed set (their module lists are configurable).
void test_board_specs_without_set()
{
  TEST_ASSERT_EQUAL_UINT(0, board_spec::waveshare_s3_lcd43::kSpec.module_set.count);
  TEST_ASSERT_FALSE(board_spec::waveshare_s3_lcd43::kSpec.module_set.locked);
  TEST_ASSERT_EQUAL_UINT(0, board_spec::esp32s3_devkit::kSpec.module_set.count);
}

// Z-802: a board without a set gets no hooks; with the count-0 set, validate, a file load (orphans) and a client write
// give the same results with and without the fixed-set hooks (the hooks of an empty set change nothing).
void test_empty_set_without_hooks_same_results()
{
  const board_model::ModuleSet none{ nullptr, 0, false, false, false };
  ValidationResult results[2][3];
  uint8_t counts[2][2] = {};
  for (int pass = 0; pass < 2; ++pass)
  {
    if (pass == 0)
    {
      devices::set_module_set(none, devices::kFixedSetHooks);
    }
    else
    {
      devices::set_module_set(none);
      TEST_ASSERT_NULL(devices::module_set_hooks().check);
      TEST_ASSERT_NULL(devices::module_set_hooks().build);
      TEST_ASSERT_NULL(devices::module_set_hooks().sensors_kept);
    }
    List base;
    TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
    results[pass][0] = devices::validate(kCluSn, base);
    JsonDocument doc;
    body_of(base, doc);
    JsonObject added = doc["modules"].add<JsonObject>();
    added["type"] = "ANALOG_DIN";
    added["sn"] = 777;
    added["name"] = "A";
    List loaded;
    devices::OrphanFix orphans;
    results[pass][1] =
        devices::apply_json(kCluSn, List{}, doc.as<JsonObjectConst>(), loaded, false, &orphans);
    counts[pass][0] = loaded.count;
    List written;
    results[pass][2] = put(base, doc, written);
    counts[pass][1] = written.count;
  }
  for (int k = 0; k < 3; ++k)
  {
    expect(results[0][k].error, results[0][k].field, results[1][k]);
  }
  TEST_ASSERT_TRUE(results[1][0].ok());
  TEST_ASSERT_TRUE(results[1][1].ok());
  TEST_ASSERT_TRUE(results[1][2].ok());
  TEST_ASSERT_EQUAL_UINT8(1, counts[1][0]);
  TEST_ASSERT_EQUAL_UINT8(counts[0][0], counts[1][0]);
  TEST_ASSERT_EQUAL_UINT8(1, counts[1][1]);
  TEST_ASSERT_EQUAL_UINT8(counts[0][1], counts[1][1]);
}

// Z-802: the set rules run only through their hooks; a set installed without them (never done by the firmware, which
// installs kFixedSetHooks with every set) applies none: the default list is the configurable (empty) one, a file
// load keeps the list as read and a client write is not checked against the set.
void test_set_without_hooks_applies_no_rule()
{
  devices::set_module_set(kLockedSet);
  List base;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, base).ok());
  TEST_ASSERT_EQUAL_UINT(0, base.count);
  JsonDocument doc;
  body_of(base, doc);
  JsonObject din = doc["modules"].to<JsonArray>().add<JsonObject>();
  din["type"] = "IO_MODULE_DIN_8";
  din["sn"] = devices::default_sn(kCluSn, 1);
  din["name"] = "Inna";
  List loaded;
  devices::OrphanFix orphans;
  TEST_ASSERT_TRUE(devices::apply_json(kCluSn, List{}, doc.as<JsonObjectConst>(), loaded, false, &orphans).ok());
  TEST_ASSERT_EQUAL_UINT(1, loaded.count);
  TEST_ASSERT_EQUAL_STRING("Inna", loaded.modules[0].name);
  List written;
  TEST_ASSERT_TRUE(put(base, doc, written).ok());
  TEST_ASSERT_EQUAL_STRING("Inna", written.modules[0].name);
}

// Locked board (KC868-A8 like): an automatic binding goes onto the fixed hub and the list passes check_auto_bind
// (the sensors of the base stay); a next list that lost a base sensor is refused with FixedSensor.
void test_auto_bind_locked_set()
{
  devices::set_module_set(kLockedSet, devices::kFixedSetHooks);
  List base;
  locked_with_sensor(base);
  List next;
  TEST_ASSERT_TRUE(devices::copy_list(base, next));
  const devices::SensorBind in{3000000002u, "1W 2800000000000002", "onewire/2800000000000002"};
  TEST_ASSERT_EQUAL_INT(static_cast<int>(devices::AutoBind::Added),
                        static_cast<int>(devices::auto_bind_sensor(next, in)));
  TEST_ASSERT_EQUAL_UINT32(base.modules[1].sn, next.modules[next.count - 1].hub);
  TEST_ASSERT_TRUE(devices::check_auto_bind(kCluSn, base, next).ok());
  List lost;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, lost).ok());
  TEST_ASSERT_TRUE(devices::auto_bind_sensor(lost, in) == devices::AutoBind::Added);
  expect(Error::FixedSensor, "modules[2]", devices::check_auto_bind(kCluSn, base, lost));
}

// Op. 2026-12-02: a locked set that takes no further module gets no automatic hub (NoHub, list unchanged); an open
// set takes it.
void test_auto_hub_respects_module_set()
{
  constexpr board_model::ModuleSet kLockedNoHub{ kGrowModules, 1, true, false, false };
  devices::set_module_set(kLockedNoHub, devices::kFixedSetHooks);
  List list;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, list).ok());
  devices::SensorBind in{3000000002u, "1W 2800000000000002", "onewire/2800000000000002", true, kCluSn};
  TEST_ASSERT_EQUAL_INT(static_cast<int>(devices::AutoBind::NoHub),
                        static_cast<int>(devices::auto_bind_sensor(list, in)));
  TEST_ASSERT_EQUAL_UINT(1, list.count);
  devices::set_module_set(kGrowSet, devices::kFixedSetHooks);
  List open;
  TEST_ASSERT_TRUE(devices::default_list(kCluSn, open).ok());
  uint32_t hub = 0;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(devices::AutoBind::Added),
                        static_cast<int>(devices::auto_bind_sensor(open, in, &hub)));
  TEST_ASSERT_NOT_EQUAL(0, hub);
  TEST_ASSERT_TRUE(devices::validate(kCluSn, open).ok());
}

// Unity entry point.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_board_without_set_keeps_configurable_list);
  RUN_TEST(test_locked_default_list_is_the_board_table);
  RUN_TEST(test_locked_file_load_is_brought_to_the_set);
  RUN_TEST(test_locked_write_refuses_changes);
  RUN_TEST(test_locked_sensors_stay_on_the_mini);
  RUN_TEST(test_unlocked_set_keeps_user_bindings);
  RUN_TEST(test_kc868_spec_refuses_binding_writes);
  RUN_TEST(test_open_set_takes_extra_modules);
  RUN_TEST(test_open_set_file_load_keeps_extra_modules);
  RUN_TEST(test_locked_bindings_cannot_change);
  RUN_TEST(test_kc868_a2v3_spec_set);
  RUN_TEST(test_locked_name_must_match_table);
  RUN_TEST(test_locked_open_set_refuses_unlisted_port);
  RUN_TEST(test_locked_open_set_sensor_on_user_hub_free);
  RUN_TEST(test_locked_migration_reports_changes);
  RUN_TEST(test_locked_migration_cap_keeps_full_count);
  RUN_TEST(test_closed_set_refuses_extra_modules);
  RUN_TEST(test_board_specs_without_set);
  RUN_TEST(test_empty_set_without_hooks_same_results);
  RUN_TEST(test_set_without_hooks_applies_no_rule);
  RUN_TEST(test_auto_bind_locked_set);
  RUN_TEST(test_auto_hub_respects_module_set);
  return UNITY_END();
}

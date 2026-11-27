// Native tests of the board spec library (lib/core/board_spec): validate() accepts the Waveshare Touch-LCD-4.3,
// Waveshare ESP32-S3-RS485-CAN, ESP32-S3 DevKitC-1 and KC868-A8 specs and rejects one small hand-made spec per rule
// 1-15 (rule 7 also a board-UART default bus); the pin lookups; the stack table of every board and one failing case
// per validate_stacks() rule; the TFTP limits per variant; the object-slot fit; the module families of the catalogue
// types, the new spec fields of the S3 boards (lua, psram, rtc, ModuleTypes, script sizes) and the LITE board KC868-A8
// (RMII Ethernet facts, fixed module set with its ONE_WIRE hub, the in-order bindings of the DIGITAL_INPUT_MINI_FM
// inputs to the free board inputs), the refused W5500 interface, the memory placement of every board, and the
// firmware classes (rules 23-27 of validate_board(), rule 14 and stack rule 3 without the CLU emulation, every
// board's BoardDef), the log console of every board (console_of()) and the USB console rule 28 (Z-792).
// pio test -e native
#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <initializer_list>

#include "board_lookup.h"
#include "board_memory.h"
#include "board_types.h"
#include "board_validate.h"
#include "grenton_devices.h"
#include "log_ring.h"
#include "mem_registry_model.h"
#include "bsp/boards/esp32s3_devkit/board_spec.h"
#include "bsp/boards/kc868_a2v3/board_spec.h"
#include "bsp/boards/kc868_a8/board_spec.h"
#include "bsp/boards/waveshare_s3_lcd43/board_spec.h"
#include "bsp/boards/waveshare_s3_rs485can/board_spec.h"

using namespace board_model;

namespace
{

// Pin table of the small test spec: two free pins and one with a role (I2C SDA).
BoardPin g_pins[3];
BoardFunction g_functions[1];
uint8_t g_function_pins[1];
const char *const kModes[] = { "gpio", "x" };
I2cRange g_reserved[1];
BoardDevice g_devices[1];
NetIf g_netifs[1];
DefaultBus g_buses[2];
Variant g_variants[1];
BoardSpec g_spec;

// Resets the test spec to a valid Lua board with PSRAM and no other feature: GPIO 1 (din/dout/1-Wire), GPIO 2 (din,
// no pull-up), GPIO 3 I2cSda; no functions, devices, buses; one variant with quad PSRAM; Lua heap 2 MB and 256
// coroutines; every module family compiled; MQTT start threshold 64 KB.
void reset_spec()
{
  g_pins[0] = BoardPin{ 1, Role::None, static_cast<PinCap>(kCapDin | kCapDout | kCapOneWire), false, "", "" };
  g_pins[1] = BoardPin{ 2, Role::None, static_cast<PinCap>(kCapDin | kCapNoPull), false, "", "" };
  g_pins[2] = BoardPin{ 3, Role::I2cSda, kCapNone, false, "", "" };
  g_function_pins[0] = 3;
  g_functions[0] = BoardFunction{ "f", "F", kModes, 2, g_function_pins, 1, kCapDin, "" };
  g_reserved[0] = I2cRange{ 0x20, 0x27, "x" };
  g_devices[0] = BoardDevice{ "in1", "IN", DeviceKind::Pcf8574, 0x22, true, true, 0xFF, "IN", 8 };
  g_netifs[0] = NetIf{ NetKind::WifiNative };
  g_buses[0] = DefaultBus{ BusKind::OneWire, "ow1", false, 1, 0xFF, 0xFF, 0 };
  g_buses[1] = DefaultBus{ BusKind::OneWire, "ow2", false, 1, 0xFF, 0xFF, 0 };
  g_variants[0] = Variant{ "n4", 4u << 20, 2u << 20, PsramType::Quad, false, 0, 0, 0, 0, Firmware::Full };
  g_spec = BoardSpec{};
  g_spec.id = "test";
  g_spec.title = "Test";
  g_spec.bus_max = BusMax{ 1, 1, 1 };
  g_spec.limits.tfbus_modules = 48;
  g_spec.limits.sensors = 160;
  g_spec.limits.object_slots = 400;
  g_spec.limits.pcf_instances = 1;
  g_spec.features.lua = true;
  g_spec.features.psram = true;
  g_spec.features.clu = true;
  // The fault notifier on (rule 31 checks its sizes).
  g_spec.features.notify = true;
  g_spec.limits.lua_heap_bytes = 2u << 20;
  g_spec.limits.coroutines = 256;
  // MQTT start threshold above any low-memory floor the tests set (rule 16 needs floor + both esp-mqtt buffers).
  g_spec.limits.buffers.mqtt_start_free_bytes = 64u << 10;
  // Web reply chunk within the rule 16 bounds (Z-743); no reply cache.
  g_spec.limits.buffers.http_chunk_bytes = 1024;
  // Socket counts within rule 16 (Z-877): the KC868-A8 values, 2 TCP 2001 connections and 3 web clients.
  g_spec.limits.buffers.tcp_conns = 2;
  g_spec.limits.buffers.http_clients = 3;
  // Pin sample period of every board (rule 19, 10 ms operator 2026-10-20).
  g_spec.limits.pin_sample_ms = 10;
  // Fault list limits within rule 30 (D8): the PSRAM board values.
  g_spec.limits.fault_instances = 8;
  g_spec.limits.fault_entries = 64;
  // Notifier sizes within rule 31: the PSRAM board values.
  g_spec.limits.buffers.notify_log_entries = 100;
  g_spec.limits.buffers.notify_faults_max = 20;
  g_spec.limits.buffers.notify_outbox = 16;
  g_spec.module_types = ModuleTypes{ true, true, true, true, true };
  g_spec.pins = g_pins;
  g_spec.pin_count = 3;
  g_spec.i2c_reserved = g_reserved;
  g_spec.i2c_reserved_count = 1;
  g_spec.netifs = g_netifs;
  g_spec.netif_count = 1;
  g_spec.variants = g_variants;
  g_spec.variant_count = 1;
}

// TFTP limits per variant: 512 KB per file and 2 MB in all on the S3 boards.
void test_tftp_limits_per_variant()
{
  for (const Variant *v : { &board_spec::waveshare_s3_lcd43::kVariants[0], &board_spec::esp32s3_devkit::kVariants[0],
                            &board_spec::waveshare_s3_rs485can::kVariants[0], &board_spec::kc868_a2v3::kVariants[0] })
  {
    TEST_ASSERT_EQUAL_UINT32(512u * 1024u, v->tftp_file_bytes);
    TEST_ASSERT_EQUAL_UINT32(2u * 1024u * 1024u, v->tftp_store_bytes);
  }
}

// fit_object_slots: floor((free - reserve) / per object) + current, the boundary of one more object, no room or no
// per-object figure gives the current count; per_object_bytes rounds up and gives 0 without objects.
void test_fit_object_slots()
{
  TEST_ASSERT_EQUAL_UINT32(35u + 5u, fit_object_slots(18000u + 21504u, 18000u, 614u, 5u));
  TEST_ASSERT_EQUAL_UINT32(1u + 3u, fit_object_slots(1000u + 600u, 1000u, 600u, 3u));
  TEST_ASSERT_EQUAL_UINT32(0u + 3u, fit_object_slots(1000u + 599u, 1000u, 600u, 3u));
  TEST_ASSERT_EQUAL_UINT32(7u, fit_object_slots(1000u, 1000u, 600u, 7u));
  TEST_ASSERT_EQUAL_UINT32(7u, fit_object_slots(500u, 1000u, 600u, 7u));
  TEST_ASSERT_EQUAL_UINT32(7u, fit_object_slots(5000u, 1000u, 0u, 7u));
  TEST_ASSERT_EQUAL_UINT32(0u, per_object_bytes(1234u, 0u));
  TEST_ASSERT_EQUAL_UINT32(600u, per_object_bytes(6000u, 10u));
  TEST_ASSERT_EQUAL_UINT32(601u, per_object_bytes(6001u, 10u));
}

// Class table of the board tests: up to three classes.
ClassSpec g_classes[3];
// Variants of the board tests (firmware per test).
Variant g_class_variants[2];

// Returns the test board as a BoardDef with the test spec's class (Full) as its only class and one variant naming it.
BoardDef base_def()
{
  g_classes[0] = static_cast<const ClassSpec &>(g_spec);
  g_class_variants[0] = g_variants[0];
  BoardDef def = static_cast<const BoardDef &>(g_spec);
  def.variants = g_class_variants;
  def.variant_count = 1;
  def.classes = g_classes;
  def.class_count = 1;
  def.tfbus = kNoTfbus;
  return def;
}

// A Tfbus class over the test spec: no lua, no clu, tfbus_slave, no mqtt, no ethernet, wifi; every script size 0.
ClassSpec tfbus_class()
{
  ClassSpec c = static_cast<const ClassSpec &>(g_spec);
  c.firmware = Firmware::Tfbus;
  c.features.lua = false;
  c.features.clu = false;
  c.features.tfbus_slave = true;
  c.features.mqtt = false;
  c.features.ethernet = false;
  c.features.wifi = true;
  c.limits.lua_heap_bytes = 0;
  c.limits.coroutines = 0;
  return c;
}

// TfbusSpec of the tfbus tests: UART 1, TX 17, RX 18, DE 21, the DIN MINI type.
constexpr TfbusSpec kTestTfbus{ 1, 17, 18, 21, { false, true, false } };
// Pin table of the tfbus tests: the transceiver lines 17/18/21, the strapping BOOT pin 0 with a role, a free GPIO 5.
const BoardPin kTfPins[] = {
  { 0, Role::Button, kCapNone, true, "", "" },     { 5, Role::None, kCapDin, false, "", "" },
  { 17, Role::Rs485Tx, kCapNone, false, "", "" }, { 18, Role::Rs485Rx, kCapNone, false, "", "" },
  { 21, Role::Rs485De, kCapNone, false, "", "" },
};

// The test board of base_def() with the tfbus pin table.
BoardDef tfbus_def()
{
  BoardDef def = base_def();
  def.pins = kTfPins;
  def.pin_count = static_cast<uint8_t>(sizeof kTfPins / sizeof kTfPins[0]);
  def.tfbus = kTestTfbus;
  return def;
}

} // namespace

// Unity hook: every test starts from the valid test spec.
void setUp()
{
  reset_spec();
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// The Waveshare spec keeps every rule (also checked at compile time in its file).
void test_waveshare_spec_valid()
{
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok),
                    static_cast<int>(validate(board_spec::waveshare_s3_lcd43::kSpec)));
}

// The base test spec is valid, also with its function, device and one default bus attached.
void test_base_spec_valid()
{
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.functions = g_functions;
  g_spec.function_count = 1;
  g_spec.devices = g_devices;
  g_spec.device_count = 1;
  g_spec.default_buses = g_buses;
  g_spec.default_bus_count = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
}

// Rule 1: a GPIO twice.
void test_rule1_duplicate_gpio()
{
  g_pins[1].gpio = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::DuplicateGpio), static_cast<int>(validate(g_spec)));
}

// Rule 2: a pin with a role and caps.
void test_rule2_role_with_caps()
{
  g_pins[2].caps = kCapDin;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::RoleWithCaps), static_cast<int>(validate(g_spec)));
}

// Rule 3: display, touch and ethernet features without their pins.
void test_rule3_feature_roles()
{
  g_spec.features.display = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::MissingDisplayPin), static_cast<int>(validate(g_spec)));
  g_spec.features.display = false;
  g_spec.features.touch = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::MissingTouchPin), static_cast<int>(validate(g_spec)));
  g_spec.features.touch = false;
  g_spec.features.ethernet = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::MissingEthernet), static_cast<int>(validate(g_spec)));
}

// Rule 4: an output cap on a pin without pull-up.
void test_rule4_no_pull_with_output()
{
  g_pins[1].caps = static_cast<PinCap>(kCapNoPull | kCapDout);
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::CapOnNoPullPin), static_cast<int>(validate(g_spec)));
}

// Rule 5: a board function pin without a role.
void test_rule5_function_pin_without_role()
{
  g_function_pins[0] = 1;
  g_spec.functions = g_functions;
  g_spec.function_count = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FunctionPinWithoutRole), static_cast<int>(validate(g_spec)));
}

// Rule 6: a device just above the reserved range; the range end itself is accepted.
void test_rule6_device_outside_reserved()
{
  g_spec.devices = g_devices;
  g_spec.device_count = 1;
  g_devices[0].i2c_addr = 0x27;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_devices[0].i2c_addr = 0x28;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::DeviceNotReserved), static_cast<int>(validate(g_spec)));
}

// Rule 7: a default bus on a pin without the cap, and more buses than bus_max.
void test_rule7_default_buses()
{
  g_spec.default_buses = g_buses;
  g_spec.default_bus_count = 1;
  g_buses[0].pin_a = 2;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::DefaultBusPin), static_cast<int>(validate(g_spec)));
  g_buses[0].pin_a = 1;
  g_spec.default_bus_count = 2;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::DefaultBusCount), static_cast<int>(validate(g_spec)));
}

// Sets the static engine limits of the test spec (Z-719): anomalies, waits, the text limit (P-45).
void set_static_tables(std::uint16_t anomalies, std::uint8_t waits, std::uint16_t text_max = 700)
{
  g_spec.limits.static_anomalies = anomalies;
  g_spec.limits.static_waits = waits;
  g_spec.limits.static_text_max = text_max;
}

// Makes the test spec a static-engine board without PSRAM: psram and lua off, a variant without PSRAM, no Lua heap
// or coroutine, a 512-byte line buffer, 64 anomalies and 8 waiting bodies.
void make_static_no_psram()
{
  g_spec.features.psram = false;
  g_spec.features.lua = false;
  g_variants[0].psram = PsramType::None;
  g_variants[0].psram_bytes = 0;
  g_spec.limits.lua_heap_bytes = 0;
  g_spec.limits.coroutines = 0;
  g_spec.limits.script_line_bytes = 512;
  set_static_tables(64, 8);
}

// Rule 8, psram on: a variant without PSRAM is refused, also on a board without a display.
void test_rule8_variant_without_psram()
{
  g_variants[0].psram = PsramType::None;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::VariantWithoutPsram), static_cast<int>(validate(g_spec)));
  g_variants[0].psram = PsramType::Quad;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
}

// Rule 8, psram off: a static-engine board whose variants have no PSRAM passes; a variant with PSRAM is refused.
void test_rule8_no_psram_static_board()
{
  make_static_no_psram();
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_variants[0].psram = PsramType::Quad;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::VariantPsramUnused), static_cast<int>(validate(g_spec)));
}

// Rule 8, psram off: Lua, a display, the SmartPanel or assets each are refused (they need PSRAM).
void test_rule8_no_psram_refuses_dynamic_features()
{
  make_static_no_psram();
  g_spec.features.lua = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::NoPsramDynamicFeature), static_cast<int>(validate(g_spec)));
  for (bool Features::*field : { &Features::smartpanel, &Features::assets })
  {
    make_static_no_psram();
    g_spec.features.*field = true;
    TEST_ASSERT_EQUAL(static_cast<int>(SpecError::NoPsramDynamicFeature), static_cast<int>(validate(g_spec)));
  }
  // The display feature without its pins stops at rule 3 already; the rule 8 step alone refuses it as well.
  make_static_no_psram();
  g_spec.features.display = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::NoPsramDynamicFeature),
                    static_cast<int>(board_model::detail::check_psram(g_spec)));
}

// Rule 9: two SmartPanels, and one without the smartpanel feature.
void test_rule9_smartpanels()
{
  g_spec.limits.smartpanels = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::SmartpanelLimit), static_cast<int>(validate(g_spec)));
  g_spec.features.smartpanel = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.smartpanels = 2;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::SmartpanelLimit), static_cast<int>(validate(g_spec)));
}

// Rule 10: each CLU limit at its value passes, one above fails.
void test_rule10_limits_above_clu()
{
  g_spec.limits.tfbus_modules = 49;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::LimitAboveClu), static_cast<int>(validate(g_spec)));
  reset_spec();
  g_spec.limits.sensors = 161;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::LimitAboveClu), static_cast<int>(validate(g_spec)));
  reset_spec();
  g_spec.limits.object_slots = 401;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::LimitAboveClu), static_cast<int>(validate(g_spec)));
}

// Rule 11: the script reserve equal to the low-memory restart threshold passes, one byte below fails.
void test_rule11_reserve_below_heap_min()
{
  g_spec.limits.heap_min_free_internal = 12u * 1024u;
  g_spec.limits.script_reserve_internal = 12u * 1024u;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.script_reserve_internal = 12u * 1024u - 1u;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ReserveBelowHeapMin), static_cast<int>(validate(g_spec)));
  g_spec.limits.script_reserve_internal = 24u * 1024u;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
}

// Rule 16 on every board: the telnet queue at most the CLU's 10 000 B, a Modbus file only with the modbus feature.
void test_rule16_queue_and_modbus_file()
{
  g_spec.limits.buffers.telnet_queue_bytes = 10000;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.buffers.telnet_queue_bytes = 10001;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::BufferLimits), static_cast<int>(validate(g_spec)));
  g_spec.limits.buffers.telnet_queue_bytes = 800;
  g_spec.limits.buffers.modbus_file_bytes = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::BufferLimits), static_cast<int>(validate(g_spec)));
  g_spec.features.modbus = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
}

// Rule 16 without PSRAM: the start blocks (log ring, telnet queue, outbox, registry, MQTT picker) at the budget pass,
// one byte above fails; an operation block at heap_min_free_internal passes, one byte above fails (each kind; the TCP
// frame block counts 4 x the frame + 256 B).  A PSRAM board has no internal budget.
void test_rule16_internal_budget()
{
  make_static_no_psram();
  Limits &l = g_spec.limits;
  l.heap_min_free_internal = 12288;
  l.script_reserve_internal = 24576;
  l.log_slots = 8;
  l.mqtt_channels = 4;
  l.mqtt_listen_topics = 4;
  l.mqtt_last_payload_bytes = 64;
  l.buffers = BufferLimits{ .telnet_queue_bytes = 800, .mqtt_outbox_bytes = 2048, .registry_rows = 16,
                            .registry_blocks = 16, .tcp_conns = 2, .http_clients = 3, .tcp_frame_bytes = 2048,
                            .generated_file_bytes = 8192, .cluplug_file_bytes = 4096, .mqtt_file_bytes = 2048,
                            .modbus_file_bytes = 0, .fixed_internal_budget = 6496, .mqtt_in_buffer_bytes = 512,
                            .mqtt_out_buffer_bytes = 512, .mqtt_start_free_bytes = 72u << 10,
                            .http_chunk_bytes = 1024, .status_cache_bytes = 0, .log_tail_bytes = 0,
                            .notify_log_entries = 1, .notify_faults_max = 1, .notify_outbox = 1 };
  TEST_ASSERT_EQUAL_UINT32(6496u, board_model::detail::fixed_internal_bytes(l));
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  l.buffers.fixed_internal_budget = 6495;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::BufferLimits), static_cast<int>(validate(g_spec)));
  l.buffers.fixed_internal_budget = 8192;
  l.buffers.generated_file_bytes = 12288;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  l.buffers.generated_file_bytes = 12289;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::BufferLimits), static_cast<int>(validate(g_spec)));
  l.buffers.generated_file_bytes = 8192;
  l.buffers.tcp_frame_bytes = 3008; // 4 x 3008 + 256 = 12288
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  l.buffers.tcp_frame_bytes = 3009;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::BufferLimits), static_cast<int>(validate(g_spec)));
  l.buffers.tcp_frame_bytes = 2048;
  l.buffers.cluplug_file_bytes = 12289;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::BufferLimits), static_cast<int>(validate(g_spec)));
  l.buffers.cluplug_file_bytes = 4096;
  l.buffers.mqtt_file_bytes = 12289;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::BufferLimits), static_cast<int>(validate(g_spec)));
}

// The item bounds of rule 16 cover the real sizes: a log ring slot with the 200-character text (cfg::kLogTextMax), a
// memory registry row and a tracked block.
void test_rule16_item_bounds()
{
  TEST_ASSERT_EQUAL_size_t(216u, logring::LogRing::storage_size(1, 200));
  TEST_ASSERT_TRUE(logring::LogRing::storage_size(1, 200) <= kLogSlotBytesMax);
  TEST_ASSERT_TRUE(sizeof(mem_registry::Entry) <= kRegistryRowBytesMax);
  TEST_ASSERT_TRUE(sizeof(mem_registry::Block) <= kRegistryBlockBytesMax);
}

// Buffer limits per board: the S3 boards keep the 0.5.1 constants (telnet 10 000 B, outbox 8 KB, registry 32 + 32,
// frames 64 KiB, built files 16 KB, plugin files 4 / 8 / 12 KB, no internal budget) with the socket counts of the
// 48-socket SDK (Z-877, 0.5.49: 30 TCP 2001 connections like the CLU, 6 web clients, also in the tfbus class); the
// KC868-A8 has the LITE values (2 TCP connections, 3 web clients) with its start blocks (6 496 B) within its 8 KB
// budget.
void test_buffer_limits_per_board()
{
  for (const BufferLimits &b : { board_spec::esp32s3_devkit::kSpec.limits.buffers,
                                 board_spec::waveshare_s3_lcd43::kSpec.limits.buffers,
                                 board_spec::waveshare_s3_rs485can::kSpec.limits.buffers,
                                 board_spec::kc868_a2v3::kSpec.limits.buffers })
  {
    TEST_ASSERT_EQUAL_UINT32(10000u, b.telnet_queue_bytes);
    TEST_ASSERT_EQUAL_UINT32(8192u, b.mqtt_outbox_bytes);
    TEST_ASSERT_EQUAL_UINT32(32u, b.registry_rows);
    TEST_ASSERT_EQUAL_UINT32(32u, b.registry_blocks);
    TEST_ASSERT_EQUAL_UINT32(30u, b.tcp_conns);
    TEST_ASSERT_EQUAL_UINT32(6u, b.http_clients);
    TEST_ASSERT_EQUAL_UINT32(65536u, b.tcp_frame_bytes);
    TEST_ASSERT_EQUAL_UINT32(16384u, b.generated_file_bytes);
    TEST_ASSERT_EQUAL_UINT32(4096u, b.cluplug_file_bytes);
    TEST_ASSERT_EQUAL_UINT32(8192u, b.mqtt_file_bytes);
    TEST_ASSERT_EQUAL_UINT32(12288u, b.modbus_file_bytes);
    TEST_ASSERT_EQUAL_UINT32(0u, b.fixed_internal_budget);
    TEST_ASSERT_EQUAL_UINT32(1024u, b.mqtt_in_buffer_bytes);
    TEST_ASSERT_EQUAL_UINT32(1024u, b.mqtt_out_buffer_bytes);
    TEST_ASSERT_EQUAL_UINT32(32768u, b.mqtt_start_free_bytes);
    TEST_ASSERT_EQUAL_UINT32(4096u, b.http_chunk_bytes);
    TEST_ASSERT_EQUAL_UINT32(32768u, b.status_cache_bytes);
  }
  const BufferLimits &kc = board_spec::kc868_a8::kSpec.limits.buffers;
  TEST_ASSERT_EQUAL_UINT32(800u, kc.telnet_queue_bytes);
  TEST_ASSERT_EQUAL_UINT32(2048u, kc.mqtt_outbox_bytes);
  TEST_ASSERT_EQUAL_UINT32(16u, kc.registry_rows);
  TEST_ASSERT_EQUAL_UINT32(16u, kc.registry_blocks);
  TEST_ASSERT_EQUAL_UINT32(2u, kc.tcp_conns);
  TEST_ASSERT_EQUAL_UINT32(3u, kc.http_clients);
  TEST_ASSERT_EQUAL_UINT32(2048u, kc.tcp_frame_bytes);
  TEST_ASSERT_EQUAL_UINT32(8192u, kc.generated_file_bytes);
  TEST_ASSERT_EQUAL_UINT32(4096u, kc.cluplug_file_bytes);
  TEST_ASSERT_EQUAL_UINT32(2048u, kc.mqtt_file_bytes);
  TEST_ASSERT_EQUAL_UINT32(0u, kc.modbus_file_bytes);
  TEST_ASSERT_EQUAL_UINT32(8192u, kc.fixed_internal_budget);
  TEST_ASSERT_EQUAL_UINT32(512u, kc.mqtt_in_buffer_bytes);
  TEST_ASSERT_EQUAL_UINT32(512u, kc.mqtt_out_buffer_bytes);
  // Z-742 (2026-10-19): session 26 068 B + floor 12 288 B + one streamed web reply 12 288 B, rounded up.
  TEST_ASSERT_EQUAL_UINT32(51200u, kc.mqtt_start_free_bytes);
  TEST_ASSERT_TRUE(kc.mqtt_start_free_bytes >= 26068u + 12288u + 12288u);
  TEST_ASSERT_EQUAL_UINT32(1024u, kc.http_chunk_bytes);
  TEST_ASSERT_EQUAL_UINT32(0u, kc.status_cache_bytes);
  TEST_ASSERT_EQUAL_UINT32(6496u, board_model::detail::fixed_internal_bytes(board_spec::kc868_a8::kSpec.limits));
  TEST_ASSERT_EQUAL_UINT32(8448u, board_model::detail::largest_operation_bytes(kc));
}

// Rule 16, log tail (Z-881): 0 (none) passes; 2047 fails, 2048 and 4096 pass, 4097 fails.  The KC868-A8 keeps the
// 2 KB minimum (its 8-slot log ring), the ESP32-S3 boards 4 KB.
void test_rule16_log_tail_bytes()
{
  BufferLimits &b = g_spec.limits.buffers;
  b.log_tail_bytes = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  b.log_tail_bytes = board_model::kLogTailMin - 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::BufferLimits), static_cast<int>(validate(g_spec)));
  b.log_tail_bytes = board_model::kLogTailMin;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  b.log_tail_bytes = board_model::kLogTailMax;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  b.log_tail_bytes = board_model::kLogTailMax + 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::BufferLimits), static_cast<int>(validate(g_spec)));
  TEST_ASSERT_EQUAL_UINT32(2048u, board_model::kLogTailMin);
  TEST_ASSERT_EQUAL_UINT32(4096u, board_model::kLogTailMax);
  TEST_ASSERT_EQUAL_UINT32(2048u, board_spec::kc868_a8::kSpec.limits.buffers.log_tail_bytes);
  TEST_ASSERT_EQUAL_UINT32(4096u, board_spec::kc868_a2v3::kSpec.limits.buffers.log_tail_bytes);
}

// Socket counts of the tfbus class (Z-877): 30 TCP 2001 connections and 6 web clients like the full class.
void test_socket_counts_tfbus_class()
{
  const BufferLimits &b = board_spec::waveshare_s3_rs485can::kLimits_tfbus.buffers;
  TEST_ASSERT_EQUAL_UINT32(30u, b.tcp_conns);
  TEST_ASSERT_EQUAL_UINT32(6u, b.http_clients);
}

// Rule 16 socket counts (Z-877): TCP 2001 connections 1..30 (the CLU's MAX_CLIENTS) pass, 0 and 31 fail; web
// clients 2 pass (one stays during the TFTP window), 1 fails; with and without PSRAM.
void test_rule16_socket_counts()
{
  for (const bool psram : { false, true })
  {
    reset_spec();
    if (!psram)
    {
      make_static_no_psram();
    }
    Limits &l = g_spec.limits;
    l.heap_min_free_internal = 12288;
    l.script_reserve_internal = 24576;
    l.buffers.fixed_internal_budget = 8192;
    for (const uint8_t ok : { uint8_t{1}, uint8_t{30} })
    {
      l.buffers.tcp_conns = ok;
      TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
    }
    for (const uint8_t bad : { uint8_t{0}, uint8_t{31} })
    {
      l.buffers.tcp_conns = bad;
      TEST_ASSERT_EQUAL(static_cast<int>(SpecError::BufferLimits), static_cast<int>(validate(g_spec)));
    }
    l.buffers.tcp_conns = 2;
    l.buffers.http_clients = 2;
    TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
    l.buffers.http_clients = 1;
    TEST_ASSERT_EQUAL(static_cast<int>(SpecError::BufferLimits), static_cast<int>(validate(g_spec)));
  }
  TEST_ASSERT_EQUAL_UINT8(30u, board_model::kCluTcpClients);
}

// internal_grant: a request that leaves exactly the reserve passes, one byte more fails; free below the reserve
// refuses everything but a zero request.
void test_internal_grant()
{
  TEST_ASSERT_TRUE(internal_grant(30000u, 30000u - 24576u, 24576u));
  TEST_ASSERT_FALSE(internal_grant(30000u, 30000u - 24576u + 1u, 24576u));
  TEST_ASSERT_TRUE(internal_grant(24576u, 0u, 24576u));
  TEST_ASSERT_FALSE(internal_grant(24576u, 1u, 24576u));
  TEST_ASSERT_FALSE(internal_grant(20000u, 16u, 24576u));
  TEST_ASSERT_TRUE(internal_grant(20000u, 0u, 24576u));
  TEST_ASSERT_TRUE(internal_grant(100000u, 64u, 0u));
}

// Script reserve and answer slots on the S3 boards: 24 KB reserve (above the low-memory threshold), 4 req: answers.
void test_reserve_and_answer_slots_per_board()
{
  for (const BoardSpec *b : { &board_spec::waveshare_s3_lcd43::kSpec, &board_spec::esp32s3_devkit::kSpec,
                              &board_spec::waveshare_s3_rs485can::kSpec, &board_spec::kc868_a2v3::kSpec })
  {
    TEST_ASSERT_EQUAL_UINT32(24u * 1024u, b->limits.script_reserve_internal);
    TEST_ASSERT_TRUE(b->limits.script_reserve_internal >= b->limits.heap_min_free_internal);
    TEST_ASSERT_EQUAL_UINT8(4, b->limits.req_answer_slots);
  }
}

// The ESP32-S3 DevKitC-1 spec passes validate().
void test_devkit_spec_valid()
{
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok),
                    static_cast<int>(validate(board_spec::esp32s3_devkit::kSpec)));
}

// DevKitC-1: the analog input is offered exactly on GPIO1-10 (ADC1); ADC2 (GPIO11-20) is taken by Wi-Fi.
void test_devkit_adc_only_adc1()
{
  const BoardSpec &dk = board_spec::esp32s3_devkit::kSpec;
  for (uint8_t i = 0; i < dk.pin_count; ++i)
  {
    const BoardPin &p = dk.pins[i];
    const bool adc1 = p.gpio >= 1 && p.gpio <= 10;
    TEST_ASSERT_EQUAL_MESSAGE(adc1, (p.caps & kCapAin) != 0, "ADC capability outside GPIO1-10 or missing there");
  }
  TEST_ASSERT_EQUAL_UINT8(10, free_pin_count_with_cap(dk, kCapAin));
}

// DevKitC-1: every default bus (1-Wire GPIO4, RS485 UART1 17/18/16, I2C 8/9) sits on free pins with the caps.
void test_devkit_default_buses_free()
{
  const BoardSpec &dk = board_spec::esp32s3_devkit::kSpec;
  TEST_ASSERT_EQUAL_UINT8(3, dk.default_bus_count);
  for (uint8_t i = 0; i < dk.default_bus_count; ++i)
  {
    TEST_ASSERT_TRUE(board_model::detail::default_bus_pins(dk, dk.default_buses[i]));
    TEST_ASSERT_FALSE(dk.default_buses[i].enabled);
  }
}

// Waveshare ESP32-S3-RS485-CAN: valid spec and stacks, no display, Lua, PSRAM and RTC on (RTC off on the other
// boards), bus maximum {2, 4, 1}, the board lines of the static_asserts, GPIO1 the first analog pin, the octal 8 MB
// variant and the three factory buses (board RS485, 1-Wire GPIO4, I2C 8/9 on controller 1), all off.
void test_rs485can_spec()
{
  namespace rc = board_spec::waveshare_s3_rs485can;
  const BoardSpec &s = rc::kSpec;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(s)));
  TEST_ASSERT_TRUE(validate_stacks(rc::kStacks, s) == StackError::Ok);
  TEST_ASSERT_FALSE(s.features.display);
  TEST_ASSERT_TRUE(s.features.lua);
  TEST_ASSERT_TRUE(s.features.psram);
  TEST_ASSERT_TRUE(s.features.rtc);
  TEST_ASSERT_FALSE(board_spec::waveshare_s3_lcd43::kSpec.features.rtc);
  TEST_ASSERT_FALSE(board_spec::esp32s3_devkit::kSpec.features.rtc);
  TEST_ASSERT_FALSE(board_spec::kc868_a8::kSpec.features.rtc);
  TEST_ASSERT_EQUAL_UINT8(2, s.bus_max.uart);
  TEST_ASSERT_EQUAL_UINT8(4, s.bus_max.onewire);
  TEST_ASSERT_EQUAL_UINT8(1, s.bus_max.i2c_own);
  TEST_ASSERT_EQUAL_UINT8(39, pin_of(s, Role::I2cSda));
  TEST_ASSERT_EQUAL_UINT8(38, pin_of(s, Role::I2cScl));
  TEST_ASSERT_EQUAL_UINT8(17, pin_of(s, Role::Rs485Tx));
  TEST_ASSERT_EQUAL_UINT8(18, pin_of(s, Role::Rs485Rx));
  TEST_ASSERT_EQUAL_UINT8(21, pin_of(s, Role::Rs485De));
  TEST_ASSERT_EQUAL_UINT8(40, pin_of(s, Role::RtcInt));
  TEST_ASSERT_EQUAL_UINT8(1, free_pin_with_cap(s, kCapAin));
  TEST_ASSERT_EQUAL_UINT8(3, s.variant_count); // n16r8, n16r8_tfbus and n16r8_gatealarm
  TEST_ASSERT_EQUAL(static_cast<int>(PsramType::Octal), static_cast<int>(s.variants[0].psram));
  TEST_ASSERT_EQUAL_UINT32(8u << 20, s.variants[0].psram_bytes);
  TEST_ASSERT_EQUAL_UINT8(3, s.default_bus_count);
  const DefaultBus &u = s.default_buses[0];
  TEST_ASSERT_EQUAL(static_cast<int>(BusKind::Uart), static_cast<int>(u.kind));
  TEST_ASSERT_EQUAL_STRING("rs485", u.id);
  TEST_ASSERT_EQUAL_UINT8(0xFF, u.pin_a);
  TEST_ASSERT_EQUAL_UINT8(0xFF, u.pin_b);
  TEST_ASSERT_EQUAL_UINT8(0xFF, u.pin_c);
  TEST_ASSERT_EQUAL_UINT8(kDefaultBusBoardUart, u.unit);
  const DefaultBus &ow = s.default_buses[1];
  TEST_ASSERT_EQUAL(static_cast<int>(BusKind::OneWire), static_cast<int>(ow.kind));
  TEST_ASSERT_EQUAL_STRING("ow1", ow.id);
  TEST_ASSERT_EQUAL_UINT8(4, ow.pin_a);
  const DefaultBus &i2c = s.default_buses[2];
  TEST_ASSERT_EQUAL(static_cast<int>(BusKind::I2c), static_cast<int>(i2c.kind));
  TEST_ASSERT_EQUAL_STRING("i2c1", i2c.id);
  TEST_ASSERT_EQUAL_UINT8(8, i2c.pin_a);
  TEST_ASSERT_EQUAL_UINT8(9, i2c.pin_b);
  TEST_ASSERT_EQUAL_UINT8(1, i2c.unit);
  for (uint8_t i = 0; i < s.default_bus_count; ++i)
  {
    TEST_ASSERT_FALSE(s.default_buses[i].enabled);
  }
}

// Rule 7, board-UART default bus (unit kDefaultBusBoardUart): refused on the DevKitC-1 (no transceiver roles),
// accepted on the Touch-LCD-4.3 (RS485 TX/RX roles), refused there when any of its pins is not 0xFF.
void test_rule7_board_uart_default_bus()
{
  DefaultBus bus{ BusKind::Uart, "rs485", false, 0xFF, 0xFF, 0xFF, kDefaultBusBoardUart };
  BoardSpec dk = board_spec::esp32s3_devkit::kSpec;
  dk.default_buses = &bus;
  dk.default_bus_count = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::DefaultBusPin), static_cast<int>(validate(dk)));
  BoardSpec ws = board_spec::waveshare_s3_lcd43::kSpec;
  ws.default_buses = &bus;
  ws.default_bus_count = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(ws)));
  for (uint8_t which = 0; which < 3; ++which)
  {
    bus.pin_a = which == 0 ? 17 : 0xFF;
    bus.pin_b = which == 1 ? 18 : 0xFF;
    bus.pin_c = which == 2 ? 16 : 0xFF;
    TEST_ASSERT_EQUAL(static_cast<int>(SpecError::DefaultBusPin), static_cast<int>(validate(ws)));
  }
}

// Rule 7 (F9): a board-UART default bus needs the rs485 feature, at most one is allowed, and it does not count against
// bus_max.uart (as in resource_alloc).
void test_rule7_board_uart_feature_and_count()
{
  DefaultBus two[2] = { { BusKind::Uart, "rs485", false, 0xFF, 0xFF, 0xFF, kDefaultBusBoardUart },
                        { BusKind::Uart, "rs485", false, 0xFF, 0xFF, 0xFF, kDefaultBusBoardUart } };
  BoardSpec ws = board_spec::waveshare_s3_lcd43::kSpec;
  ws.default_buses = two;
  ws.default_bus_count = 1;
  ws.bus_max.uart = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(ws)));
  ws.features.rs485 = false;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::DefaultBusPin), static_cast<int>(validate(ws)));
  // Without the CLU emulation the default buses are not used: no rs485 needed.
  ws.features.clu = false;
  TEST_ASSERT_TRUE(validate(ws) != SpecError::DefaultBusPin);
  ws.features.clu = true;
  ws.features.rs485 = true;
  ws.default_bus_count = 2;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::DefaultBusCount), static_cast<int>(validate(ws)));
}

// Rule 7: a GateAlarm class (gate_alarm, no rs485) keeps the board-UART default bus of its board unused: no rs485
// needed; the waveshare_s3_rs485can gatealarm class passes the whole rule set.
void test_rule7_board_uart_gate_alarm()
{
  DefaultBus one[1] = { { BusKind::Uart, "rs485", false, 0xFF, 0xFF, 0xFF, kDefaultBusBoardUart } };
  BoardSpec ws = board_spec::waveshare_s3_lcd43::kSpec;
  ws.default_buses = one;
  ws.default_bus_count = 1;
  ws.bus_max.uart = 0;
  ws.features.rs485 = false;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::DefaultBusPin), static_cast<int>(validate(ws)));
  ws.features.gate_alarm = true;
  TEST_ASSERT_TRUE(validate(ws) != SpecError::DefaultBusPin);
  namespace rc = board_spec::waveshare_s3_rs485can;
  const uint8_t i = class_index(rc::kBoard, Firmware::GateAlarm);
  TEST_ASSERT_TRUE(i < rc::kBoard.class_count);
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok),
                    static_cast<int>(validate(resolve(rc::kBoard, rc::kBoard.classes[i]))));
}

// A board without a display may have PSRAM (rule 8 ties PSRAM to the psram feature, not to the display).
void test_no_display_with_psram_allowed()
{
  g_variants[0].psram = PsramType::Octal;
  g_variants[0].psram_bytes = 8u << 20;
  g_spec.features.display = false;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  TEST_ASSERT_FALSE(board_spec::esp32s3_devkit::kSpec.features.display);
  TEST_ASSERT_EQUAL(static_cast<int>(PsramType::Octal),
                    static_cast<int>(board_spec::esp32s3_devkit::kVariant_n16r8.psram));
}

// Lookups on the Waveshare spec.
void test_lookups()
{
  const BoardSpec &ws = board_spec::waveshare_s3_lcd43::kSpec;
  TEST_ASSERT_EQUAL_UINT8(7, pin_of(ws, Role::LcdPclk));
  TEST_ASSERT_EQUAL_UINT8(6, free_pin_with_cap(ws, kCapAin));
  TEST_ASSERT_EQUAL_UINT8(1, free_pin_count_with_cap(ws, kCapAin));
  TEST_ASSERT_EQUAL_UINT8(1, pin_count_of(ws, Role::LcdData, 15));
  TEST_ASSERT_EQUAL_UINT8(0xFF, pin_of(ws, Role::Eth));
  TEST_ASSERT_EQUAL_UINT8(0xFF, free_pin_with_cap(ws, kCapUartTx));
}

// Waveshare microSD pins GPIO11-13 in mode "gpio": digital in/out and I2C (Z-512, own I2C bus on GPIO11/12 of
// docs/testy.md 89/90), no ADC.
void test_waveshare_sd_gpio_caps()
{
  const BoardFunction &sd = board_spec::waveshare_s3_lcd43::kSpec.functions[0];
  TEST_ASSERT_EQUAL_STRING("sd", sd.id);
  TEST_ASSERT_EQUAL_UINT8(kCapDin | kCapDout | kCapI2c, sd.gpio_caps);
  TEST_ASSERT_EQUAL_UINT8(0, sd.gpio_caps & kCapAin);
}





// Rule 12: a fixed module set larger than the module limit is refused, one equal to it is accepted.
void test_rule12_fixed_set_above_limit()
{
  static const FixedModule kTwo[] = { { "IO_MODULE_DIN_8", "IO_MODULE_DIN_8", nullptr, 0 },
                                      { "DIGITAL_INPUT_MINI_FM", "DIGITAL_INPUT_MINI_FM", nullptr, 0 } };
  g_spec.module_set = ModuleSet{ kTwo, 2, true, false };
  g_spec.limits.tfbus_modules = 2;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.tfbus_modules = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FixedAboveLimit), static_cast<int>(validate(g_spec)));
}

// Rule 13: fewer PCF857x instances than board devices is refused; as many is accepted.
void test_rule13_pcf_instances_below_devices()
{
  g_spec.devices = g_devices;
  g_spec.device_count = 1;
  g_spec.limits.pcf_instances = 1;
  g_spec.features.lua = true;
  g_spec.features.psram = true;
  g_spec.limits.lua_heap_bytes = 2u << 20;
  g_spec.limits.coroutines = 256;
  g_spec.module_types = ModuleTypes{ true, true, true, true, true };
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.pcf_instances = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::PcfBelowDevices), static_cast<int>(validate(g_spec)));
}

// Rule 14, Lua board: a Lua heap of 0 or no coroutine is refused (the static engine sizes must be 0 since Z-719:
// test_rule14_lua_static_sizes_zero).
void test_rule14_lua_script_limits()
{
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.lua_heap_bytes = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
  reset_spec();
  g_spec.limits.coroutines = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
}

// Rule 14, static engine: a Lua heap or coroutines are refused, and so is a line buffer or action table of 0.
void test_rule14_static_script_limits()
{
  make_static_no_psram();
  g_spec.limits.lua_heap_bytes = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
  make_static_no_psram();
  g_spec.limits.coroutines = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
  make_static_no_psram();
  g_spec.limits.script_line_bytes = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
}

// Rule 14, static engine (Z-719): an anomaly list or a waiting place of 0 is refused; both above 0 pass.
void test_rule14_static_tables()
{
  make_static_no_psram();
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  make_static_no_psram();
  set_static_tables(0, 8);
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
  make_static_no_psram();
  set_static_tables(64, 0);
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
  make_static_no_psram();
  set_static_tables(64, 8, 0);
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
}

// Rule 14, Lua engine (Z-719): a static engine size above 0 on a Lua board is refused (that engine is not compiled).
void test_rule14_lua_static_sizes_zero()
{
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.static_anomalies = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
  reset_spec();
  g_spec.limits.static_waits = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
  reset_spec();
  g_spec.limits.static_text_max = 64;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
  reset_spec();
  g_spec.limits.script_line_bytes = 512;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
}

// Rule 18 (Z-726): the web server's idle floor 0 and 999 per mille pass, 1000 and above fail; every board spec uses
// 250 per mille.
void test_rule18_http_idle_floor()
{
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.http_idle_min_permille = 999;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.http_idle_min_permille = 1000;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::HttpIdleFloor), static_cast<int>(validate(g_spec)));
  g_spec.limits.http_idle_min_permille = 1001;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::HttpIdleFloor), static_cast<int>(validate(g_spec)));
  TEST_ASSERT_EQUAL_UINT16(250, board_spec::kc868_a8::kSpec.limits.http_idle_min_permille);
  TEST_ASSERT_EQUAL_UINT16(250, board_spec::waveshare_s3_lcd43::kSpec.limits.http_idle_min_permille);
  TEST_ASSERT_EQUAL_UINT16(250, board_spec::esp32s3_devkit::kSpec.limits.http_idle_min_permille);
}

// Rule 30 (D8): fault_instances 0 and 17 fail, 1 and 16 pass; fault_instances above fault_entries fails, equal
// passes; the board values are 8 / 64 with PSRAM and 2 / 24 on the LITE board.
void test_rule30_fault_limits()
{
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.fault_instances = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FaultLimits), static_cast<int>(validate(g_spec)));
  g_spec.limits.fault_instances = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.fault_instances = 16;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.fault_instances = 17;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FaultLimits), static_cast<int>(validate(g_spec)));
  g_spec.limits.fault_instances = 8;
  g_spec.limits.fault_entries = 7;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FaultLimits), static_cast<int>(validate(g_spec)));
  g_spec.limits.fault_entries = 8;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  TEST_ASSERT_EQUAL_UINT8(2, board_spec::kc868_a8::kSpec.limits.fault_instances);
  TEST_ASSERT_EQUAL_UINT8(24, board_spec::kc868_a8::kSpec.limits.fault_entries);
  TEST_ASSERT_EQUAL_UINT8(8, board_spec::waveshare_s3_lcd43::kSpec.limits.fault_instances);
  TEST_ASSERT_EQUAL_UINT8(64, board_spec::esp32s3_devkit::kSpec.limits.fault_entries);
}

// Asserts that validate(g_spec) returns `expected`.
void expect_spec(SpecError expected)
{
  TEST_ASSERT_EQUAL(static_cast<int>(expected), static_cast<int>(validate(g_spec)));
}

// Rule 31: notifier log entries 0 and 101 fail, 1 and 100 pass.
void test_rule31_notify_log_entries()
{
  BufferLimits &b = g_spec.limits.buffers;
  b.notify_log_entries = 0;
  expect_spec(SpecError::NotifyLimits);
  b.notify_log_entries = 1;
  expect_spec(SpecError::Ok);
  b.notify_log_entries = 100;
  expect_spec(SpecError::Ok);
  b.notify_log_entries = 101;
  expect_spec(SpecError::NotifyLimits);
}

// Rule 31: faults per notifier message 0 and 21 fail, 1 and 20 pass.
void test_rule31_notify_faults_max()
{
  BufferLimits &b = g_spec.limits.buffers;
  b.notify_faults_max = 0;
  expect_spec(SpecError::NotifyLimits);
  b.notify_faults_max = 1;
  expect_spec(SpecError::Ok);
  b.notify_faults_max = 20;
  expect_spec(SpecError::Ok);
  b.notify_faults_max = 21;
  expect_spec(SpecError::NotifyLimits);
}

// Rule 31: notifier delivery queue 0 and 17 fail, 1 and 16 pass.
void test_rule31_notify_outbox()
{
  BufferLimits &b = g_spec.limits.buffers;
  b.notify_outbox = 0;
  expect_spec(SpecError::NotifyLimits);
  b.notify_outbox = 1;
  expect_spec(SpecError::Ok);
  b.notify_outbox = 16;
  expect_spec(SpecError::Ok);
  b.notify_outbox = 17;
  expect_spec(SpecError::NotifyLimits);
}

// Rule 31 without the notify feature (LITE, operator 2026-11-25): all three sizes 0 pass, any of them 1 fails; the
// LITE board has the feature off with 0 sizes, the PSRAM boards have it on with 100 / 20 / 16.
void test_rule31_notify_off()
{
  BufferLimits &b = g_spec.limits.buffers;
  g_spec.features.notify = false;
  expect_spec(SpecError::NotifyLimits);
  b.notify_log_entries = 0;
  b.notify_faults_max = 0;
  b.notify_outbox = 0;
  expect_spec(SpecError::Ok);
  b.notify_log_entries = 1;
  expect_spec(SpecError::NotifyLimits);
  b.notify_log_entries = 0;
  b.notify_faults_max = 1;
  expect_spec(SpecError::NotifyLimits);
  b.notify_faults_max = 0;
  b.notify_outbox = 1;
  expect_spec(SpecError::NotifyLimits);
  TEST_ASSERT_FALSE(board_spec::kc868_a8::kSpec.features.notify);
  TEST_ASSERT_EQUAL_UINT16(0, board_spec::kc868_a8::kSpec.limits.buffers.notify_log_entries);
  TEST_ASSERT_TRUE(board_spec::esp32s3_devkit::kSpec.features.notify);
  TEST_ASSERT_EQUAL_UINT16(100, board_spec::esp32s3_devkit::kSpec.limits.buffers.notify_log_entries);
  TEST_ASSERT_EQUAL_UINT8(20, board_spec::waveshare_s3_lcd43::kSpec.limits.buffers.notify_faults_max);
  TEST_ASSERT_EQUAL_UINT8(16, board_spec::waveshare_s3_rs485can::kSpec.limits.buffers.notify_outbox);
}

// Rule 19 (Z-752): a pin sample period of 0 fails, 1 and 255 pass; every board spec samples every 10 ms (operator
// 2026-10-20, Z-770).
void test_rule19_pin_sampling()
{
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.pin_sample_ms = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::PinSampling), static_cast<int>(validate(g_spec)));
  g_spec.limits.pin_sample_ms = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.pin_sample_ms = 255;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  TEST_ASSERT_EQUAL_UINT8(10, board_spec::kc868_a8::kSpec.limits.pin_sample_ms);
  TEST_ASSERT_EQUAL_UINT8(10, board_spec::waveshare_s3_lcd43::kSpec.limits.pin_sample_ms);
  TEST_ASSERT_EQUAL_UINT8(10, board_spec::esp32s3_devkit::kSpec.limits.pin_sample_ms);
}

// Rule 20 (A-60): the file store limits of a variant fit its LittleFS partition: per file at most the total (equal
// passes, one byte more fails), the total below the partition (one byte below passes, equal fails); a variant
// without a partition size is not checked; the S3 variants keep 512 KB / 2 MB.
void test_rule20_file_store()
{
  g_variants[0].fs_bytes = 128u << 10;
  g_variants[0].tftp_file_bytes = 24u << 10;
  g_variants[0].tftp_store_bytes = 24u << 10;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_variants[0].tftp_file_bytes = (24u << 10) + 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FileStore), static_cast<int>(validate(g_spec)));
  g_variants[0].tftp_file_bytes = 24u << 10;
  g_variants[0].tftp_store_bytes = (128u << 10) - 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_variants[0].tftp_store_bytes = 128u << 10;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FileStore), static_cast<int>(validate(g_spec)));
  g_variants[0].fs_bytes = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  // The old KC868 limits (128 KB / 256 KB) do not fit the new 128 KB partition.
  g_variants[0].fs_bytes = 128u << 10;
  g_variants[0].tftp_file_bytes = 128u << 10;
  g_variants[0].tftp_store_bytes = 256u << 10;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FileStore), static_cast<int>(validate(g_spec)));
  TEST_ASSERT_EQUAL_UINT32(512u << 10, board_spec::waveshare_s3_lcd43::kVariant_n16r8.tftp_file_bytes);
  TEST_ASSERT_EQUAL_UINT32(2u << 20, board_spec::waveshare_s3_lcd43::kVariant_n16r8.tftp_store_bytes);
  TEST_ASSERT_EQUAL_UINT32(512u << 10, board_spec::esp32s3_devkit::kVariant_n16r8.tftp_file_bytes);
  TEST_ASSERT_EQUAL_UINT32(2u << 20, board_spec::esp32s3_devkit::kVariant_n16r8.tftp_store_bytes);
}

// Rule 17: the smartpanel feature without lua is refused (PSRAM on, so rule 8 does not decide); with lua it passes.
void test_rule17_smartpanel_needs_lua()
{
  g_spec.features.lua = false;
  g_spec.limits.lua_heap_bytes = 0;
  g_spec.limits.coroutines = 0;
  g_spec.limits.script_line_bytes = 512;
  set_static_tables(64, 8);
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.features.smartpanel = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::SmartpanelWithoutLua), static_cast<int>(validate(g_spec)));
  reset_spec();
  g_spec.features.smartpanel = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
}

// Rule 17, the tfbus form: without lua the smartpanel feature passes only as the TF-Bus SmartPanel module (tfbus_slave
// and the SmartPanel among the board's TF-Bus module types); either one alone is refused.
void test_rule17_smartpanel_module_model()
{
  g_spec.features.lua = false;
  g_spec.limits.lua_heap_bytes = 0;
  g_spec.limits.coroutines = 0;
  g_spec.limits.script_line_bytes = 512;
  set_static_tables(64, 8);
  g_spec.features.smartpanel = true;
  g_spec.features.tfbus_slave = true;
  g_spec.tfbus.module_types.smartpanel = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.tfbus.module_types.smartpanel = false;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::SmartpanelWithoutLua), static_cast<int>(validate(g_spec)));
  g_spec.tfbus.module_types.smartpanel = true;
  g_spec.features.tfbus_slave = false;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::SmartpanelWithoutLua), static_cast<int>(validate(g_spec)));
}

// Rule 21 (Z-779): on a PCF85063 board the rtc feature and the RTC crystal load come together; either one alone is
// refused.
void test_rule21_rtc_load()
{
  g_spec.rtc_chip = RtcChip::Pcf85063;
  g_spec.features.rtc = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::RtcLoad), static_cast<int>(validate(g_spec)));
  g_spec.rtc_load = RtcLoad::Pf12_5;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.features.rtc = false;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::RtcLoad), static_cast<int>(validate(g_spec)));
}

// Rule 21 by chip: every combination of rtc, rtc_chip and rtc_load.  Valid: no RTC with no chip and no load, a
// PCF85063 with a load, a DS3231 without one.
void test_rule21_rtc_chip()
{
  for (const bool rtc : { false, true })
  {
    for (const RtcChip chip : { RtcChip::None, RtcChip::Pcf85063, RtcChip::Ds3231 })
    {
      for (const RtcLoad load : { RtcLoad::None, RtcLoad::Pf7, RtcLoad::Pf12_5 })
      {
        reset_spec();
        g_spec.features.rtc = rtc;
        g_spec.rtc_chip = chip;
        g_spec.rtc_load = load;
        const bool ok = (!rtc && chip == RtcChip::None && load == RtcLoad::None) ||
                        (rtc && chip == RtcChip::Pcf85063 && load != RtcLoad::None) ||
                        (rtc && chip == RtcChip::Ds3231 && load == RtcLoad::None);
        TEST_ASSERT_EQUAL(static_cast<int>(ok ? SpecError::Ok : SpecError::RtcLoad),
                          static_cast<int>(validate(g_spec)));
      }
    }
  }
}

// Rule 15: a fixed module of a family left out (or of an unknown type) is refused; its family on passes.
void test_rule15_fixed_type_not_compiled()
{
  static const FixedModule kSet[] = { { "IO_MODULE_DIN_8", "IO_MODULE_DIN_8", nullptr, 0 },
                                      { "ONE_WIRE", "ONE_WIRE", nullptr, 0 } };
  g_spec.module_set = ModuleSet{ kSet, 2, true, false };
  g_spec.module_types = ModuleTypes{ true, false, false, true, false };
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.module_types.one_wire = false;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FixedTypeNotCompiled), static_cast<int>(validate(g_spec)));
  static const FixedModule kUnknown[] = { { "NO_SUCH_MODULE", "NO_SUCH_MODULE", nullptr, 0 } };
  g_spec.module_types = ModuleTypes{ true, true, true, true, true };
  g_spec.module_set = ModuleSet{ kUnknown, 1, true, false };
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FixedTypeNotCompiled), static_cast<int>(validate(g_spec)));
}

// Rule 29 (Z-936): a fixed module name of 0 or 33 characters (or none) is refused, 1 and 32 characters pass; both
// KC868 boards name their modules INTERNAL_<type>.
void test_rule29_fixed_module_name()
{
  static const FixedModule kEmpty[] = { { "IO_MODULE_DIN_8", "", nullptr, 0 } };
  static const FixedModule kNone[] = { { "IO_MODULE_DIN_8", nullptr, nullptr, 0 } };
  static const FixedModule kOne[] = { { "IO_MODULE_DIN_8", "A", nullptr, 0 } };
  static const FixedModule k32[] = { { "IO_MODULE_DIN_8", "ABCDEFGHIJKLMNOPQRSTUVWXYZ012345", nullptr, 0 } };
  static const FixedModule k33[] = { { "IO_MODULE_DIN_8", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456", nullptr, 0 } };
  g_spec.module_types = ModuleTypes{ true, true, true, true, true };
  g_spec.module_set = ModuleSet{ kEmpty, 1, true, false };
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FixedModuleName), static_cast<int>(validate(g_spec)));
  g_spec.module_set = ModuleSet{ kNone, 1, true, false };
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FixedModuleName), static_cast<int>(validate(g_spec)));
  g_spec.module_set = ModuleSet{ kOne, 1, true, false };
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.module_set = ModuleSet{ k32, 1, true, false };
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.module_set = ModuleSet{ k33, 1, true, false };
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FixedModuleName), static_cast<int>(validate(g_spec)));
  TEST_ASSERT_EQUAL_STRING("INTERNAL_IO_MODULE_DIN_8", board_spec::kc868_a8::kFixedModules[0].name);
  TEST_ASSERT_EQUAL_STRING("INTERNAL_DIGITAL_INPUT_MINI_FM", board_spec::kc868_a8::kFixedModules[1].name);
  TEST_ASSERT_EQUAL_STRING("INTERNAL_IO_MODULE_DIN_8", board_spec::kc868_a2v3::kFixedModules[0].name);
  TEST_ASSERT_TRUE(board_spec::kc868_a2v3::kSpec.module_set.locked);
  TEST_ASSERT_TRUE(board_spec::kc868_a2v3::kSpec.module_set.open);
}

// Every catalogue type of grenton_devices has a module family, and only its own switch turns it off.
void test_every_catalogue_type_has_family()
{
  const ModuleTypes all{ true, true, true, true, true };
  const ModuleTypes none{};
  const auto &families = board_model::detail::kModuleFamilies;
  TEST_ASSERT_EQUAL_size_t(sizeof families / sizeof families[0], grenton::devices::type_count());
  for (size_t i = 0; i < grenton::devices::type_count(); ++i)
  {
    grenton::devices::TypeView type;
    TEST_ASSERT_TRUE(grenton::devices::type_at(i, type));
    TEST_ASSERT_TRUE_MESSAGE(module_type_compiled(all, type.name), type.name);
    TEST_ASSERT_FALSE_MESSAGE(module_type_compiled(none, type.name), type.name);
  }
  TEST_ASSERT_FALSE(module_type_compiled(all, nullptr));
  TEST_ASSERT_FALSE(module_type_compiled(all, "IO_MODULE_DIN"));
  ModuleTypes one = all;
  one.din_mini = false;
  TEST_ASSERT_TRUE(module_type_compiled(one, "IO_MODULE_DIN_8"));
  TEST_ASSERT_FALSE(module_type_compiled(one, "DIGITAL_INPUT_MINI_FM"));
}

// The S3 boards keep today's behaviour with the new fields: Lua and PSRAM on, every module family compiled, the
// static engine sizes 0, Lua heap 2 MB and 256 coroutines.
void test_s3_new_spec_fields()
{
  for (const BoardSpec *b : { &board_spec::waveshare_s3_lcd43::kSpec, &board_spec::esp32s3_devkit::kSpec,
                              &board_spec::waveshare_s3_rs485can::kSpec, &board_spec::kc868_a2v3::kSpec })
  {
    TEST_ASSERT_TRUE(b->features.lua);
    TEST_ASSERT_TRUE(b->features.psram);
    const ModuleTypes &t = b->module_types;
    TEST_ASSERT_TRUE(t.io_din8 && t.din_mini && t.analog_din && t.one_wire && t.smartpanel);
    TEST_ASSERT_EQUAL_UINT16(0, b->limits.script_line_bytes);
    TEST_ASSERT_EQUAL_UINT16(0, b->limits.static_anomalies);
    TEST_ASSERT_EQUAL_UINT8(0, b->limits.static_waits);
    TEST_ASSERT_EQUAL_UINT16(0, b->limits.static_text_max);
    TEST_ASSERT_EQUAL_UINT32(2u << 20, b->limits.lua_heap_bytes);
    TEST_ASSERT_EQUAL_UINT16(256, b->limits.coroutines);
  }
}

// Stack table per board: both S3 boards (octal PSRAM) 24/8/8/4/6/6 KB (no dinsamp since 0.5.6) and the esp-mqtt task
// 6 KB, the task stacks in PSRAM but httpd internal (its handlers map flash, 0.3.25) and the 10 KB Lua reserve; every
// table validates.
void test_stack_table_per_board()
{
  TEST_ASSERT_TRUE(has_psram(board_spec::waveshare_s3_lcd43::kVariants[0]));
  TEST_ASSERT_TRUE(has_psram(board_spec::esp32s3_devkit::kVariants[0]));
  TEST_ASSERT_TRUE(has_psram(board_spec::waveshare_s3_rs485can::kVariants[0]));
  TEST_ASSERT_TRUE(has_psram(board_spec::kc868_a2v3::kVariants[0]));
  for (const StackPlan *p : { &board_spec::waveshare_s3_lcd43::kStacks, &board_spec::esp32s3_devkit::kStacks,
                              &board_spec::waveshare_s3_rs485can::kStacks, &board_spec::kc868_a2v3::kStacks })
  {
    TEST_ASSERT_EQUAL_UINT32(24u * 1024u, p->grenton);
    TEST_ASSERT_EQUAL_UINT32(8u * 1024u, p->httpd);
    TEST_ASSERT_EQUAL_UINT32(8u * 1024u, p->loop_task);
    TEST_ASSERT_EQUAL_UINT32(4u * 1024u, p->logcon);
    TEST_ASSERT_EQUAL_UINT32(6u * 1024u, p->cluplug);
    TEST_ASSERT_EQUAL_UINT32(6u * 1024u, p->cluio);
    TEST_ASSERT_EQUAL_UINT32(6u * 1024u, p->mqtt_client);
    TEST_ASSERT_TRUE(p->psram);
    TEST_ASSERT_FALSE(p->httpd_psram);
    TEST_ASSERT_EQUAL_UINT32(10u * 1024u, p->lua_c_stack_reserve);
  }
  TEST_ASSERT_TRUE(validate_stacks(board_spec::waveshare_s3_lcd43::kStacks, board_spec::waveshare_s3_lcd43::kSpec) ==
                   StackError::Ok);
  TEST_ASSERT_TRUE(validate_stacks(board_spec::esp32s3_devkit::kStacks, board_spec::esp32s3_devkit::kSpec) ==
                   StackError::Ok);
  TEST_ASSERT_TRUE(validate_stacks(board_spec::waveshare_s3_rs485can::kStacks,
                                   board_spec::waveshare_s3_rs485can::kSpec) == StackError::Ok);
  TEST_ASSERT_TRUE(validate_stacks(board_spec::kc868_a2v3::kStacks, board_spec::kc868_a2v3::kSpec) == StackError::Ok);
}

// validate_stacks() rule 1: every stack at least kMinTaskStackBytes (3 KB): at the minimum ok, one byte below refused.
void test_stack_rule_minimum()
{
  const BoardSpec &ws = board_spec::waveshare_s3_lcd43::kSpec;
  const StackPlan ok = board_spec::waveshare_s3_lcd43::kStacks;
  TEST_ASSERT_EQUAL_UINT32(3u * 1024u, kMinTaskStackBytes);
  TEST_ASSERT_TRUE(validate_stacks(ok, ws) == StackError::Ok);
  for (uint32_t StackPlan::*field : { &StackPlan::grenton, &StackPlan::httpd, &StackPlan::loop_task, &StackPlan::logcon,
                                      &StackPlan::cluplug, &StackPlan::cluio,
                                      &StackPlan::mqtt_client })
  {
    StackPlan p = ok;
    p.*field = kMinTaskStackBytes;
    TEST_ASSERT_TRUE(validate_stacks(p, ws) != StackError::StackBelowMinimum);
    p.*field = kMinTaskStackBytes - 1u;
    TEST_ASSERT_TRUE(validate_stacks(p, ws) == StackError::StackBelowMinimum);
  }
}

// The tfbus stack (docs/tfbus-spec.md §5.2): 4 KB on every board and checked by rule 1 like the others.
void test_stack_tfbus()
{
  for (const StackPlan *p : { &board_spec::waveshare_s3_lcd43::kStacks, &board_spec::esp32s3_devkit::kStacks,
                              &board_spec::waveshare_s3_rs485can::kStacks, &board_spec::kc868_a2v3::kStacks,
                              &board_spec::kc868_a8::kStacks })
  {
    TEST_ASSERT_EQUAL_UINT32(4u * 1024u, p->tfbus);
  }
  const BoardSpec &ws = board_spec::waveshare_s3_lcd43::kSpec;
  StackPlan p = board_spec::waveshare_s3_lcd43::kStacks;
  p.tfbus = kMinTaskStackBytes;
  TEST_ASSERT_TRUE(validate_stacks(p, ws) == StackError::Ok);
  p.tfbus = kMinTaskStackBytes - 1u;
  TEST_ASSERT_TRUE(validate_stacks(p, ws) == StackError::StackBelowMinimum);
}

// The portal stack (Z-853; Z-878: 4 KB on every board, always internal RAM because its TCP connect must not run on a
// PSRAM stack, cfg::kTaskPortal), checked by rule 1 like the others (at the minimum ok, one byte below refused).
void test_stack_portal()
{
  for (const StackPlan *p : { &board_spec::waveshare_s3_lcd43::kStacks, &board_spec::esp32s3_devkit::kStacks,
                              &board_spec::waveshare_s3_rs485can::kStacks, &board_spec::kc868_a2v3::kStacks })
  {
    TEST_ASSERT_EQUAL_UINT32(4u * 1024u, p->portal);
    TEST_ASSERT_TRUE(p->psram);
  }
  TEST_ASSERT_EQUAL_UINT32(4u * 1024u, board_spec::kc868_a8::kStacks.portal);
  TEST_ASSERT_FALSE(board_spec::kc868_a8::kStacks.psram);
  const BoardSpec &ws = board_spec::waveshare_s3_lcd43::kSpec;
  StackPlan p = board_spec::waveshare_s3_lcd43::kStacks;
  p.portal = kMinTaskStackBytes;
  TEST_ASSERT_TRUE(validate_stacks(p, ws) == StackError::Ok);
  p.portal = kMinTaskStackBytes - 1u;
  TEST_ASSERT_TRUE(validate_stacks(p, ws) == StackError::StackBelowMinimum);
}

// validate_stacks() rules 2-3: the Lua reserve above the require gap (8436 B: equal fails, one more passes) and below
// the grenton stack (equal fails, one less passes).
void test_stack_rule_lua_reserve()
{
  const BoardSpec &kc = board_spec::waveshare_s3_lcd43::kSpec;
  StackPlan p = board_spec::waveshare_s3_lcd43::kStacks;
  TEST_ASSERT_EQUAL_UINT32(8436u, kLuaRequireGapBytes);
  p.lua_c_stack_reserve = kLuaRequireGapBytes;
  TEST_ASSERT_TRUE(validate_stacks(p, kc) == StackError::ReserveNotAboveGap);
  p.lua_c_stack_reserve = kLuaRequireGapBytes + 1u;
  TEST_ASSERT_TRUE(validate_stacks(p, kc) == StackError::Ok);
  p.lua_c_stack_reserve = p.grenton;
  TEST_ASSERT_TRUE(validate_stacks(p, kc) == StackError::ReserveNotBelowStack);
  p.lua_c_stack_reserve = p.grenton - 1u;
  TEST_ASSERT_TRUE(validate_stacks(p, kc) == StackError::Ok);
}

// validate_stacks() rule 4: PSRAM stacks (the task stacks or the httpd stack, each alone) fail on a spec with a variant
// without PSRAM (the test spec; validate() refuses such a board too) and pass on Waveshare; internal stacks pass on
// both; with the psram feature off they fail also when the variant has PSRAM.
void test_stack_rule_psram()
{
  g_variants[0].psram = PsramType::None;
  StackPlan p = board_spec::waveshare_s3_lcd43::kStacks;
  p.psram = true;
  p.httpd_psram = false;
  TEST_ASSERT_TRUE(validate_stacks(p, g_spec) == StackError::PsramWithoutPsram);
  TEST_ASSERT_TRUE(validate_stacks(p, board_spec::waveshare_s3_lcd43::kSpec) == StackError::Ok);
  p.psram = false;
  TEST_ASSERT_TRUE(validate_stacks(p, board_spec::waveshare_s3_lcd43::kSpec) == StackError::Ok);
  TEST_ASSERT_TRUE(validate_stacks(p, g_spec) == StackError::Ok);
  p.httpd_psram = true;
  TEST_ASSERT_TRUE(validate_stacks(p, g_spec) == StackError::PsramWithoutPsram);
  TEST_ASSERT_TRUE(validate_stacks(p, board_spec::waveshare_s3_lcd43::kSpec) == StackError::Ok);
  // The psram feature off refuses PSRAM stacks even when the variant has PSRAM.
  reset_spec();
  p.httpd_psram = false;
  p.psram = true;
  TEST_ASSERT_TRUE(validate_stacks(p, g_spec) == StackError::Ok);
  g_spec.features.psram = false;
  TEST_ASSERT_TRUE(validate_stacks(p, g_spec) == StackError::PsramWithoutPsram);
  p.psram = false;
  TEST_ASSERT_TRUE(validate_stacks(p, g_spec) == StackError::Ok);
}

// validate_stacks() rule 5: with the mqtt_tls feature the esp-mqtt task stack at least 6 KB (equal passes, one byte
// below refused); without it the 4 KB of the KC868-A8 passes.
void test_stack_rule_mqtt_tls()
{
  StackPlan p = board_spec::waveshare_s3_lcd43::kStacks;
  const BoardSpec &ws = board_spec::waveshare_s3_lcd43::kSpec;
  TEST_ASSERT_TRUE(ws.features.mqtt_tls);
  TEST_ASSERT_EQUAL_UINT32(6u * 1024u, kMqttTlsStackBytes);
  p.mqtt_client = kMqttTlsStackBytes;
  TEST_ASSERT_TRUE(validate_stacks(p, ws) == StackError::Ok);
  p.mqtt_client = kMqttTlsStackBytes - 1u;
  TEST_ASSERT_TRUE(validate_stacks(p, ws) == StackError::MqttStackBelowTls);
  TEST_ASSERT_FALSE(board_spec::kc868_a8::kSpec.features.mqtt_tls);
  p = board_spec::kc868_a8::kStacks;
  TEST_ASSERT_TRUE(validate_stacks(p, board_spec::kc868_a8::kSpec) == StackError::Ok);
}

// Rule 16, MQTT start threshold (Z-742), on every board: the low-memory floor plus both esp-mqtt buffers passes, one
// byte below fails; the same on a PSRAM spec.
void test_rule16_mqtt_start_free()
{
  for (const bool psram : { false, true })
  {
    reset_spec();
    if (!psram)
    {
      make_static_no_psram();
    }
    Limits &l = g_spec.limits;
    l.heap_min_free_internal = 12288;
    l.script_reserve_internal = 24576;
    l.buffers.fixed_internal_budget = 8192;
    l.buffers.mqtt_in_buffer_bytes = 512;
    l.buffers.mqtt_out_buffer_bytes = 1024;
    l.buffers.mqtt_start_free_bytes = 12288 + 512 + 1024;
    TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
    l.buffers.mqtt_start_free_bytes = 12288 + 512 + 1024 - 1;
    TEST_ASSERT_EQUAL(static_cast<int>(SpecError::BufferLimits), static_cast<int>(validate(g_spec)));
  }
}

// Rule 16 web replies (Z-743): the chunk at kHttpChunkMin and kHttpChunkMax passes, one byte outside fails on every
// board; a reply cache passes with PSRAM and fails without it.
void test_rule16_web_reply()
{
  for (const bool psram : { false, true })
  {
    reset_spec();
    if (!psram)
    {
      make_static_no_psram();
    }
    Limits &l = g_spec.limits;
    l.heap_min_free_internal = 12288;
    l.script_reserve_internal = 24576;
    l.buffers.fixed_internal_budget = 8192;
    l.buffers.mqtt_start_free_bytes = 64u << 10;
    for (const uint32_t ok : { board_model::kHttpChunkMin, board_model::kHttpChunkMax })
    {
      l.buffers.http_chunk_bytes = static_cast<uint16_t>(ok);
      TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
    }
    for (const uint32_t bad : { board_model::kHttpChunkMin - 1, board_model::kHttpChunkMax + 1 })
    {
      l.buffers.http_chunk_bytes = static_cast<uint16_t>(bad);
      TEST_ASSERT_EQUAL(static_cast<int>(SpecError::BufferLimits), static_cast<int>(validate(g_spec)));
    }
    l.buffers.http_chunk_bytes = 1024;
    l.buffers.status_cache_bytes = 16384;
    const SpecError want = psram ? SpecError::Ok : SpecError::BufferLimits;
    TEST_ASSERT_EQUAL(static_cast<int>(want), static_cast<int>(validate(g_spec)));
  }
}

// Boot frame of the board outputs: PCF8574 relays (active low) get one byte 0xFF, PCF8574 inputs nothing; a PCF8575
// active-high output two bytes 0x00; an MCP23017 nothing.
void test_output_off_frame()
{
  uint8_t out[2] = { 0x55, 0x55 };
  const BoardDevice din{ "din", "DI", DeviceKind::Pcf8574, 0x22, true, true, 16, "di", 8 };
  const BoardDevice rel{ "rel", "K", DeviceKind::Pcf8574, 0x24, false, true, 0xFF, "k", 8 };
  TEST_ASSERT_EQUAL_UINT8(0, output_off_frame(din, out));
  TEST_ASSERT_EQUAL_UINT8(1, output_off_frame(rel, out));
  TEST_ASSERT_EQUAL_HEX8(0xFF, out[0]);
  BoardDevice d16{ "o", "O", DeviceKind::Pcf8575, 0x20, false, false, 0xFF, "o", 16 };
  TEST_ASSERT_EQUAL_UINT8(2, output_off_frame(d16, out));
  TEST_ASSERT_EQUAL_HEX8(0x00, out[0]);
  TEST_ASSERT_EQUAL_HEX8(0x00, out[1]);
  d16.kind = DeviceKind::Mcp23017;
  TEST_ASSERT_EQUAL_UINT8(0, output_off_frame(d16, out));
}

// Rule 3 (ethernet) with an RMII interface: complete (PHY, clock, RMII, MDC, MDIO and clock pins) passes; a missing
// MDC pin, no PHY chip or no clock source is refused.
void test_rule3_rmii_ethernet()
{
  BoardPin pins[] = {
    { 1, Role::None, kCapDin, false, "", "" },
    { 17, Role::Eth, kCapNone, false, "", "", kEthLineClk },
    { 18, Role::Eth, kCapNone, false, "", "", kEthLineMdio },
    { 19, Role::Eth, kCapNone, false, "", "", kEthLineRmii },
    { 23, Role::Eth, kCapNone, false, "", "", kEthLineMdc },
  };
  g_spec.pins = pins;
  g_spec.pin_count = 5;
  g_spec.features.ethernet = true;
  g_netifs[0] = NetIf{ NetKind::EthRmii, EthPhy::Lan8720, 0, -1, EthClock::Gpio17Out };
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  pins[4].line = kEthLineRmii;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::MissingEthernet), static_cast<int>(validate(g_spec)));
  pins[4].line = kEthLineMdc;
  g_netifs[0].phy = EthPhy::None;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::MissingEthernet), static_cast<int>(validate(g_spec)));
  g_netifs[0].phy = EthPhy::Lan8720;
  g_netifs[0].clock = EthClock::None;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::MissingEthernet), static_cast<int>(validate(g_spec)));
  g_netifs[0] = NetIf{ NetKind::WifiNative };
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::MissingEthernet), static_cast<int>(validate(g_spec)));
}

// Rule 3: a W5500 interface without the eth_spi feature has no driver in the build, so a spec with one is refused
// whether or not the feature `ethernet` is on (it never reaches the RMII driver at run time).
void test_rule3_w5500_refused()
{
  g_netifs[0] = NetIf{ NetKind::EthSpiW5500 };
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::EthernetNoDriver), static_cast<int>(validate(g_spec)));
  // With the feature on, rule 3 first finds no complete (RMII) Ethernet interface.
  g_spec.features.ethernet = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::MissingEthernet), static_cast<int>(validate(g_spec)));
}

// Rule 3 (Z-790): a W5500 with eth_spi, its SPI clock and the four SPI lines passes (INT and RST optional); a missing
// CS, an SPI clock of 0 or eth_spi without ethernet fail; an RMII interface with eth_spi has no driver.
void test_rule3_w5500_with_eth_spi()
{
  BoardPin pins[] = {
    { 1, Role::None, kCapDin, false, "", "" },
    { 41, Role::Eth, kCapNone, false, "", "", kEthLineSpiCs },
    { 42, Role::Eth, kCapNone, false, "", "", kEthLineSpiSclk },
    { 43, Role::Eth, kCapNone, false, "", "", kEthLineSpiMosi },
    { 44, Role::Eth, kCapNone, false, "", "", kEthLineSpiMiso },
  };
  g_spec.pins = pins;
  g_spec.pin_count = 5;
  g_spec.features.ethernet = true;
  g_spec.features.eth_spi = true;
  g_netifs[0] = NetIf{ NetKind::EthSpiW5500, EthPhy::None, 0, -1, EthClock::None, 20 };
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.features.eth_spi = false;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::EthernetNoDriver), static_cast<int>(validate(g_spec)));
  g_spec.features.eth_spi = true;
  g_spec.features.ethernet = false;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::MissingEthernet), static_cast<int>(validate(g_spec)));
  g_spec.features.ethernet = true;
  g_netifs[0].spi_mhz = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::MissingEthernet), static_cast<int>(validate(g_spec)));
  g_netifs[0].spi_mhz = 20;
  pins[1].line = kEthLineInt;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::MissingEthernet), static_cast<int>(validate(g_spec)));
  pins[1].line = kEthLineSpiCs;
  for (const uint8_t line : { kEthLineSpiSclk, kEthLineSpiMosi, kEthLineSpiMiso })
  {
    const uint8_t at = line == kEthLineSpiSclk ? 2 : (line == kEthLineSpiMosi ? 3 : 4);
    pins[at].line = kEthLineRst;
    TEST_ASSERT_EQUAL(static_cast<int>(SpecError::MissingEthernet), static_cast<int>(validate(g_spec)));
    pins[at].line = line;
  }
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  BoardPin rmii[] = {
    { 17, Role::Eth, kCapNone, false, "", "", kEthLineClk },
    { 18, Role::Eth, kCapNone, false, "", "", kEthLineMdio },
    { 19, Role::Eth, kCapNone, false, "", "", kEthLineRmii },
    { 23, Role::Eth, kCapNone, false, "", "", kEthLineMdc },
  };
  g_spec.pins = rmii;
  g_spec.pin_count = 4;
  g_netifs[0] = NetIf{ NetKind::EthRmii, EthPhy::Lan8720, 0, -1, EthClock::Gpio17Out };
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::EthernetNoDriver), static_cast<int>(validate(g_spec)));
  g_spec.features.eth_spi = false;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
}

// Status entry of the board RTC chip: id and Polish title per chip, empty without one.
void test_rtc_chip_names()
{
  TEST_ASSERT_EQUAL_STRING("pcf85063", rtc_chip_id(RtcChip::Pcf85063));
  TEST_ASSERT_EQUAL_STRING("Zegar RTC PCF85063", rtc_chip_title(RtcChip::Pcf85063));
  TEST_ASSERT_EQUAL_STRING("ds3231", rtc_chip_id(RtcChip::Ds3231));
  TEST_ASSERT_EQUAL_STRING("Zegar RTC DS3231", rtc_chip_title(RtcChip::Ds3231));
  TEST_ASSERT_EQUAL_STRING("", rtc_chip_id(RtcChip::None));
  TEST_ASSERT_EQUAL_STRING("", rtc_chip_title(RtcChip::None));
}

// Rule 22: a fixed binding to "esp32/gpio<n>" needs a channel among the first esp32_channels channel pins: GPIO2 (the
// second channel pin) passes with 2 channels and fails with 1; a pin with a role, an unknown pin and a malformed
// target (no number, a letter, a number above 255, no "gpio") fail; another plugin's target is not checked.
void test_rule22_fixed_esp32_channel()
{
  FixedBinding bind[] = { { "din0", "esp32/gpio2" } };
  const FixedModule mods[] = { { "IO_MODULE_DIN_8", "IO_MODULE_DIN_8", bind, 1 } };
  g_spec.module_set = ModuleSet{ mods, 1, false, false };
  g_spec.limits.esp32_channels = 2;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.esp32_channels = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FixedEsp32Channel), static_cast<int>(validate(g_spec)));
  g_spec.limits.esp32_channels = 8;
  for (const char *bad : { "esp32/gpio3", "esp32/gpio9", "esp32/gpio", "esp32/gpio1x", "esp32/gpio999", "esp32/x1",
                           "esp32/gpio256" })
  {
    bind[0].target = bad;
    TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FixedEsp32Channel), static_cast<int>(validate(g_spec)));
  }
  bind[0].target = "din/di1";
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
}

// The KC868-A2v3 spec (Z-788..Z-794): valid; features (no display, no Wi-Fi; Lua, PSRAM, RTC DS3231 without a load,
// Ethernet on the W5500); eth_spi off on every other board; bus maximum; the board lines; the first analog pin; the
// network offer (Ethernet and the service AP only); the fixed open module set with its four locked bindings; the
// variant and the three default buses.
void test_kc868_a2v3_spec()
{
  namespace a2 = board_spec::kc868_a2v3;
  const BoardSpec &spec = a2::kSpec;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(spec)));
  TEST_ASSERT_EQUAL(static_cast<int>(StackError::Ok), static_cast<int>(validate_stacks(a2::kStacks, spec)));
  TEST_ASSERT_FALSE(spec.features.display);
  TEST_ASSERT_FALSE(spec.features.wifi);
  TEST_ASSERT_TRUE(spec.features.lua && spec.features.psram && spec.features.rtc && spec.features.ethernet);
  TEST_ASSERT_TRUE(spec.features.eth_spi);
  for (const BoardSpec *b : { &board_spec::waveshare_s3_lcd43::kSpec, &board_spec::esp32s3_devkit::kSpec,
                              &board_spec::waveshare_s3_rs485can::kSpec, &board_spec::kc868_a8::kSpec })
  {
    TEST_ASSERT_FALSE(b->features.eth_spi);
  }
  TEST_ASSERT_EQUAL(static_cast<int>(RtcChip::Ds3231), static_cast<int>(spec.rtc_chip));
  TEST_ASSERT_EQUAL(static_cast<int>(RtcLoad::None), static_cast<int>(spec.rtc_load));
  TEST_ASSERT_EQUAL_UINT8(2, spec.bus_max.uart);
  TEST_ASSERT_EQUAL_UINT8(4, spec.bus_max.onewire);
  TEST_ASSERT_EQUAL_UINT8(1, spec.bus_max.i2c_own);
  TEST_ASSERT_EQUAL_UINT8(48, pin_of(spec, Role::I2cSda));
  TEST_ASSERT_EQUAL_UINT8(47, pin_of(spec, Role::I2cScl));
  TEST_ASSERT_EQUAL_UINT8(7, pin_of(spec, Role::Rs485Tx));
  TEST_ASSERT_EQUAL_UINT8(15, pin_of(spec, Role::Rs485Rx));
  TEST_ASSERT_EQUAL_UINT8(0xFF, pin_of(spec, Role::Rs485De));
  TEST_ASSERT_EQUAL_UINT8(41, pin_of(spec, Role::Eth, kEthLineSpiCs));
  TEST_ASSERT_EQUAL_UINT8(42, pin_of(spec, Role::Eth, kEthLineSpiSclk));
  TEST_ASSERT_EQUAL_UINT8(43, pin_of(spec, Role::Eth, kEthLineSpiMosi));
  TEST_ASSERT_EQUAL_UINT8(44, pin_of(spec, Role::Eth, kEthLineSpiMiso));
  TEST_ASSERT_EQUAL_UINT8(2, pin_of(spec, Role::Eth, kEthLineInt));
  TEST_ASSERT_EQUAL_UINT8(1, pin_of(spec, Role::Eth, kEthLineRst));
  TEST_ASSERT_EQUAL_UINT8(0xFF, pin_of(spec, Role::Uart0Tx));
  TEST_ASSERT_EQUAL_UINT8(0xFF, pin_of(spec, Role::Uart0Rx));
  TEST_ASSERT_EQUAL_UINT8(4, free_pin_with_cap(spec, kCapAin));
  // One ESP32 channel per free pin: the relays at the end of the table are channels 10 and 11 of 12.
  TEST_ASSERT_EQUAL_UINT8(12, spec.limits.esp32_channels);
  TEST_ASSERT_EQUAL_UINT8(11, board_model::detail::esp32_channel_index(spec, 40));
  TEST_ASSERT_EQUAL_UINT8(10, board_model::detail::esp32_channel_index(spec, 39));
  const NetOffer offer = net_offer(spec);
  TEST_ASSERT_TRUE(offer.eth);
  TEST_ASSERT_FALSE(offer.wifi);
  TEST_ASSERT_TRUE(offer.ap_service);
  TEST_ASSERT_FALSE(offer.ap_fallback);
  TEST_ASSERT_FALSE(offer.ap_off);
  const ModuleSet &set = spec.module_set;
  TEST_ASSERT_EQUAL_UINT8(1, set.count);
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", set.modules[0].type);
  TEST_ASSERT_TRUE(set.open);
  TEST_ASSERT_TRUE(set.locked);
  TEST_ASSERT_TRUE(set.factory_inputs);
  const char *const kPorts[] = { "dout0", "dout1", "din0", "din1" };
  const char *const kTargets[] = { "esp32/gpio40", "esp32/gpio39", "esp32/gpio16", "esp32/gpio17" };
  TEST_ASSERT_EQUAL_UINT8(4, set.modules[0].binding_count);
  for (uint8_t i = 0; i < 4; ++i)
  {
    TEST_ASSERT_EQUAL_STRING(kPorts[i], set.modules[0].bindings[i].port);
    TEST_ASSERT_EQUAL_STRING(kTargets[i], set.modules[0].bindings[i].target);
    TEST_ASSERT_TRUE(set.modules[0].bindings[i].locked);
  }
  TEST_ASSERT_EQUAL(static_cast<int>(PsramType::Octal), static_cast<int>(a2::kVariants[0].psram));
  TEST_ASSERT_EQUAL_UINT32(8u << 20, a2::kVariants[0].psram_bytes);
  TEST_ASSERT_EQUAL_UINT8(3, spec.default_bus_count);
  TEST_ASSERT_EQUAL(static_cast<int>(BusKind::Uart), static_cast<int>(spec.default_buses[0].kind));
  TEST_ASSERT_EQUAL_UINT8(kDefaultBusBoardUart, spec.default_buses[0].unit);
  TEST_ASSERT_EQUAL_STRING("ow1", spec.default_buses[1].id);
  TEST_ASSERT_EQUAL_UINT8(18, spec.default_buses[1].pin_a);
  TEST_ASSERT_EQUAL_STRING("ow2", spec.default_buses[2].id);
  TEST_ASSERT_EQUAL_UINT8(8, spec.default_buses[2].pin_a);
  for (uint8_t i = 0; i < spec.default_bus_count; ++i)
  {
    TEST_ASSERT_FALSE(spec.default_buses[i].enabled);
  }
}

// in_order_bindings: port i takes input i; the table is as long as the shorter list (more ports than inputs: the
// last port has no binding; more inputs than ports: the last inputs stay free).
void test_in_order_bindings()
{
  static constexpr const char *kPorts[] = { "din0", "din1" };
  static constexpr const char *kThree[] = { "a/x", "a/y", "a/z" };
  static constexpr const char *kOne[] = { "a/x" };
  constexpr auto three = in_order_bindings(kPorts, kThree);
  static_assert(three.size() == 2);
  TEST_ASSERT_EQUAL_STRING("din0", three[0].port);
  TEST_ASSERT_EQUAL_STRING("a/x", three[0].target);
  TEST_ASSERT_EQUAL_STRING("din1", three[1].port);
  TEST_ASSERT_EQUAL_STRING("a/y", three[1].target);
  constexpr auto one = in_order_bindings(kPorts, kOne);
  static_assert(one.size() == 1);
  TEST_ASSERT_EQUAL_STRING("din0", one[0].port);
  TEST_ASSERT_EQUAL_STRING("a/x", one[0].target);
}

// has_locked_binding: false for an empty set and for bindings without `locked`, true when any binding of any module
// has it (also not the first one), and every binding of a locked set (Z-936); of the board specs the KC868-A2v3 and
// the KC868-A8 (both locked sets) have locked bindings.
void test_has_locked_binding()
{
  static constexpr FixedBinding kFree[] = { { "din0", "esp32/gpio1" }, { "din1", "esp32/gpio2" } };
  static constexpr FixedBinding kOneLocked[] = { { "din0", "esp32/gpio1" }, { "dout0", "esp32/gpio3", true } };
  static constexpr FixedModule kFreeOnly[] = { { "IO_MODULE_DIN_8", "IO_MODULE_DIN_8", kFree, 2 } };
  static constexpr FixedModule kSecondLocked[] = { { "IO_MODULE_DIN_8", "IO_MODULE_DIN_8", kFree, 2 },
                                                   { "IO_MODULE_DIN_8", "IO_MODULE_DIN_8", kOneLocked, 2 } };
  static_assert(!has_locked_binding(ModuleSet{ nullptr, 0, false, false }));
  static_assert(!has_locked_binding(ModuleSet{ kFreeOnly, 1, false, true }));
  // A locked set locks every binding (Z-936).
  static_assert(has_locked_binding(ModuleSet{ kFreeOnly, 1, true, true }));
  static_assert(has_locked_binding(ModuleSet{ kSecondLocked, 2, false, false }));
  // A module set whose count leaves the locked module out does not see it.
  static_assert(!has_locked_binding(ModuleSet{ kSecondLocked, 1, false, false }));
  static_assert(has_locked_binding(board_spec::kc868_a2v3::kSpec.module_set));
  static_assert(has_locked_binding(board_spec::kc868_a8::kSpec.module_set));
  static_assert(!has_locked_binding(board_spec::esp32s3_devkit::kSpec.module_set));
  static_assert(!has_locked_binding(board_spec::waveshare_s3_lcd43::kSpec.module_set));
  static_assert(!has_locked_binding(board_spec::waveshare_s3_rs485can::kSpec.module_set));
  TEST_ASSERT_TRUE(has_locked_binding(ModuleSet{ kSecondLocked, 2, false, false }));
  TEST_ASSERT_FALSE(has_locked_binding(ModuleSet{ kFreeOnly, 1, false, true }));
  TEST_ASSERT_TRUE(has_locked_binding(ModuleSet{ kFreeOnly, 1, true, true }));
}

// KC868-A8: validate() and validate_stacks() accept the spec; one variant n4 (4 MB, no PSRAM, no OTA); a LITE board:
// no Lua, no PSRAM, no display, touch, SmartPanel or assets; Ethernet without Wi-Fi; Lua heap and coroutines 0, the
// static engine 512 B line buffer and 256 actions.
void test_kc868_spec_valid()
{
  using namespace board_spec::kc868_a8;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(kSpec)));
  TEST_ASSERT_TRUE(validate_stacks(kStacks, kSpec) == StackError::Ok);
  TEST_ASSERT_EQUAL_STRING("kc868-a8", kSpec.id);
  TEST_ASSERT_EQUAL(static_cast<int>(Chip::Esp32), static_cast<int>(kSpec.chip));
  TEST_ASSERT_EQUAL_UINT8(1, kSpec.variant_count);
  TEST_ASSERT_EQUAL_STRING("n4", kVariant_n4.id);
  TEST_ASSERT_EQUAL_UINT32(4u << 20, kVariant_n4.flash_bytes);
  TEST_ASSERT_EQUAL(static_cast<int>(PsramType::None), static_cast<int>(kVariant_n4.psram));
  // 0.5.10: two OTA slots of 0x1E0000 and a 128 KB LittleFS (partitions/4mb_ota.csv, operator 2026-10-20).
  TEST_ASSERT_TRUE(kVariant_n4.ota);
  TEST_ASSERT_EQUAL_UINT32(0x1E0000u, kVariant_n4.app_slot_bytes);
  TEST_ASSERT_EQUAL_UINT32(128u * 1024u, kVariant_n4.fs_bytes);
  const Features &f = kSpec.features;
  TEST_ASSERT_FALSE(f.lua || f.psram || f.display || f.touch || f.smartpanel || f.assets);
  TEST_ASSERT_TRUE(f.ethernet);
  TEST_ASSERT_FALSE(f.wifi);
  TEST_ASSERT_EQUAL_UINT32(0, kSpec.limits.lua_heap_bytes);
  TEST_ASSERT_EQUAL_UINT16(0, kSpec.limits.coroutines);
  TEST_ASSERT_EQUAL_UINT16(512, kSpec.limits.script_line_bytes);
  TEST_ASSERT_EQUAL_UINT16(64, kSpec.limits.static_anomalies);
  TEST_ASSERT_EQUAL_UINT8(8, kSpec.limits.static_waits);
  TEST_ASSERT_EQUAL_UINT16(700, kSpec.limits.static_text_max);
  TEST_ASSERT_FALSE(kDisplay.present);
}

// KC868-A8 network facts: the LAN8720 on RMII (PHY address 0, no power pin, clock out on GPIO17), MDC 23, MDIO 18,
// clock 17, the RMII lines on 19, 21, 22, 25, 26, 27; the uplink "eth" with AP mode "service", no Wi-Fi.
void test_kc868_ethernet_facts()
{
  using namespace board_spec::kc868_a8;
  TEST_ASSERT_EQUAL(static_cast<int>(NetKind::EthRmii), static_cast<int>(kNetifs[0].kind));
  TEST_ASSERT_EQUAL(static_cast<int>(EthPhy::Lan8720), static_cast<int>(kNetifs[0].phy));
  TEST_ASSERT_EQUAL_UINT8(0, kNetifs[0].phy_addr);
  TEST_ASSERT_EQUAL_INT8(-1, kNetifs[0].power_gpio);
  TEST_ASSERT_EQUAL(static_cast<int>(EthClock::Gpio17Out), static_cast<int>(kNetifs[0].clock));
  TEST_ASSERT_EQUAL_UINT8(23, pin_of(kSpec, Role::Eth, kEthLineMdc));
  TEST_ASSERT_EQUAL_UINT8(18, pin_of(kSpec, Role::Eth, kEthLineMdio));
  TEST_ASSERT_EQUAL_UINT8(17, pin_of(kSpec, Role::Eth, kEthLineClk));
  TEST_ASSERT_EQUAL_UINT8(6, pin_count_of(kSpec, Role::Eth, kEthLineRmii));
  for (const uint8_t gpio : { 19, 21, 22, 25, 26, 27 })
  {
    const BoardPin *p = board_model::detail::find_spec_pin(kSpec, gpio);
    TEST_ASSERT_NOT_NULL(p);
    TEST_ASSERT_TRUE(p->role == Role::Eth && p->line == kEthLineRmii);
  }
  const NetOffer o = net_offer(kSpec);
  TEST_ASSERT_TRUE(o.eth);
  TEST_ASSERT_FALSE(o.wifi);
  TEST_ASSERT_TRUE(o.ap_service);
  TEST_ASSERT_FALSE(o.ap_fallback);
}

// KC868-A8 module families and fixed set (operator 2026-10-18, Z-702): IO_MODULE_DIN_8, DIGITAL_INPUT_MINI_FM and
// ONE_WIRE compiled, ANALOG_DIN and SMART_PANEL_FM_4 not; exactly IO_MODULE_DIN_8 then DIGITAL_INPUT_MINI_FM, locked;
// the MDI is the ONE_WIRE hub (a catalogue hub type) of up to 20 ONEW_SENSOR, 20 sensors in all, 2 modules.
void test_kc868_fixed_set_with_one_wire_hub()
{
  using namespace board_spec::kc868_a8;
  const ModuleTypes &t = kSpec.module_types;
  TEST_ASSERT_TRUE(t.io_din8 && t.din_mini && t.one_wire);
  TEST_ASSERT_FALSE(t.analog_din || t.smartpanel);
  TEST_ASSERT_TRUE(module_type_compiled(t, "ONE_WIRE"));
  const ModuleSet &set = kSpec.module_set;
  TEST_ASSERT_EQUAL_UINT8(2, set.count);
  TEST_ASSERT_TRUE(set.locked);
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", set.modules[0].type);
  TEST_ASSERT_EQUAL_STRING("DIGITAL_INPUT_MINI_FM", set.modules[1].type);
  grenton::devices::TypeView hub;
  TEST_ASSERT_TRUE(grenton::devices::find_type(set.modules[1].type, hub));
  TEST_ASSERT_TRUE(hub.hub);
  grenton::devices::TypeView io;
  TEST_ASSERT_TRUE(grenton::devices::find_type(set.modules[0].type, io));
  TEST_ASSERT_FALSE(io.hub);
  TEST_ASSERT_EQUAL_UINT8(2, kSpec.limits.tfbus_modules);
  TEST_ASSERT_EQUAL_UINT8(20, kSpec.limits.sensors);
  TEST_ASSERT_EQUAL_UINT8(20, kSpec.limits.sensors_per_hub);
}

// KC868-A8 IO_MODULE_DIN_8 bindings: dout0-dout7 on the relays rel/k1-k8, din0-din7 on the inputs din/di1-di8.
void test_kc868_io8_bindings()
{
  const FixedModule &io = board_spec::kc868_a8::kFixedModules[0];
  TEST_ASSERT_EQUAL_UINT8(16, io.binding_count);
  char port[8];
  char target[12];
  for (uint8_t i = 0; i < 8; ++i)
  {
    std::snprintf(port, sizeof port, "dout%u", static_cast<unsigned>(i));
    std::snprintf(target, sizeof target, "rel/k%u", static_cast<unsigned>(i + 1));
    TEST_ASSERT_EQUAL_STRING(port, io.bindings[i].port);
    TEST_ASSERT_EQUAL_STRING(target, io.bindings[i].target);
    std::snprintf(port, sizeof port, "din%u", static_cast<unsigned>(i));
    std::snprintf(target, sizeof target, "din/di%u", static_cast<unsigned>(i + 1));
    TEST_ASSERT_EQUAL_STRING(port, io.bindings[8 + i].port);
    TEST_ASSERT_EQUAL_STRING(target, io.bindings[8 + i].target);
  }
}

// KC868-A8 MDI inputs (operator 2026-10-18, Z-703): the input ports of DIGITAL_INPUT_MINI_FM in catalogue order take
// the spec's free inputs in order (din0 esp32/gpio13, din1 esp32/gpio32); every free input is an "esp32/gpio<n>"
// channel of a free pin with a digital-input capability, not the 1-Wire bus pin GPIO14.
void test_kc868_mini_inputs_in_order()
{
  using namespace board_spec::kc868_a8;
  const FixedModule &mini = kFixedModules[1];
  TEST_ASSERT_EQUAL_UINT8(2, mini.binding_count);
  for (uint8_t i = 0; i < mini.binding_count; ++i)
  {
    grenton::devices::PortView port;
    TEST_ASSERT_TRUE(grenton::devices::port_at("DIGITAL_INPUT_MINI_FM", i, port));
    TEST_ASSERT_TRUE(port.kind == grenton::devices::PortKind::In);
    TEST_ASSERT_EQUAL_STRING(port.id, mini.bindings[i].port);
    TEST_ASSERT_EQUAL_STRING(kFreeInputs[i], mini.bindings[i].target);
  }
  TEST_ASSERT_EQUAL_STRING("din0", mini.bindings[0].port);
  TEST_ASSERT_EQUAL_STRING("esp32/gpio13", mini.bindings[0].target);
  TEST_ASSERT_EQUAL_STRING("din1", mini.bindings[1].port);
  TEST_ASSERT_EQUAL_STRING("esp32/gpio32", mini.bindings[1].target);
  for (const char *input : kFreeInputs)
  {
    unsigned gpio = 0;
    TEST_ASSERT_EQUAL_INT(1, std::sscanf(input, "esp32/gpio%u", &gpio));
    const BoardPin *p = board_model::detail::find_spec_pin(kSpec, static_cast<uint8_t>(gpio));
    TEST_ASSERT_NOT_NULL_MESSAGE(p, input);
    TEST_ASSERT_TRUE_MESSAGE(p->role == Role::None && (p->caps & kCapDin) != 0, input);
    TEST_ASSERT_NOT_EQUAL(kSpec.default_buses[0].pin_a, p->gpio);
  }
}

// KC868-A8: the analog input is offered only on GPIO34/35 (A1/A2, 5000 mV full scale); a 1-Wire or I2C bus on a
// no-pull-up pin (GPIO34) is refused.
void test_kc868_analog_and_no_pull_pins()
{
  const BoardSpec &kc = board_spec::kc868_a8::kSpec;
  for (uint8_t i = 0; i < kc.pin_count; ++i)
  {
    const BoardPin &p = kc.pins[i];
    const bool adc = p.gpio == 34 || p.gpio == 35;
    TEST_ASSERT_EQUAL_MESSAGE(adc, (p.caps & kCapAin) != 0, "ADC capability outside GPIO34/35 or missing there");
    TEST_ASSERT_EQUAL_UINT16(adc ? 5000 : 0, p.ain_full_scale_mv);
  }
  TEST_ASSERT_EQUAL_UINT8(2, free_pin_count_with_cap(kc, kCapAin));
  const DefaultBus ow{ BusKind::OneWire, "x", false, 34, 0xFF, 0xFF, 0 };
  const DefaultBus i2c{ BusKind::I2c, "x", false, 34, 35, 0xFF, 0 };
  TEST_ASSERT_FALSE(board_model::detail::default_bus_pins(kc, ow));
  TEST_ASSERT_FALSE(board_model::detail::default_bus_pins(kc, i2c));
}

// KC868-A8: the only default bus, 1-Wire on GPIO14 (enabled), sits on a free pin; one 1-Wire bus at most (no bus on
// GPIO13, operator 2026-10-17, Z-568); no RS485 bus (no transceiver, operator 2026-10-16) and no UART or own I2C bus.
void test_kc868_default_buses_free()
{
  const BoardSpec &kc = board_spec::kc868_a8::kSpec;
  TEST_ASSERT_EQUAL_UINT8(1, kc.default_bus_count);
  TEST_ASSERT_EQUAL_UINT8(0, kc.bus_max.uart);
  TEST_ASSERT_EQUAL_UINT8(1, kc.bus_max.onewire);
  TEST_ASSERT_EQUAL_UINT8(0, kc.bus_max.i2c_own);
  TEST_ASSERT_TRUE(board_model::detail::default_bus_pins(kc, kc.default_buses[0]));
  TEST_ASSERT_TRUE(kc.default_buses[0].enabled);
  TEST_ASSERT_EQUAL_UINT8(14, kc.default_buses[0].pin_a);
}

// KC868-A8 plugin tables and memory limits (operator 2026-10-16): 6 ESP32 pin channels, the two board PCF8574, 32
// sampler samples, no Modbus, no RS485, no analog values; 80 object slots (Z-719: the 64 objects of the full fixed
// set plus 16 for remote CLUs and virtual objects), the 24 KB script reserve above the 12 KB low-memory threshold,
// one req: answer, 8 log entries; TFTP 128 KB per file and 256 KB in all.
void test_kc868_tables_and_limits()
{
  const BoardSpec &kc = board_spec::kc868_a8::kSpec;
  TEST_ASSERT_EQUAL_UINT8(6, kc.limits.esp32_channels);
  TEST_ASSERT_EQUAL_UINT8(kc.device_count, kc.limits.pcf_instances);
  TEST_ASSERT_EQUAL_UINT8(10, kc.limits.pin_sample_ms);
  TEST_ASSERT_EQUAL_UINT8(0, kc.limits.modbus_channels);
  TEST_ASSERT_FALSE(kc.features.rs485 || kc.features.modbus || kc.features.adc_value);
  TEST_ASSERT_EQUAL_UINT16(80, kc.limits.object_slots);
  TEST_ASSERT_EQUAL_UINT32(24u * 1024u, kc.limits.script_reserve_internal);
  TEST_ASSERT_EQUAL_UINT32(12u * 1024u, kc.limits.heap_min_free_internal);
  TEST_ASSERT_EQUAL_UINT8(1, kc.limits.req_answer_slots);
  TEST_ASSERT_EQUAL_UINT16(8, kc.limits.log_slots);
  // File store for the 128 KB partition (A-60, operator 2026-10-20): 24 KB per file, 36 KB in total.
  TEST_ASSERT_EQUAL_UINT32(24u * 1024u, board_spec::kc868_a8::kVariant_n4.tftp_file_bytes);
  TEST_ASSERT_EQUAL_UINT32(36u * 1024u, board_spec::kc868_a8::kVariant_n4.tftp_store_bytes);
}

// KC868-A8 stack table (no PSRAM): internal stacks 20/6/4/3/6/6 KB (no dinsamp since 0.5.6), the esp-mqtt task 4 KB
// (Z-742, no TLS), no PSRAM stack, no Lua reserve; the table validates.
void test_kc868_stack_table()
{
  const StackPlan &kc = board_spec::kc868_a8::kStacks;
  TEST_ASSERT_FALSE(has_psram(board_spec::kc868_a8::kVariant_n4));
  TEST_ASSERT_EQUAL_UINT32(20u * 1024u, kc.grenton);
  TEST_ASSERT_EQUAL_UINT32(6u * 1024u, kc.httpd);
  TEST_ASSERT_EQUAL_UINT32(4u * 1024u, kc.loop_task);
  TEST_ASSERT_EQUAL_UINT32(3u * 1024u, kc.logcon);
  TEST_ASSERT_EQUAL_UINT32(6u * 1024u, kc.cluplug);
  TEST_ASSERT_EQUAL_UINT32(6u * 1024u, kc.cluio);
  TEST_ASSERT_EQUAL_UINT32(4u * 1024u, kc.mqtt_client);
  TEST_ASSERT_TRUE(validate_stacks(kc, board_spec::kc868_a8::kSpec) == StackError::Ok);
  TEST_ASSERT_FALSE(kc.psram);
  TEST_ASSERT_FALSE(kc.httpd_psram);
  TEST_ASSERT_EQUAL_UINT32(0, kc.lua_c_stack_reserve);
}

// Memory placement: with the psram feature PSRAM first, malloc to PSRAM, the table's stacks in PSRAM (httpd internal,
// as the table says) and no boot step log; without it internal RAM only, no PSRAM stack even when a table asked for
// one, and the boot steps logged.  The three board specs give these placements.
void test_placement()
{
  namespace ws_spec = board_spec::waveshare_s3_lcd43;
  const Placement ws = placement(ws_spec::kSpec.features, ws_spec::kStacks);
  const Placement dk = placement(board_spec::esp32s3_devkit::kSpec.features, board_spec::esp32s3_devkit::kStacks);
  namespace rc_spec = board_spec::waveshare_s3_rs485can;
  const Placement rc = placement(rc_spec::kSpec.features, rc_spec::kStacks);
  for (const Placement *p : { &ws, &dk, &rc })
  {
    TEST_ASSERT_TRUE(p->psram_first);
    TEST_ASSERT_TRUE(p->malloc_extmem);
    TEST_ASSERT_TRUE(p->psram_stacks);
    TEST_ASSERT_FALSE(p->httpd_psram);
    TEST_ASSERT_FALSE(p->log_boot_steps);
  }
  const Placement kc = placement(board_spec::kc868_a8::kSpec.features, board_spec::kc868_a8::kStacks);
  TEST_ASSERT_FALSE(kc.psram_first);
  TEST_ASSERT_FALSE(kc.malloc_extmem);
  TEST_ASSERT_FALSE(kc.psram_stacks);
  TEST_ASSERT_FALSE(kc.httpd_psram);
  TEST_ASSERT_TRUE(kc.log_boot_steps);
  Features f = board_spec::kc868_a8::kSpec.features;
  StackPlan s = board_spec::kc868_a8::kStacks;
  s.psram = true;
  s.httpd_psram = true;
  const Placement off = placement(f, s);
  TEST_ASSERT_FALSE(off.psram_stacks);
  TEST_ASSERT_FALSE(off.httpd_psram);
  f.psram = true;
  const Placement on = placement(f, s);
  TEST_ASSERT_TRUE(on.psram_stacks);
  TEST_ASSERT_TRUE(on.httpd_psram);
  TEST_ASSERT_FALSE(on.log_boot_steps);
}

// validate_stacks() rules 2-3 on a static-engine board: the Lua reserve must be 0 (1 B is refused, also a reserve
// that would pass on a Lua board); on a Lua board 0 is refused by rule 2.
void test_stack_rule_reserve_static_engine()
{
  const BoardSpec &kc = board_spec::kc868_a8::kSpec;
  StackPlan p = board_spec::kc868_a8::kStacks;
  TEST_ASSERT_TRUE(validate_stacks(p, kc) == StackError::Ok);
  p.lua_c_stack_reserve = 1u;
  TEST_ASSERT_TRUE(validate_stacks(p, kc) == StackError::ReserveNotBelowStack);
  p.lua_c_stack_reserve = kLuaRequireGapBytes + 1u;
  TEST_ASSERT_TRUE(validate_stacks(p, kc) == StackError::ReserveNotBelowStack);
  StackPlan lua = board_spec::waveshare_s3_lcd43::kStacks;
  lua.lua_c_stack_reserve = 0;
  TEST_ASSERT_TRUE(validate_stacks(lua, board_spec::waveshare_s3_lcd43::kSpec) == StackError::ReserveNotAboveGap);
}

// resolve() joins the board and the class; class_index() finds a class by firmware, class_count when absent.
void test_resolve_and_class_index()
{
  BoardDef def = base_def();
  g_classes[1] = tfbus_class();
  def.class_count = 2;
  const BoardSpec r = resolve(def, g_classes[1]);
  TEST_ASSERT_EQUAL_STRING("test", r.id);
  TEST_ASSERT_TRUE(r.firmware == Firmware::Tfbus);
  TEST_ASSERT_TRUE(r.features.tfbus_slave);
  TEST_ASSERT_EQUAL_UINT8(0, class_index(def, Firmware::Full));
  TEST_ASSERT_EQUAL_UINT8(1, class_index(def, Firmware::Tfbus));
  TEST_ASSERT_EQUAL_UINT8(2, class_index(def, Firmware::Lite));
}

// build_class(): without the experimental switch RS485 and Modbus are off, the rest of the class (limits too)
// unchanged; with it the class is returned as it is (op. 2026-11-27, Z-991).
void test_build_class_experimental_switch()
{
  const BoardDef &def = board_spec::waveshare_s3_lcd43::kBoard;
  const ClassSpec &full = def.classes[class_index(def, Firmware::Full)];
  TEST_ASSERT_TRUE(full.features.rs485 && full.features.modbus);
  TEST_ASSERT_TRUE(full.limits.buffers.modbus_file_bytes > 0);
  const ClassSpec pub = build_class(full, false);
  TEST_ASSERT_FALSE(pub.features.rs485);
  TEST_ASSERT_FALSE(pub.features.modbus);
  TEST_ASSERT_EQUAL_UINT16(full.limits.buffers.modbus_file_bytes, pub.limits.buffers.modbus_file_bytes);
  TEST_ASSERT_TRUE(pub.features.clu == full.features.clu && pub.features.lua == full.features.lua);
  TEST_ASSERT_EQUAL_UINT16(full.limits.buffers.mqtt_file_bytes, pub.limits.buffers.mqtt_file_bytes);
  const ClassSpec exp = build_class(full, true);
  TEST_ASSERT_TRUE(exp.features.rs485 && exp.features.modbus);
}

// Rule 23: one class per variant firmware: the base board passes; a variant of a class the board lacks, two classes
// of one firmware and a class no variant names are refused.
void test_rule23_variant_class()
{
  BoardDef def = base_def();
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate_board(def)));
  g_class_variants[0].firmware = Firmware::Lite;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::VariantClass), static_cast<int>(validate_board(def)));
  def = base_def();
  g_classes[1] = g_classes[0];
  def.class_count = 2;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::VariantClass), static_cast<int>(validate_board(def)));
  def = base_def();
  g_classes[1] = tfbus_class();
  def.class_count = 2;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::VariantClass), static_cast<int>(validate_board(def)));
}

// Rule 24 (operator 2026-10-23): a Full class on a board with a variant without PSRAM is refused; a board without a
// Full class passes the rule.
void test_rule24_full_without_psram()
{
  BoardDef def = base_def();
  g_class_variants[0].psram = PsramType::None;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FullWithoutPsram), static_cast<int>(validate_board(def)));
  TEST_ASSERT_FALSE(board_model::detail::full_has_psram(def));
  def = base_def();
  g_class_variants[0].psram = PsramType::None;
  g_class_variants[0].firmware = Firmware::Tfbus;
  g_classes[0] = tfbus_class();
  TEST_ASSERT_TRUE(board_model::detail::full_has_psram(def));
}

// Rule 25: the class features of every class kind, each condition broken alone.
void test_rule25_class_features()
{
  ClassSpec c = static_cast<const ClassSpec &>(g_spec);
  TEST_ASSERT_TRUE(board_model::detail::class_features_ok(c));
  c.features.lua = false;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c = static_cast<const ClassSpec &>(g_spec);
  c.features.clu = false;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c = static_cast<const ClassSpec &>(g_spec);
  c.features.tfbus_slave = true;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c = static_cast<const ClassSpec &>(g_spec);
  c.firmware = Firmware::Lite;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c.features.lua = false;
  TEST_ASSERT_TRUE(board_model::detail::class_features_ok(c));
  c.features.ws_push = true;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c.features.ws_push = false;
  c.features.clu = false;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c.features.clu = true;
  c.features.tfbus_slave = true;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  TEST_ASSERT_TRUE(board_model::detail::class_features_ok(tfbus_class()));
  c = tfbus_class();
  c.features.lua = true;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c = tfbus_class();
  c.features.clu = true;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c = tfbus_class();
  c.features.tfbus_slave = false;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c = tfbus_class();
  c.features.ethernet = true;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c = tfbus_class();
  c.features.wifi = false;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c.firmware = static_cast<Firmware>(4);
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  BoardDef def = base_def();
  g_classes[0].features.clu = false;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ClassFeatures), static_cast<int>(validate_board(def)));
}

// A GateAlarm class over the test spec: lua, clu, gate_alarm; no TF-Bus module, RS-485, Modbus, 1-Wire, expander,
// analog input, SmartPanel, display or MQTT; no module family and no fixed module.
ClassSpec gate_alarm_class()
{
  ClassSpec c = static_cast<const ClassSpec &>(g_spec);
  c.firmware = Firmware::GateAlarm;
  c.features.lua = true;
  c.features.clu = true;
  c.features.gate_alarm = true;
  c.features.tfbus_slave = false;
  c.features.rs485 = false;
  c.features.modbus = false;
  c.features.onewire = false;
  c.features.i2c_expander = false;
  c.features.adc_value = false;
  c.features.smartpanel = false;
  c.features.display = false;
  c.features.mqtt = false;
  c.features.mqtt_tls = false;
  c.module_types = ModuleTypes{ false, false, false, false, false };
  c.module_set = ModuleSet{ nullptr, 0, false, false };
  return c;
}

// Rule 25, GateAlarm class (docs/gate-alarm/alarm.md 1.3): the class passes; each required feature off, each feature
// the class must not have on, a module family and a fixed module are refused.
void test_rule25_gate_alarm_class()
{
  TEST_ASSERT_TRUE(board_model::detail::class_features_ok(gate_alarm_class()));
  for (bool Features::*f : { &Features::lua, &Features::clu, &Features::gate_alarm })
  {
    ClassSpec c = gate_alarm_class();
    c.features.*f = false;
    TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  }
  for (bool Features::*f : { &Features::tfbus_slave, &Features::rs485, &Features::onewire, &Features::i2c_expander,
                             &Features::adc_value, &Features::smartpanel, &Features::display })
  {
    ClassSpec c = gate_alarm_class();
    c.features.*f = true;
    TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  }
  ClassSpec c = gate_alarm_class();
  c.features.modbus = true;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  for (bool ModuleTypes::*t : { &ModuleTypes::io_din8, &ModuleTypes::din_mini, &ModuleTypes::analog_din,
                                &ModuleTypes::one_wire, &ModuleTypes::smartpanel })
  {
    c = gate_alarm_class();
    c.module_types.*t = true;
    TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  }
  static const FixedModule kOne[] = { { "IO_MODULE_DIN_8", "IO_MODULE_DIN_8", nullptr, 0 } };
  c = gate_alarm_class();
  c.module_set = ModuleSet{ kOne, 1, true, false };
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
}

// Rule 25: gate_alarm only in a GateAlarm class: a Full, Lite or Tfbus class with it is refused.
void test_rule25_gate_alarm_only_in_its_class()
{
  ClassSpec c = static_cast<const ClassSpec &>(g_spec);
  c.features.gate_alarm = true;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c.firmware = Firmware::Lite;
  c.features.lua = false;
  c.features.ws_push = false;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c.features.gate_alarm = false;
  TEST_ASSERT_TRUE(board_model::detail::class_features_ok(c));
  c = tfbus_class();
  c.features.gate_alarm = true;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
}

// Rule 24: a GateAlarm variant needs PSRAM like Full; Lite and Tfbus do not.
void test_rule24_gate_alarm_needs_psram()
{
  TEST_ASSERT_TRUE(board_model::detail::class_needs_psram(Firmware::Full));
  TEST_ASSERT_TRUE(board_model::detail::class_needs_psram(Firmware::GateAlarm));
  TEST_ASSERT_FALSE(board_model::detail::class_needs_psram(Firmware::Lite));
  TEST_ASSERT_FALSE(board_model::detail::class_needs_psram(Firmware::Tfbus));
  BoardDef def = base_def();
  g_classes[0] = gate_alarm_class();
  g_class_variants[0].firmware = Firmware::GateAlarm;
  TEST_ASSERT_TRUE(board_model::detail::full_has_psram(def));
  g_class_variants[0].psram = PsramType::None;
  TEST_ASSERT_FALSE(board_model::detail::full_has_psram(def));
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::FullWithoutPsram), static_cast<int>(validate_board(def)));
}

// GATE ALARM size block: all zero passes without the class and fails with it; with the class every size above 0,
// zones 1-32 (at, above), scenes up to 56 (at, above).
void test_gate_alarm_plan()
{
  const GateAlarmPlan zero{ 0, 0, 0, 0, 0, 0 };
  const GateAlarmPlan good{ 128, 32, 56, 16, 96, 16 };
  TEST_ASSERT_TRUE(gate_alarm_plan_ok(zero, false));
  TEST_ASSERT_FALSE(gate_alarm_plan_ok(zero, true));
  TEST_ASSERT_TRUE(gate_alarm_plan_ok(good, true));
  TEST_ASSERT_FALSE(gate_alarm_plan_ok(good, false));
  for (uint8_t GateAlarmPlan::*f : { &GateAlarmPlan::devices, &GateAlarmPlan::zones, &GateAlarmPlan::scenes,
                                     &GateAlarmPlan::stale_topics, &GateAlarmPlan::name_bytes,
                                     &GateAlarmPlan::command_queue })
  {
    GateAlarmPlan p = good;
    p.*f = 0;
    TEST_ASSERT_FALSE(gate_alarm_plan_ok(p, true));
    p = zero;
    p.*f = 1;
    TEST_ASSERT_FALSE(gate_alarm_plan_ok(p, false));
  }
  GateAlarmPlan p = good;
  p.zones = 1;
  TEST_ASSERT_TRUE(gate_alarm_plan_ok(p, true));
  p.zones = 33;
  TEST_ASSERT_FALSE(gate_alarm_plan_ok(p, true));
  p = good;
  p.scenes = 57;
  TEST_ASSERT_FALSE(gate_alarm_plan_ok(p, true));
}

// Rules 26-27: a Tfbus class needs the TF-Bus UART, TX and RX (DE may be absent) and offers the SmartPanel type only
// with a display; a Full class does not look at TfbusSpec.
void test_rule26_27_tfbus_spec()
{
  BoardDef def = tfbus_def();
  const ClassSpec tf = tfbus_class();
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(board_model::detail::check_class(def, tf)));
  def.tfbus.de = kNoTfbusPin;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(board_model::detail::check_class(def, tf)));
  def.tfbus = kTestTfbus;
  def.tfbus.uart = kNoTfbusPin;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::TfbusPins),
                    static_cast<int>(board_model::detail::check_class(def, tf)));
  def.tfbus = kTestTfbus;
  def.tfbus.tx = kNoTfbusPin;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::TfbusPins),
                    static_cast<int>(board_model::detail::check_class(def, tf)));
  def.tfbus = kTestTfbus;
  def.tfbus.rx = kNoTfbusPin;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::TfbusPins),
                    static_cast<int>(board_model::detail::check_class(def, tf)));
  def.tfbus = kNoTfbus;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok),
                    static_cast<int>(board_model::detail::check_class(def, static_cast<const ClassSpec &>(g_spec))));
  def.tfbus = kTestTfbus;
  def.tfbus.module_types.smartpanel = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::TfbusSmartpanel),
                    static_cast<int>(board_model::detail::check_class(def, tf)));
  ClassSpec with_display = tf;
  with_display.features.display = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok),
                    static_cast<int>(board_model::detail::check_class(def, with_display)));
  // Through validate_board(): a Tfbus class without pins.
  def = tfbus_def();
  def.tfbus = kNoTfbus;
  g_classes[1] = tfbus_class();
  g_class_variants[1] = g_variants[0];
  g_class_variants[1].firmware = Firmware::Tfbus;
  def.variant_count = 2;
  def.class_count = 2;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::TfbusPins), static_cast<int>(validate_board(def)));
  def.tfbus = kTestTfbus;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate_board(def)));
}

// validate_board() runs rules 1-22 on every class: a second class breaking rule 14 is refused.
void test_validate_board_every_class()
{
  BoardDef def = tfbus_def();
  g_classes[1] = tfbus_class();
  g_classes[1].limits.coroutines = 1;
  g_class_variants[1] = g_variants[0];
  g_class_variants[1].firmware = Firmware::Tfbus;
  def.variant_count = 2;
  def.class_count = 2;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate_board(def)));
}

// Rule 14 without the CLU emulation: every script size 0 passes, a Lua heap, coroutines or a static engine size
// refused.
void test_rule14_no_clu_sizes_zero()
{
  static_cast<ClassSpec &>(g_spec) = tfbus_class();
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(validate(g_spec)));
  g_spec.limits.lua_heap_bytes = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
  static_cast<ClassSpec &>(g_spec) = tfbus_class();
  g_spec.limits.coroutines = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
  static_cast<ClassSpec &>(g_spec) = tfbus_class();
  g_spec.limits.script_line_bytes = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::ScriptLimits), static_cast<int>(validate(g_spec)));
}

// validate_stacks() rule 3 checks no Lua reserve on a class without the CLU emulation (no grenton task);
// validate_board_stacks() returns the first error of any class and Ok when all pass.
void test_board_stacks_per_class()
{
  StackPlan p = board_spec::waveshare_s3_lcd43::kStacks;
  p.psram = false;
  p.httpd_psram = false;
  static_cast<ClassSpec &>(g_spec) = tfbus_class();
  TEST_ASSERT_TRUE(validate_stacks(p, g_spec) == StackError::Ok);
  reset_spec();
  BoardDef def = base_def();
  g_classes[1] = tfbus_class();
  def.class_count = 2;
  TEST_ASSERT_TRUE(validate_board_stacks(p, def) == StackError::Ok);
  g_classes[1].firmware = Firmware::Lite;
  g_classes[1].features.clu = true;
  TEST_ASSERT_TRUE(validate_board_stacks(p, def) == StackError::ReserveNotBelowStack);
  p.lua_c_stack_reserve = 0;
  TEST_ASSERT_TRUE(validate_board_stacks(p, def) == StackError::ReserveNotAboveGap);
}

// Every board spec passes validate_board() and validate_board_stacks() (also checked at compile time).
void test_every_board_def_valid()
{
  TEST_ASSERT_TRUE(validate_board(board_spec::waveshare_s3_lcd43::kBoard) == SpecError::Ok);
  TEST_ASSERT_TRUE(validate_board(board_spec::esp32s3_devkit::kBoard) == SpecError::Ok);
  TEST_ASSERT_TRUE(validate_board(board_spec::waveshare_s3_rs485can::kBoard) == SpecError::Ok);
  TEST_ASSERT_TRUE(validate_board(board_spec::kc868_a2v3::kBoard) == SpecError::Ok);
  TEST_ASSERT_TRUE(validate_board(board_spec::kc868_a8::kBoard) == SpecError::Ok);
  TEST_ASSERT_TRUE(validate_board_stacks(board_spec::kc868_a8::kStacks, board_spec::kc868_a8::kBoard) ==
                   StackError::Ok);
  TEST_ASSERT_TRUE(validate_board_stacks(board_spec::waveshare_s3_rs485can::kStacks,
                                         board_spec::waveshare_s3_rs485can::kBoard) == StackError::Ok);
}

// The features of the RS485-CAN tfbus class (docs/tfbus-spec.md 5.7): Wi-Fi, PSRAM and RTC only; onewire and rs485 stay
// off until the stages that use them (the board-UART default bus is a plugin bus, rule 7 asks rs485 only with clu).
void check_rs485can_tfbus_features(const Features &f)
{
  TEST_ASSERT_FALSE(f.display || f.touch || f.smartpanel || f.assets || f.deep_sleep || f.backlight_channel);
  TEST_ASSERT_TRUE(f.wifi && !f.ethernet && !f.mqtt_tls);
  TEST_ASSERT_TRUE(!f.modbus && !f.i2c_expander && !f.adc_value && !f.onewire && !f.rs485);
  TEST_ASSERT_TRUE(!f.lua && f.psram && f.rtc && !f.eth_spi);
  // MQTT broker session for the notifier only (operator 2026-11-25, Q3), no TLS.
  TEST_ASSERT_TRUE(!f.clu && f.tfbus_slave && f.mqtt && f.notify);
}

// Gatealarm class of the three boards that offer it (docs/gate-alarm/alarm.md 1.3, 9.1): variant n16r8_gatealarm with
// the n16r8 module facts, the class features (lua, clu, gate_alarm; no mqtt yet, no buses, modules or SmartPanel),
// no TF-Bus module limit, no Modbus channel, no module family, no fixed module, the GATE ALARM sizes
// 128/32/56/16/96/16; the boards without the class have an all-zero size block.
void test_gatealarm_classes()
{
  const BoardDef *boards[] = { &board_spec::esp32s3_devkit::kBoard, &board_spec::kc868_a2v3::kBoard,
                               &board_spec::waveshare_s3_rs485can::kBoard };
  const Variant *variants[] = { &board_spec::esp32s3_devkit::kVariant_n16r8_gatealarm,
                                &board_spec::kc868_a2v3::kVariant_n16r8_gatealarm,
                                &board_spec::waveshare_s3_rs485can::kVariant_n16r8_gatealarm };
  const GateAlarmPlan *plans[] = { &board_spec::esp32s3_devkit::kGateAlarm, &board_spec::kc868_a2v3::kGateAlarm,
                                   &board_spec::waveshare_s3_rs485can::kGateAlarm };
  for (int b = 0; b < 3; ++b)
  {
    const BoardDef &d = *boards[b];
    TEST_ASSERT_EQUAL_STRING("n16r8_gatealarm", variants[b]->id);
    TEST_ASSERT_TRUE(variants[b]->firmware == Firmware::GateAlarm);
    const uint8_t i = class_index(d, Firmware::GateAlarm);
    TEST_ASSERT_TRUE(i < d.class_count);
    const ClassSpec &c = d.classes[i];
    const Features &f = c.features;
    TEST_ASSERT_TRUE(f.lua && f.clu && f.gate_alarm && f.psram && f.ws_push);
    // MQTT on for the alarm gateway since stage 6 (docs/gate-alarm/alarm.md 6.4), TLS off (Z-594).
    TEST_ASSERT_TRUE(f.mqtt);
    TEST_ASSERT_EQUAL_INT(1536, c.limits.buffers.mqtt_in_buffer_bytes);
    TEST_ASSERT_FALSE(f.mqtt_tls || f.rs485 || f.modbus || f.onewire || f.i2c_expander || f.adc_value);
    TEST_ASSERT_FALSE(f.smartpanel || f.display || f.tfbus_slave);
    TEST_ASSERT_EQUAL_UINT8(0, c.limits.tfbus_modules);
    TEST_ASSERT_EQUAL_UINT8(0, c.limits.modbus_channels);
    TEST_ASSERT_EQUAL_UINT32(0, c.limits.buffers.modbus_file_bytes);
    TEST_ASSERT_EQUAL_UINT8(0, c.module_set.count);
    TEST_ASSERT_FALSE(c.module_types.io_din8 || c.module_types.din_mini || c.module_types.analog_din ||
                      c.module_types.one_wire || c.module_types.smartpanel);
    const GateAlarmPlan &p = *plans[b];
    TEST_ASSERT_EQUAL_UINT8(128, p.devices);
    TEST_ASSERT_EQUAL_UINT8(32, p.zones);
    TEST_ASSERT_EQUAL_UINT8(56, p.scenes);
    TEST_ASSERT_EQUAL_UINT8(16, p.stale_topics);
    TEST_ASSERT_EQUAL_UINT8(96, p.name_bytes);
    TEST_ASSERT_EQUAL_UINT8(16, p.command_queue);
  }
  TEST_ASSERT_TRUE(gate_alarm_plan_ok(board_spec::kc868_a8::kGateAlarm, false));
  TEST_ASSERT_TRUE(gate_alarm_plan_ok(board_spec::waveshare_s3_lcd43::kGateAlarm, false));
  TEST_ASSERT_EQUAL_UINT8(board_spec::kc868_a8::kBoard.class_count,
                          class_index(board_spec::kc868_a8::kBoard, Firmware::GateAlarm));
}

// RS485-CAN tfbus class (docs/tfbus-spec.md 5.7): variant n16r8_tfbus with the n16r8 module facts, the class features
// of 5.7, no Lua sizes, no module families, the TF-Bus lines UART1 17/18/21 and only the DIN MINI type.
void test_rs485can_tfbus_class()
{
  namespace rc = board_spec::waveshare_s3_rs485can;
  TEST_ASSERT_EQUAL_UINT8(3, rc::kBoard.variant_count); // with n16r8_gatealarm
  TEST_ASSERT_TRUE(rc::kVariant_n16r8.firmware == Firmware::Full);
  TEST_ASSERT_TRUE(rc::kVariant_n16r8_tfbus.firmware == Firmware::Tfbus);
  TEST_ASSERT_EQUAL_STRING("n16r8_tfbus", rc::kVariant_n16r8_tfbus.id);
  TEST_ASSERT_EQUAL_UINT32(rc::kVariant_n16r8.fs_bytes, rc::kVariant_n16r8_tfbus.fs_bytes);
  const uint8_t i = class_index(rc::kBoard, Firmware::Tfbus);
  TEST_ASSERT_EQUAL_UINT8(1, i);
  const BoardSpec tf = resolve(rc::kBoard, rc::kBoard.classes[i]);
  check_rs485can_tfbus_features(tf.features);
  TEST_ASSERT_EQUAL_UINT32(0, tf.limits.lua_heap_bytes);
  TEST_ASSERT_EQUAL_UINT16(0, tf.limits.coroutines);
  TEST_ASSERT_FALSE(tf.module_types.io_din8 || tf.module_types.din_mini || tf.module_types.analog_din ||
                    tf.module_types.one_wire || tf.module_types.smartpanel);
  TEST_ASSERT_EQUAL_UINT8(0, tf.module_set.count);
  TEST_ASSERT_EQUAL_UINT8(1, tf.tfbus.uart);
  TEST_ASSERT_EQUAL_UINT8(17, tf.tfbus.tx);
  TEST_ASSERT_EQUAL_UINT8(18, tf.tfbus.rx);
  TEST_ASSERT_EQUAL_UINT8(21, tf.tfbus.de);
  TEST_ASSERT_FALSE(tf.tfbus.module_types.io_din8);
  TEST_ASSERT_TRUE(tf.tfbus.module_types.din_mini);
  TEST_ASSERT_FALSE(tf.tfbus.module_types.smartpanel);
  TEST_ASSERT_TRUE(validate(tf) == SpecError::Ok);
  TEST_ASSERT_TRUE(validate_stacks(rc::kStacks, tf) == StackError::Ok);
  // The boards without a tfbus class (the Touch-LCD-4.3 lost its class in 1.12.0, operator 2026-11-15).
  for (const BoardDef *d : { &board_spec::esp32s3_devkit::kBoard, &board_spec::kc868_a2v3::kBoard,
                             &board_spec::kc868_a8::kBoard, &board_spec::waveshare_s3_lcd43::kBoard })
  {
    TEST_ASSERT_EQUAL_UINT8(d->class_count, class_index(*d, Firmware::Tfbus));
    TEST_ASSERT_EQUAL_UINT8(kNoTfbusPin, d->tfbus.uart);
  }
}

// Touch-LCD-4.3 without a tfbus class (1.12.0, operator 2026-11-15: TF-Bus module firmware only on the RS485-CAN
// board): one variant n16r8 (full), one class (full) with Lua, the SmartPanel screen and the CLU, no TF-Bus module.
void test_lcd43_full_only()
{
  namespace lc = board_spec::waveshare_s3_lcd43;
  TEST_ASSERT_EQUAL_UINT8(1, lc::kBoard.variant_count);
  TEST_ASSERT_TRUE(lc::kVariant_n16r8.firmware == Firmware::Full);
  TEST_ASSERT_EQUAL_UINT8(1, lc::kBoard.class_count);
  const BoardSpec full = resolve(lc::kBoard, lc::kBoard.classes[0]);
  TEST_ASSERT_TRUE(full.features.lua && full.features.smartpanel && full.features.clu && !full.features.tfbus_slave);
}

// Rule 26: the TF-Bus lines must be pins with a hardware role: a missing pin, a user GPIO as TX, RX or DE and DE on a
// strapping pin are refused; a strapping TX is not a DE and passes.
void test_rule26_tfbus_line_pins()
{
  BoardDef def = tfbus_def();
  const ClassSpec tf = tfbus_class();
  TEST_ASSERT_TRUE(board_model::detail::tfbus_pins_ok(def));
  def.tfbus.tx = 30;
  TEST_ASSERT_FALSE(board_model::detail::tfbus_pins_ok(def));
  def.tfbus = kTestTfbus;
  def.tfbus.rx = 5;
  TEST_ASSERT_FALSE(board_model::detail::tfbus_pins_ok(def));
  def.tfbus = kTestTfbus;
  def.tfbus.de = 5;
  TEST_ASSERT_FALSE(board_model::detail::tfbus_pins_ok(def));
  def.tfbus.de = 0;
  TEST_ASSERT_FALSE(board_model::detail::tfbus_pins_ok(def));
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::TfbusPins),
                    static_cast<int>(board_model::detail::check_class(def, tf)));
  def.tfbus = kTestTfbus;
  def.tfbus.tx = 0;
  TEST_ASSERT_TRUE(board_model::detail::tfbus_pins_ok(def));
}

// Rule 25 in every class: MQTT and Modbus need the CLU emulation, MQTT over TLS needs MQTT.
void test_rule25_plugin_features()
{
  ClassSpec c = static_cast<const ClassSpec &>(g_spec);
  c.features.mqtt = true;
  c.features.mqtt_tls = true;
  c.features.modbus = true;
  TEST_ASSERT_TRUE(board_model::detail::class_features_ok(c));
  c.features.mqtt = false;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c.features.mqtt_tls = false;
  TEST_ASSERT_TRUE(board_model::detail::class_features_ok(c));
  c = tfbus_class();
  c.features.modbus = true;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c = tfbus_class();
  c.firmware = Firmware::Lite;
  c.features.mqtt = true;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
}

// Rule 25: a broker session without the CLU emulation passes only with the notifier (operator 2026-11-25, Q3).
void test_rule25_mqtt_without_clu_needs_notify()
{
  ClassSpec c = tfbus_class();
  c.features.mqtt = true;
  c.features.notify = true;
  TEST_ASSERT_TRUE(board_model::detail::class_features_ok(c));
  c.features.notify = false;
  TEST_ASSERT_FALSE(board_model::detail::class_features_ok(c));
  c.features.mqtt = false;
  TEST_ASSERT_TRUE(board_model::detail::class_features_ok(c));
}

// Rule 24 per variant: only a Full variant without PSRAM is refused; a Lite variant without PSRAM next to a Full
// variant with PSRAM passes the rule.
void test_rule24_per_variant()
{
  BoardDef def = base_def();
  g_class_variants[1] = g_variants[0];
  g_class_variants[1].psram = PsramType::None;
  g_class_variants[1].firmware = Firmware::Lite;
  def.variant_count = 2;
  TEST_ASSERT_TRUE(board_model::detail::full_has_psram(def));
  g_class_variants[1].firmware = Firmware::Full;
  TEST_ASSERT_FALSE(board_model::detail::full_has_psram(def));
}

// console_of() (Z-792): the KC868-A2v3 logs on the native USB port, the boards with the UART0 console pins on UART0,
// a board with neither has no console; the usb_console feature wins over UART0 pins.
void test_console_of_every_board()
{
  TEST_ASSERT_EQUAL(static_cast<int>(Console::UsbJtag), static_cast<int>(console_of(board_spec::kc868_a2v3::kSpec)));
  for (const BoardSpec *b : { &board_spec::waveshare_s3_lcd43::kSpec, &board_spec::esp32s3_devkit::kSpec,
                              &board_spec::waveshare_s3_rs485can::kSpec, &board_spec::kc868_a8::kSpec })
  {
    TEST_ASSERT_FALSE(b->features.usb_console);
    TEST_ASSERT_EQUAL(static_cast<int>(Console::Uart0), static_cast<int>(console_of(*b)));
  }
  TEST_ASSERT_EQUAL(static_cast<int>(Console::None), static_cast<int>(console_of(g_spec)));
  BoardSpec usb = board_spec::esp32s3_devkit::kSpec;
  usb.features.usb_console = true;
  TEST_ASSERT_EQUAL(static_cast<int>(Console::UsbJtag), static_cast<int>(console_of(usb)));
  const BoardPin tx_only[] = { { 43, Role::Uart0Tx, kCapNone, false, "", "" } };
  BoardSpec half = g_spec;
  half.pins = tx_only;
  half.pin_count = 1;
  TEST_ASSERT_EQUAL(static_cast<int>(Console::None), static_cast<int>(console_of(half)));
}

// Rule 28 (Z-792): the USB console only on an ESP32-S3 without Wi-Fi whose pin table has a USB-Serial-JTAG pin; a
// class without it is never checked; validate_board() reports the rule.
void test_rule28_usb_console()
{
  const BoardPin usb_pins[] = { { 19, Role::UsbJtag, kCapNone, false, "", "" },
                                { 20, Role::UsbJtag, kCapNone, false, "", "" } };
  BoardDef def = base_def();
  def.chip = Chip::Esp32S3;
  def.pins = usb_pins;
  def.pin_count = 2;
  ClassSpec cls = static_cast<const ClassSpec &>(g_spec);
  cls.features.wifi = false;
  cls.features.usb_console = true;
  TEST_ASSERT_TRUE(board_model::detail::usb_console_ok(def, cls));
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::Ok), static_cast<int>(board_model::detail::check_class(def, cls)));
  cls.features.wifi = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::UsbConsole),
                    static_cast<int>(board_model::detail::check_class(def, cls)));
  cls.features.wifi = false;
  def.chip = Chip::Esp32;
  TEST_ASSERT_FALSE(board_model::detail::usb_console_ok(def, cls));
  def.chip = Chip::Esp32P4;
  TEST_ASSERT_FALSE(board_model::detail::usb_console_ok(def, cls));
  def.chip = Chip::Esp32S3;
  def.pins = g_pins;
  def.pin_count = 3;
  TEST_ASSERT_FALSE(board_model::detail::usb_console_ok(def, cls));
  cls.features.usb_console = false;
  cls.features.wifi = true;
  def.chip = Chip::Esp32;
  TEST_ASSERT_TRUE(board_model::detail::usb_console_ok(def, cls));
  // A Tfbus class (Wi-Fi) with the USB console after its own rules pass.
  BoardDef tdef = tfbus_def();
  tdef.chip = Chip::Esp32S3;
  ClassSpec tf = tfbus_class();
  tf.features.usb_console = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::UsbConsole),
                    static_cast<int>(board_model::detail::check_class(tdef, tf)));
  // Through validate_board(): the test board (ESP32, Wi-Fi) with the USB console.
  def = base_def();
  g_classes[0].features.usb_console = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SpecError::UsbConsole), static_cast<int>(validate_board(def)));
}

// SSD1306 service OLED (Z-793): the KC868-A2v3 display block names it at 0x3C on the board bus, every other board
// has none (kNoDisplayLine), matching each board's oled_service feature.
void test_oled_address_every_board()
{
  TEST_ASSERT_EQUAL_HEX8(0x3C, board_spec::kc868_a2v3::kDisplay.oled_addr);
  TEST_ASSERT_TRUE(board_spec::kc868_a2v3::kSpec.features.oled_service);
  TEST_ASSERT_EQUAL_HEX8(kNoDisplayLine, board_spec::esp32s3_devkit::kDisplay.oled_addr);
  TEST_ASSERT_EQUAL_HEX8(kNoDisplayLine, board_spec::waveshare_s3_lcd43::kDisplay.oled_addr);
  TEST_ASSERT_EQUAL_HEX8(kNoDisplayLine, board_spec::waveshare_s3_rs485can::kDisplay.oled_addr);
  TEST_ASSERT_EQUAL_HEX8(kNoDisplayLine, board_spec::kc868_a8::kDisplay.oled_addr);
  // The address is reserved on the board bus, so no plugin device may take it.
  bool reserved = false;
  for (const I2cRange &r : board_spec::kc868_a2v3::kI2cReserved)
  {
    reserved = reserved || (r.first <= 0x3C && 0x3C <= r.last);
  }
  TEST_ASSERT_TRUE(reserved);
}

// Display timing block (Z-866, A1-12): every board spec passes; with a display each rule rejects its case, without a
// display any non-zero timing value is rejected.
void test_display_timing_rules()
{
  TEST_ASSERT_TRUE(display_timing_ok(board_spec::waveshare_s3_lcd43::kDisplay));
  TEST_ASSERT_EQUAL_UINT32(15000000u, board_spec::waveshare_s3_lcd43::kDisplay.lcd_pclk_hz);
  TEST_ASSERT_TRUE(display_timing_ok(board_spec::esp32s3_devkit::kDisplay));
  TEST_ASSERT_TRUE(display_timing_ok(board_spec::waveshare_s3_rs485can::kDisplay));
  TEST_ASSERT_TRUE(display_timing_ok(board_spec::kc868_a8::kDisplay));
  TEST_ASSERT_TRUE(display_timing_ok(board_spec::kc868_a2v3::kDisplay));
  DisplayPlan d = board_spec::waveshare_s3_lcd43::kDisplay;
  d.lcd_pclk_hz = 0;
  TEST_ASSERT_FALSE(display_timing_ok(d));
  d = board_spec::waveshare_s3_lcd43::kDisplay;
  d.hsync_pulse = 0;
  TEST_ASSERT_FALSE(display_timing_ok(d));
  d = board_spec::waveshare_s3_lcd43::kDisplay;
  d.vsync_pulse = 0;
  TEST_ASSERT_FALSE(display_timing_ok(d));
  // Vertical total 4 + 8 + 1004 + 8 = 1024 is the limit; one line more is rejected.
  d = board_spec::waveshare_s3_lcd43::kDisplay;
  d.height = 1004;
  TEST_ASSERT_TRUE(display_timing_ok(d));
  d.height = 1005;
  TEST_ASSERT_FALSE(display_timing_ok(d));
  d = board_spec::kc868_a8::kDisplay;
  d.vsync_front = 1;
  TEST_ASSERT_FALSE(display_timing_ok(d));
  d = board_spec::kc868_a8::kDisplay;
  d.lcd_pclk_active_neg = true;
  TEST_ASSERT_FALSE(display_timing_ok(d));
  d = board_spec::kc868_a8::kDisplay;
  d.lcd_pclk_hz = 1;
  TEST_ASSERT_FALSE(display_timing_ok(d));
}

// Runs every test of this file.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_waveshare_spec_valid);
  RUN_TEST(test_waveshare_sd_gpio_caps);
  RUN_TEST(test_base_spec_valid);
  RUN_TEST(test_rule1_duplicate_gpio);
  RUN_TEST(test_rule2_role_with_caps);
  RUN_TEST(test_rule3_feature_roles);
  RUN_TEST(test_rule4_no_pull_with_output);
  RUN_TEST(test_rule5_function_pin_without_role);
  RUN_TEST(test_rule6_device_outside_reserved);
  RUN_TEST(test_rule7_default_buses);
  RUN_TEST(test_rule8_variant_without_psram);
  RUN_TEST(test_rule8_no_psram_static_board);
  RUN_TEST(test_rule8_no_psram_refuses_dynamic_features);
  RUN_TEST(test_rule9_smartpanels);
  RUN_TEST(test_rule10_limits_above_clu);
  RUN_TEST(test_rule11_reserve_below_heap_min);
  RUN_TEST(test_rule16_queue_and_modbus_file);
  RUN_TEST(test_rule16_internal_budget);
  RUN_TEST(test_rule16_mqtt_start_free);
  RUN_TEST(test_rule16_item_bounds);
  RUN_TEST(test_rule16_web_reply);
  RUN_TEST(test_buffer_limits_per_board);
  RUN_TEST(test_rule16_log_tail_bytes);
  RUN_TEST(test_socket_counts_tfbus_class);
  RUN_TEST(test_rule16_socket_counts);
  RUN_TEST(test_internal_grant);
  RUN_TEST(test_reserve_and_answer_slots_per_board);
  RUN_TEST(test_lookups);
  RUN_TEST(test_devkit_spec_valid);
  RUN_TEST(test_devkit_adc_only_adc1);
  RUN_TEST(test_devkit_default_buses_free);
  RUN_TEST(test_rule7_board_uart_default_bus);
  RUN_TEST(test_rule7_board_uart_feature_and_count);
  RUN_TEST(test_rule7_board_uart_gate_alarm);
  RUN_TEST(test_rs485can_spec);
  RUN_TEST(test_no_display_with_psram_allowed);
  RUN_TEST(test_rule12_fixed_set_above_limit);
  RUN_TEST(test_rule13_pcf_instances_below_devices);
  RUN_TEST(test_rule14_lua_script_limits);
  RUN_TEST(test_rule14_static_script_limits);
  RUN_TEST(test_rule14_static_tables);
  RUN_TEST(test_rule14_lua_static_sizes_zero);
  RUN_TEST(test_rule15_fixed_type_not_compiled);
  RUN_TEST(test_rule29_fixed_module_name);
  RUN_TEST(test_rule17_smartpanel_needs_lua);
  RUN_TEST(test_rule17_smartpanel_module_model);
  RUN_TEST(test_rule21_rtc_load);
  RUN_TEST(test_rule21_rtc_chip);
  RUN_TEST(test_rule3_w5500_with_eth_spi);
  RUN_TEST(test_kc868_a2v3_spec);
  RUN_TEST(test_rule22_fixed_esp32_channel);
  RUN_TEST(test_rtc_chip_names);
  RUN_TEST(test_rule18_http_idle_floor);
  RUN_TEST(test_rule19_pin_sampling);
  RUN_TEST(test_rule30_fault_limits);
  RUN_TEST(test_rule31_notify_log_entries);
  RUN_TEST(test_rule31_notify_faults_max);
  RUN_TEST(test_rule31_notify_outbox);
  RUN_TEST(test_rule31_notify_off);
  RUN_TEST(test_rule20_file_store);
  RUN_TEST(test_every_catalogue_type_has_family);
  RUN_TEST(test_s3_new_spec_fields);
  RUN_TEST(test_stack_table_per_board);
  RUN_TEST(test_stack_rule_minimum);
  RUN_TEST(test_stack_tfbus);
  RUN_TEST(test_stack_portal);
  RUN_TEST(test_stack_rule_lua_reserve);
  RUN_TEST(test_stack_rule_psram);
  RUN_TEST(test_stack_rule_mqtt_tls);
  RUN_TEST(test_output_off_frame);
  RUN_TEST(test_tftp_limits_per_variant);
  RUN_TEST(test_fit_object_slots);
  RUN_TEST(test_rule3_rmii_ethernet);
  RUN_TEST(test_rule3_w5500_refused);
  RUN_TEST(test_in_order_bindings);
  RUN_TEST(test_has_locked_binding);
  RUN_TEST(test_kc868_spec_valid);
  RUN_TEST(test_kc868_ethernet_facts);
  RUN_TEST(test_kc868_fixed_set_with_one_wire_hub);
  RUN_TEST(test_kc868_io8_bindings);
  RUN_TEST(test_kc868_mini_inputs_in_order);
  RUN_TEST(test_kc868_analog_and_no_pull_pins);
  RUN_TEST(test_kc868_default_buses_free);
  RUN_TEST(test_kc868_tables_and_limits);
  RUN_TEST(test_kc868_stack_table);
  RUN_TEST(test_placement);
  RUN_TEST(test_stack_rule_reserve_static_engine);
  RUN_TEST(test_resolve_and_class_index);
  RUN_TEST(test_build_class_experimental_switch);
  RUN_TEST(test_rule23_variant_class);
  RUN_TEST(test_rule24_full_without_psram);
  RUN_TEST(test_rule25_class_features);
  RUN_TEST(test_gatealarm_classes);
  RUN_TEST(test_rule25_gate_alarm_class);
  RUN_TEST(test_rule25_gate_alarm_only_in_its_class);
  RUN_TEST(test_rule24_gate_alarm_needs_psram);
  RUN_TEST(test_gate_alarm_plan);
  RUN_TEST(test_rule26_27_tfbus_spec);
  RUN_TEST(test_validate_board_every_class);
  RUN_TEST(test_rule14_no_clu_sizes_zero);
  RUN_TEST(test_board_stacks_per_class);
  RUN_TEST(test_every_board_def_valid);
  RUN_TEST(test_rs485can_tfbus_class);
  RUN_TEST(test_lcd43_full_only);
  RUN_TEST(test_rule26_tfbus_line_pins);
  RUN_TEST(test_rule25_plugin_features);
  RUN_TEST(test_rule25_mqtt_without_clu_needs_notify);
  RUN_TEST(test_rule24_per_variant);
  RUN_TEST(test_console_of_every_board);
  RUN_TEST(test_rule28_usb_console);
  RUN_TEST(test_oled_address_every_board);
  RUN_TEST(test_display_timing_rules);
  return UNITY_END();
}

#pragma once

// Board spec of the Kincony KC868-A8 V1.4 (ESP32-WROOM-32, 4 MB flash, no PSRAM, LAN8720 Ethernet PHY), the LITE
// target (docs/architektura.md "LITE variant"): one table of the GPIO with their roles, the board PCF8574 expanders
// (inputs DI1-DI8 and relays K1-K8), network interfaces, default plugin buses, features, limits, the module variant,
// the compiled module families and the fixed module set, checked at compile time by validate()
// (docs/clu-plugins.md 3.1).
// Sources: ESP32 datasheet (GPIO6-11 used by the flash, so not in the table; GPIO34-39 input only without pull-up;
// strapping pins 0, 2, 5, 12, 15; GPIO12 high at reset selects 1.8 V flash), devices.esphome.io kincony-kc868-a8,
// the Kincony hardware design page and the kc868-v3 project (kc868_a8_board.h, kc868pcf.cpp), checked 2026-10-14.
// GPIO36/39 reach no connector and are not in the table.  A WROVER (PSRAM) module is impossible on this board:
// its PSRAM needs GPIO16/17, which carry the expander interrupt and the RMII clock.
// The Ethernet netif values (PHY address 0, no power pin, clock out on GPIO17) come from kc868-v3; 0.3.34 got a link
// and a DHCP lease with them on the board (Z-566), to be checked again on LITE (Z-710).
// The 0-5 V full scale of A1/A2 is provisional (LM258D input stage; not measured).
//
// Only types and constants: include from any task.  The types come from lib/core/board_spec; lib/ never includes
// src/.

#include "board_lookup.h"
#include "board_memory.h"
#include "board_types.h"
#include "board_validate.h"

#include <cstdint>

namespace board_spec::kc868_a8
{

using namespace board_model;

// Capabilities of a free terminal pin (TEM/HUMI connectors): digital in/out, 1-Wire and UART, no own I2C bus.
inline constexpr PinCap kCapTerminal = kCapDin | kCapDout | kCapOneWire | kCapUartTx | kCapUartRx;
// Capabilities of an analog input (GPIO34/35): input only, no pull-up.
inline constexpr PinCap kCapAnalog = kCapAin | kCapDin | kCapUartRx | kCapNoPull;
// Input voltage at full ADC scale of the A1/A2 inputs (0-5 V input stage).
inline constexpr uint16_t kAinFullScaleMv = 5000;

// ---------------------------------------------------------------------------
// GPIO table
// ---------------------------------------------------------------------------
// Columns: gpio, role, caps (0 when role != None), strapping, connector, reason (Polish, shown in the web UI),
// line (kEthLine* for the Ethernet pins), ain_full_scale_mv.  Sorted by GPIO number.
inline constexpr BoardPin kPins[] = {
  // gpio role               caps          strap  connector     reason (Polish, web UI)
  { 0,  Role::Button,       kCapNone,     true,  "", "BOOT – tryb serwisowy" },
  { 1,  Role::Uart0Tx,      kCapNone,     false, "", "UART0 TXD → CH340 (konsola USB)" },
  { 2,  Role::Rf433,        kCapNone,     true,  "", "odbiornik/nadajnik 433 MHz" },
  { 3,  Role::Uart0Rx,      kCapNone,     false, "", "UART0 RXD ← CH340 (konsola USB)" },
  { 4,  Role::I2cSda,       kCapNone,     false, "", "I2C SDA płytki (PCF8574 0x22, 0x24, złącze I2C)" },
  { 5,  Role::I2cScl,       kCapNone,     true,  "", "I2C SCL płytki (PCF8574 0x22, 0x24, złącze I2C)" },
  { 12, Role::Strap,        kCapNone,     true,  "", "MTDI – napięcie flash" },
  { 13, Role::None,         kCapTerminal, false, "TEM/HUMI 2#", "" },
  { 14, Role::None,         kCapTerminal, false, "TEM/HUMI 1#", "" },
  { 15, Role::Rf433,        kCapNone,     true,  "", "odbiornik/nadajnik 433 MHz" },
  { 16, Role::ExpanderInt,  kCapNone,     false, "", "przerwanie PCF8574 0x22 (wejścia)" },
  { 17, Role::Eth,          kCapNone,     false, "", "Ethernet – zegar RMII 50 MHz", kEthLineClk },
  { 18, Role::Eth,          kCapNone,     false, "", "Ethernet – MDIO", kEthLineMdio },
  { 19, Role::Eth,          kCapNone,     false, "", "Ethernet – RMII TXD0", kEthLineRmii },
  { 21, Role::Eth,          kCapNone,     false, "", "Ethernet – RMII TX_EN", kEthLineRmii },
  { 22, Role::Eth,          kCapNone,     false, "", "Ethernet – RMII TXD1", kEthLineRmii },
  { 23, Role::Eth,          kCapNone,     false, "", "Ethernet – MDC", kEthLineMdc },
  { 25, Role::Eth,          kCapNone,     false, "", "Ethernet – RMII RXD0", kEthLineRmii },
  { 26, Role::Eth,          kCapNone,     false, "", "Ethernet – RMII RXD1", kEthLineRmii },
  { 27, Role::Eth,          kCapNone,     false, "", "Ethernet – RMII CRS_DV", kEthLineRmii },
  { 32, Role::None,         kCapTerminal, false, "TEM/HUMI 3#", "" },
  { 33, Role::None,         kCapTerminal, false, "TEM/HUMI 4#", "" },
  { 34, Role::None,         kCapAnalog,   false, "A1 0–5 V", "", 0, kAinFullScaleMv },
  { 35, Role::None,         kCapAnalog,   false, "A2 0–5 V", "", 0, kAinFullScaleMv },
};

// Number of entries in kPins.
inline constexpr uint8_t kPinCount = static_cast<uint8_t>(sizeof kPins / sizeof kPins[0]);

// ---------------------------------------------------------------------------
// Board I2C chips and plugin devices
// ---------------------------------------------------------------------------
// The two PCF8574 of the board bus (GPIO4/5).
inline constexpr I2cRange kI2cReserved[] = {
  { 0x22, 0x22, "PCF8574 wejścia" },
  { 0x24, 0x24, "PCF8574 przekaźniki" },
};

// Inputs DI1-DI8 (active low, interrupt on GPIO16) and relays K1-K8 (active low, no interrupt).
inline constexpr BoardDevice kDevices[] = {
  { "din", "Wejścia DI1–DI8 (PCF8574 0x22)", DeviceKind::Pcf8574, 0x22, true, true, 16, "di", 8 },
  { "rel", "Przekaźniki K1–K8 (PCF8574 0x24)", DeviceKind::Pcf8574, 0x24, false, true, 0xFF, "k", 8 },
};

// ---------------------------------------------------------------------------
// Network, default buses, variants, features, limits
// ---------------------------------------------------------------------------
// LAN8720 on RMII (PHY address 0, no power pin, clock out on GPIO17; MDC and MDIO are the Eth pins of kPins) and the
// Wi-Fi radio of the ESP32 (hardware fact; unused since the feature `wifi` is off).  The Ethernet interface is
// served by the RMII driver (src/net/link/eth_rmii.cpp, feature `ethernet`).
inline constexpr NetIf kNetifs[] = {
  { NetKind::EthRmii, EthPhy::Lan8720, 0, -1, EthClock::Gpio17Out },
  { NetKind::WifiNative },
};

// Factory bus: 1-Wire on TEM/HUMI 1# (enabled), the only 1-Wire bus of the board: no bus on TEM/HUMI 2# (GPIO13 is a
// free terminal pin, operator 2026-10-17, Z-568).  No RS485 bus: the board has no RS485 transceiver (operator
// 2026-10-16).
inline constexpr DefaultBus kDefaultBuses[] = {
  { BusKind::OneWire, "ow1", true, 14, 0xFF, 0xFF, 0 },
};

// ESP32-WROOM-32 with the original 4 MB flash (the only target, operator 2026-10-18): two OTA app slots of 0x1E0000
// and a 128 KB LittleFS (partitions/4mb_ota.csv, operator 2026-10-20; one 0x370000 app and 448 KB before 0.5.10).  The
// OTA upload streams the image through one 4 KB chunk buffer of internal RAM (cfg::kOtaChunkBytes), no image buffer.
// File store (A-60, operator 2026-10-20: limits sized for the 128 KB partition): 24 KB per file (so the CLU log
// LOG.TXT at most 24 KB; the project files of the fixed set are about 8.3 KB) and 36 KB in total for volumes a: and m:.
// Budget of the 32 blocks of 4 KB (files up to 512 B stay inline in their directory): 10 for the superblock and the
// root, /a, /m and /plugins directory pairs; 9 for the store (36 KB) plus 3 for the last partial block of its files;
// 3 for the copy of a project file being replaced (TFTP writes a .tmp first); 2 for devices.json (at most 6 KB,
// devices_json_bytes); 3 for the plugin and correction files above 512 B; 1 for user-storage.txt: 31, one spare.  The
// board used 13 blocks (53 248 B) with a 43-object project and no CLU log (2026-10-20).
inline constexpr Variant kVariant_n4{ "n4", 4u << 20, 0, PsramType::None, true, 0x1E0000, 0x20000,
                                      24u << 10, 36u << 10, Firmware::Lite };
inline constexpr Variant kVariants[] = { kVariant_n4 };

// Order: display, touch, smartpanel, assets, deep_sleep, backlight_channel; wifi, ethernet, mqtt_tls;
// onewire, rs485, modbus, i2c_expander, adc_value; lua, psram; rtc (no RTC chip on this board); eth_spi (off: the
// LAN8720 on the RMII EMAC); clu, tfbus_slave, mqtt (the CLU emulation with MQTT, no TF-Bus module);
// usb_console (off: the log console is UART0 or none); oled_service (off: no SSD1306 service OLED, Z-793);
// ws_push (off: the WebSocket status push is never on a lite image, operator 2026-11-02);
// gate_alarm (off: not the GATE ALARM class); notify (off: no fault notifier on LITE, operator 2026-11-25).
// LITE board (operator 2026-10-18): no Lua (the static engine runs the project), no PSRAM, no display, SmartPanel or
// assets (validate() rule 8).  No Wi-Fi (operator 2026-10-16): Ethernet with DHCP is the only link, no station and no
// configuration AP; the Wi-Fi link drivers are left out of the build (scripts/build/features.py).  No RS485 and no
// Modbus (no RS485 transceiver on the board) and no analog value channels on A1/A2 (operator 2026-10-16).
inline constexpr Features kFeatures_lite{false,false,false,false,false,false,false,true,false,
                                         true,false,false,true,false,false,false,false,false,
                                         true,false,true,false,false,false,false,false};

// Order: tfbus_modules, smartpanels, sensors, sensors_per_hub, object_slots, lua_heap_bytes, coroutines,
// mqtt_channels, modbus_channels, log_slots, devices_json_bytes, client_report_bytes, http_config_body_bytes,
// heap_min_free_internal, heap_min_block_internal, mqtt_last_payload_bytes, mqtt_listen_topics,
// script_reserve_internal, req_answer_slots, esp32_channels, pcf_instances, script_line_bytes,
// static_anomalies, static_waits, static_text_max, buffers,
// stack_min_free, http_idle_min_permille, pin_sample_ms, fault_instances, fault_entries.
// Fault list 2 per code / 24 in total (D8 "LITE gets small limits", operator 2026-11-25): the snapshot lives in
// internal RAM here (no PSRAM), about 32 B per entry, so 24 entries stay below 1 KB.
// Pin sampling (operator 2026-10-19, Z-752; 10 ms operator 2026-10-20, Z-770): the cluplug task samples every input
// pin every 10 ms.
// Web server idle floor 250 per mille (Z-726, the same on every board): back-to-back clients pause httpd until a
// quarter of its core (core 0) is idle again for cluplug, cluio, logcon (priority 1) and the watched idle task.
// Stack threshold 512 B: the acceptance run requires more than 512 B free on every task (AC-11.2).
// Fixed module set (operator 2026-10-18, Z-702): one IO_MODULE_DIN_8 and one DIGITAL_INPUT_MINI_FM, the ONE_WIRE hub
// of up to 20 ONEW_SENSOR (A-105), so 2 modules and 20 sensors on one hub.  The static engine (no Lua heap, no
// coroutine) reads a project line by line through a 512 B buffer (only while it loads), keeps 64 anomalies in the
// list and 8 event bodies waiting at once for a remote call reply (Z-719), a user variable or waiting body text of
// at most 700 B (operator 2026-10-19, P-45: buffers grow in 64 B steps up to it, a longer text is cut and counted);
// its program tables are sized by each load from the project (operator 2026-10-19 RAM layout: the synthetic KC868
// project takes about 12 KB, none without a project), checked in the budget run (Z-706).
// 80 object slots
// (Z-719): the full fixed set declares 64 objects in om.lua (this CLU, STO99999, 22 module objects: IO_MODULE_DIN_8,
// DIGITAL_INPUT_MINI_FM and the 20 ONEW_SENSOR modules, and their 40 elements), plus 16 for remote CLUs and virtual
// objects (each keeps a slot so its lines are recognised, A-103); 16 slots more than 0.3.36 cost 1216 B of internal
// RAM (per slot 48 B program object, 12 B DOUT and 16 B DIN state of io_din8), checked in the budget run (Z-706).
// The 0.3.36 budget (docs/odstepstwa.md A-59) for the rest: the 24 KB internal-RAM reserve that keeps Ethernet, lwIP
// and MQTT alive above the 12 KB low-memory restart, 8 log entries, one req: answer waiting at once.
// MQTT picker memory (internal RAM, no PSRAM): 64 B of each message of 4 channels and 4 listen topics, about 1.5 KB.
// Fixed configuration (operator 2026-10-16: nothing is ever added on this board): no Modbus channels, 6 ESP32 pin
// channels (the six terminal and analog pins of kPins), 2 PCF857x instances (the two board PCF8574, no operator
// expanders).
// Buffers (BufferLimits, internal RAM; plan budget §1/§4: the start blocks a few KB, no operation block above the
// 12 KB low-memory floor, validate() rule 16):
// - telnet 23 queue 800 B (0.3.36, A-72): a few log lines wait while the session drains; the CLU's 10 000 B would
//   take 12 % of the margin.
// - MQTT outbox 2 KB: only the QoS 1 online/offline status waits there (cfg::kMqttOutboxLimitBytes), a few hundred B.
// - memory registry 16 + 16 rows (0.3.36): the board has fewer named blocks (no Lua, display, SmartPanel, Modbus).
// - 2 Grenton TCP connections and 3 web clients (the 16-socket plan kept on this board, I-21, Z-877: without PSRAM
//   every lwIP object of a connection is in internal RAM and no measurement shows room for more); frames up to 2 KB:
//   a req: of the static engine is one short Lua line, the block of one frame (4 x 2 KB) stays below the 12 KB floor;
//   a larger frame is dropped and counted (Z-718).
// - built files up to 8 KB (CONFIG.JSON and DIAGNOSTIC_PACK.JSON of 2 modules and 20 sensors; measured on the board,
//   Z-718).
// - plugin files 4 KB (board/ESP32/1-Wire files, a few hundred B with 6 pins and 2 PCF instances), MQTT file 2 KB
//   (4 channels at every maximum take about 1.8 KB, checked in mqtt_files.cpp), no Modbus file (no Modbus).
// - start blocks: log ring 8 x 216 B + telnet 800 B + outbox 2 KB + registry 16 x 72 + 16 x 16 B + picker 512 B =
//   6 496 B, within the 8 KB budget.
// - esp-mqtt receive and send buffer 512 B each (Z-742): the longest frame of the plugin is a 359 B PUBLISH (96 B
//   topic, 256 B payload) and a 270 B CONNECT, checked in mqtt_client.cpp; the 1 024 B of the S3 boards cost 1 KB more.
// - MQTT start threshold 50 KB (Z-742, recomputed 2026-10-19 from the 0.5.3 measurements with 27 ports and 9
//   temperatures mirrored): the session takes 26 068 B of internal RAM (docs/testy.md 148 run 1; 24 252-24 300 B in
//   the later runs); the low-memory floor 12 288 B; one web reply that runs during the session at most 12 288 B: its
//   own blocks at most 6 KB since the replies are streamed (Z-743: the 1 KB chunk, one section document and the
//   route's work block) plus lwIP's copy of the data in flight, at most the 5 760 B TCP send buffer of the SDK with
//   its segment headers.  26 068 + 12 288 + 12 288 = 50 644 B, rounded up to 51 200 B (the 0.5.3 threshold of 73 728 B
//   counted the 36 304 B of the unstreamed replies).  The start check waits while a web request runs, so it never
//   reads the free RAM of a reply in flight.  Below it the session is not started (MQTT last_error low_memory).
// - log tail across a software restart (Z-881): the 2 KB minimum, as the 8-slot log ring gives it at most 8 lines
//   (8 x about 216 B).
// - web replies (Z-743): chunks of 1 KB; no /api/status reply cache (rule 16: the copy would hold a whole reply of
//   internal RAM), every request streams a new reply.
// - fault notifier: none (feature notify off, operator 2026-11-25), so its sizes are 0 (rule 31). The worst-case
//   internal RAM peak with a single log entry is 50 581 B against about 54 KB free (test/native/diag/
//   test_notify_limits: log in memory 9 585 B, published status block 6 185 B, status head 9 098 B, one publish
//   14 879 B, the GET copy and the outbox message).
// The sizes are checked on the board by the SRAM budget measurement (Z-706).
inline constexpr Limits kLimits_lite{ 2, 0, 20, 20, 80, 0, 0, 4, 0, 8,
                                      6u << 10, 4u << 10, 6u << 10, 12u << 10, 4u << 10,
                                      64, 4, 24u << 10, 1, 6, 2, 512, 64, 8, 700,
                                      BufferLimits{ .telnet_queue_bytes = 800, .mqtt_outbox_bytes = 2048,
                                                    .registry_rows = 16, .registry_blocks = 16,
                                                    .tcp_conns = 2, .http_clients = 3,
                                                    .tcp_frame_bytes = 2048, .generated_file_bytes = 8u << 10,
                                                    .cluplug_file_bytes = 4096, .mqtt_file_bytes = 2048,
                                                    .modbus_file_bytes = 0, .fixed_internal_budget = 8u << 10,
                                                    .mqtt_in_buffer_bytes = 512, .mqtt_out_buffer_bytes = 512,
                                                    .mqtt_start_free_bytes = 50u << 10,
                                                    .http_chunk_bytes = 1024, .status_cache_bytes = 0,
                                                    .log_tail_bytes = 2048,
                                                    .notify_log_entries = 0, .notify_faults_max = 0,
                                                    .notify_outbox = 0 },
                                      512, 250, 10, 2, 24 };

// Display block (Z-578): no display, touch or expander on this board; every value marked absent.
inline constexpr DisplayPlan kDisplay{ .present = false, .expander = false, .width = 0, .height = 0,
                                       .lcd_bounce_lines = 0, .lcd_reset_pulse_ms = 0, .lcd_reset_startup_ms = 0,
                                       .lcd_pclk_hz = 0, .hsync_pulse = 0, .hsync_back = 0, .hsync_front = 0,
                                       .vsync_pulse = 0, .vsync_back = 0, .vsync_front = 0,
                                       .lcd_pclk_active_neg = false,
                                       .touch_addr = kNoDisplayLine, .touch_addr_alt = kNoDisplayLine,
                                       .expander_probe_addr = kNoDisplayLine, .exio_touch_reset = kNoDisplayLine,
                                       .exio_backlight = kNoDisplayLine, .exio_lcd_reset = kNoDisplayLine,
                                       .exio_sd_cs = kNoDisplayLine, .exio_usb_sel = kNoDisplayLine,
                                       .oled_addr = kNoDisplayLine };
static_assert(kDisplay.present == kFeatures_lite.display, "kc868_a8: display block and feature differ");
static_assert(display_timing_ok(kDisplay), "kc868_a8: display timing block invalid");
static_assert((kDisplay.oled_addr != kNoDisplayLine) == kFeatures_lite.oled_service,
              "kc868_a8: OLED address and feature differ");

// Module families (ModuleTypes): only the families of the fixed module set, IO_MODULE_DIN_8, DIGITAL_INPUT_MINI_FM
// and ONE_WIRE (the ONEW_SENSOR objects on the hub); no ANALOG_DIN and no SMART_PANEL_FM_4 (operator 2026-10-18).
// Order: io_din8, din_mini, analog_din, one_wire, smartpanel.
inline constexpr ModuleTypes kModuleTypes_lite{true,true,false,true,false};

// Task stacks (StackPlan, board_memory.h), without PSRAM: every stack is internal RAM, at the sizes of the 0.3.36
// board runs (cluplug 6 KB since 0.3.9, Z-547; httpd 6 KB since 0.3.36: 3 780 B used on the board, static worst
// case 5 840 B, operator 2026-10-17).  No Lua C-stack reserve: no Lua VM on this board.  The static engine sizes are
// checked by the static stack audit (Z-714).  esp-mqtt task 4 KB (Z-742): no TLS on this board; 2 148 B used at most
// over two sessions with a broker restart (2026-10-19, 6 KB stack: 3 996 B left), so 1 948 B stay free.
// portal task 4 KB internal (Z-853, 0.5.26): internal RAM is the only RAM of this board, so the stack is kept small
// (name resolution, HTTP client, answer check; bench measurement Z-856); the task starts at the first due exchange.
inline constexpr StackPlan kStacks{ .grenton = 20u * 1024u, .httpd = 6u * 1024u, .loop_task = 4u * 1024u,
                                    .logcon = 3u * 1024u, .cluplug = 6u * 1024u,
                                    .cluio = 6u * 1024u, .mqtt_client = 4u * 1024u, .tfbus = 4u * 1024u,
                                    .portal = 4u * 1024u,
                                    .psram = false,
                                    .httpd_psram = false, .lua_c_stack_reserve = 0 };

// Free board inputs (plugin channels) the inputs of the DIGITAL_INPUT_MINI_FM take in this order (operator
// 2026-10-18, Z-703): the terminal pins TEM/HUMI 2#, 3#, 4# and the analog inputs A1, A2 as digital inputs.
// TEM/HUMI 1# (GPIO14) carries the 1-Wire bus and is not free.
inline constexpr const char *kFreeInputs[] = { "esp32/gpio13", "esp32/gpio32", "esp32/gpio33", "esp32/gpio34",
                                               "esp32/gpio35" };
// Input ports of DIGITAL_INPUT_MINI_FM (grenton_devices catalogue) in port order.
inline constexpr const char *kMiniInputPorts[] = { "din0", "din1" };

// Fixed module set (operator 2026-10-18, Z-702): one IO_MODULE_DIN_8 with its outputs on the relays K1-K8
// (PCF8574 0x24, instance "rel") and its inputs on DI1-DI8 (PCF8574 0x22, instance "din"), and one
// DIGITAL_INPUT_MINI_FM, the ONE_WIRE hub of every 1-Wire sensor of the board bus, whose inputs take the free board
// inputs in order (din0 GPIO13, din1 GPIO32).  Locked (op. 2026-11-09, Z-936): the names INTERNAL_<type> and every
// port binding cannot be changed from the web page or the API; every binding is locked, ports not listed stay empty.
inline constexpr FixedBinding kDin8Bindings[] = {
  { "dout0", "rel/k1" }, { "dout1", "rel/k2" }, { "dout2", "rel/k3" }, { "dout3", "rel/k4" },
  { "dout4", "rel/k5" }, { "dout5", "rel/k6" }, { "dout6", "rel/k7" }, { "dout7", "rel/k8" },
  { "din0", "din/di1" }, { "din1", "din/di2" }, { "din2", "din/di3" }, { "din3", "din/di4" },
  { "din4", "din/di5" }, { "din5", "din/di6" }, { "din6", "din/di7" }, { "din7", "din/di8" },
};
inline constexpr auto kMiniBindings = in_order_bindings(kMiniInputPorts, kFreeInputs);
inline constexpr FixedModule kFixedModules[] = {
  { "IO_MODULE_DIN_8", "INTERNAL_IO_MODULE_DIN_8", kDin8Bindings,
    static_cast<uint8_t>(sizeof kDin8Bindings / sizeof kDin8Bindings[0]) },
  { "DIGITAL_INPUT_MINI_FM", "INTERNAL_DIGITAL_INPUT_MINI_FM", kMiniBindings.data(),
    static_cast<uint8_t>(kMiniBindings.size()) },
};

// Firmware classes of the board (docs/architektura.md "Build targets"): the lite class only.
inline constexpr ClassSpec kClasses[] = {
  { Firmware::Lite, kFeatures_lite, kLimits_lite, kModuleTypes_lite,
    ModuleSet{ kFixedModules, static_cast<uint8_t>(sizeof kFixedModules / sizeof kFixedModules[0]),
               true, true } },
};

// The spec of this board: no board functions; two board PCF8574 with plugin channels.
inline constexpr BoardDef kBoard{
  "kc868-a8",
  "Kincony KC868-A8",
  Chip::Esp32,
  BusMax{ 0, 1, 0 },
  kPins,
  kPinCount,
  nullptr,
  0,
  kI2cReserved,
  static_cast<uint8_t>(sizeof kI2cReserved / sizeof kI2cReserved[0]),
  kDevices,
  static_cast<uint8_t>(sizeof kDevices / sizeof kDevices[0]),
  kNetifs,
  static_cast<uint8_t>(sizeof kNetifs / sizeof kNetifs[0]),
  kDefaultBuses,
  static_cast<uint8_t>(sizeof kDefaultBuses / sizeof kDefaultBuses[0]),
  kVariants,
  static_cast<uint8_t>(sizeof kVariants / sizeof kVariants[0]),
  RtcLoad::None,
  RtcChip::None,
  kNoTfbus, // no tfbus class
  kClasses,
  static_cast<uint8_t>(sizeof kClasses / sizeof kClasses[0]),
};

// GATE ALARM sizes (docs/gate-alarm/alarm.md 6.2): no GateAlarm class on this board, every size 0.
inline constexpr GateAlarmPlan kGateAlarm{ .devices = 0, .zones = 0, .scenes = 0, .stale_topics = 0, .name_bytes = 0,
                                           .command_queue = 0 };
static_assert(gate_alarm_plan_ok(kGateAlarm, class_index(kBoard, Firmware::GateAlarm) < kBoard.class_count),
              "kc868_a8: GATE ALARM size block invalid");

// The board with its lite class (the class of its variants): the pin lookups below, the tests.
inline constexpr BoardSpec kSpec = resolve(kBoard, kClasses[0]);

static_assert(validate_board(kBoard) == SpecError::Ok, "kc868_a8: board spec breaks a validate() rule");
static_assert(validate_board_stacks(kStacks, kBoard) == StackError::Ok,
              "kc868_a8: stack table breaks a validate_stacks() rule");

} // namespace board_spec::kc868_a8

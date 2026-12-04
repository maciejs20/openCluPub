#pragma once

// Board spec of the Kincony KC868-A8 V1.4 with its module replaced by an ESP32-WROOM-32E-N16R2 (ESP32-D0WDR2-V3, 16 MB
// flash, 2 MB quad PSRAM in the package; operator 2026-12-01), the full class (CLU emulation with the Lua engine): one
// table of the GPIO with their roles, the board PCF8574 expanders (inputs DI1-DI8 and relays K1-K8), network
// interfaces, default plugin buses, features, limits, the module variant, the compiled module families and the fixed
// module set, checked at compile time by validate() (docs/clu-plugins.md 3.1).  The stock 4 MB ESP32-WROOM-32 module
// is no longer a target: the LITE line it ran was removed in 1.36.0 (operator 2026-12-01, Z-987).
// Sources: ESP32 datasheet (GPIO6-11 used by the flash, so not in the table; GPIO34-39 input only without pull-up;
// strapping pins 0, 2, 5, 12, 15; GPIO12 high at reset selects 1.8 V flash), devices.esphome.io kincony-kc868-a8,
// the Kincony hardware design page and the kc868-v3 project (kc868_a8_board.h, kc868pcf.cpp), checked 2026-10-14; the
// KC868-A8 schematic (kincony.com/download/KC868-A8-schematic.pdf, 2021-09-16: IO16 is the 433 MHz receiver net
// through buffer U17, IO17 the LAN8720 RMII clock, the PCF8574 INT line reaches no ESP32 pin, Z-990); ESP-IDF v5.5.4
// components/esp_psram/esp32/esp_psram_impl_quad.c lines 120-121 and 897-905: on the package ESP32-D0WDR2-V3 the
// PSRAM chip select is GPIO16 and its clock is the flash clock GPIO6, so GPIO17 stays the RMII clock.  U17 must be
// removed (or its output isolated) on a board with this module, or the 433 MHz receiver drives the PSRAM chip select;
// it is removed on the operator's board (operator 2026-12-01).  The INT output of the input PCF8574 (0x22) is wired
// to module pin 27, GPIO16 on a WROOM-32E (operator continuity test 2026-12-01): an input change pulls the PSRAM chip
// select low and PSRAM reads 0xFF (1.36.0: a DI1 short crashed the board in notify::take_zone, and PSRAM was not
// found after the reboot).  Firmware cannot make it safe: the INT pin is lifted or its trace cut and left
// unconnected (op. 2026-12-01; inputs polled every 10 ms, no interrupt pin); with it lifted, toggling DI8 kept
// board.psram.found at 2097152 and crash_streak 0 (Z-990).
// GPIO36/39 reach no connector and are not in the table.
// The Ethernet netif values (PHY address 0, no power pin, clock out on GPIO17) come from kc868-v3; 0.3.34 got a link
// and a DHCP lease with them on the board (Z-566).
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
  // GPIO16 is the PSRAM chip select of the ESP32-D0WDR2-V3 package (ESP-IDF esp_psram_impl_quad.c:121); no plugin
  // or driver may touch it.
  { 16, Role::Psram,        kCapNone,     false, "", "PSRAM – CS (moduł N16R2)" },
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

// Inputs DI1-DI8 and relays K1-K8, both active low and without an interrupt pin: the schematic routes no PCF8574
// INT line to the ESP32 (Z-990) and GPIO16 is the PSRAM chip select, so the inputs are read by the pin sampling.
inline constexpr BoardDevice kDevices[] = {
  { "din", "Wejścia DI1–DI8 (PCF8574 0x22)", DeviceKind::Pcf8574, 0x22, true, true, 0xFF, "di", 8 },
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

// ESP32-WROOM-32E-N16R2 (operator 2026-12-01): 16 MB flash, 2 MB quad PSRAM, the 16 MB table of the S3 full boards
// (platform/partitions/16mb_ota.csv: two OTA slots of 5 MB, a LittleFS of 0x5E0000, no assets partition) and their
// file store (512 KB per file, 2 MB for the volumes a: and m:).
inline constexpr Variant kVariant_n16r2{ "n16r2", 16u << 20, 2u << 20, PsramType::Quad, true, 5u << 20, 0x5E0000,
                                         512u << 10, 2u << 20, Firmware::Full };
inline constexpr Variant kVariants[] = { kVariant_n16r2 };

// Order: display, touch, smartpanel, assets, deep_sleep, backlight_channel; wifi, ethernet, mqtt_tls;
// onewire, rs485, modbus, i2c_expander, adc_value; lua, psram; rtc (no RTC chip on this board); eth_spi (off: the
// LAN8720 on the RMII EMAC); clu, tfbus_slave, mqtt (the CLU emulation with MQTT, no TF-Bus module);
// usb_console (off: the log console is UART0); oled_service (off: no SSD1306 service OLED, Z-793);
// ws_push (the WebSocket status push of the web page, operator 2026-11-02: class full); gate_alarm (off: not the
// GATE ALARM class); notify (the fault notifier of the full class).
// Full class only (operator 2026-12-01): the Lua engine with PSRAM; no display, SmartPanel or assets.  No Wi-Fi
// (operator 2026-10-16, kept 2026-12-01): Ethernet with DHCP is the only link, no station and no configuration AP; the
// Wi-Fi link drivers are left out of the build (scripts/build/features.py).  No RS485 and no Modbus (no RS485
// transceiver on the board) and no analog value channels on A1/A2 (operator 2026-10-16).
inline constexpr Features kFeatures_full{false,false,false,false,false,false,false,true,true,
                                         true,false,false,true,false,true,true,false,false,
                                         true,false,true,false,false,true,false,true};

// Order: tfbus_modules, smartpanels, sensors, sensors_per_hub, object_slots, lua_heap_bytes, coroutines,
// mqtt_channels, modbus_channels, log_slots, devices_json_bytes, client_report_bytes, http_config_body_bytes,
// heap_min_free_internal, heap_min_block_internal, mqtt_last_payload_bytes, mqtt_listen_topics,
// script_reserve_internal, req_answer_slots, esp32_channels, pcf_instances, buffers,
// stack_min_free, http_idle_min_permille, pin_sample_ms, fault_instances, fault_entries.
// The values of the S3 full boards (esp32s3_devkit/board_spec.h explains each), except where the 2 MB PSRAM or the
// fixed configuration of this board sets them; provisional until the first board run (docs/testy.md, first run of
// the N16R2 module):
// - Lua heap 1 MB (the S3 boards: 2 MB of 8 MB): half of the 2 MB PSRAM, so the other PSRAM blocks (the telnet
//   queue 10 000 B, the /api/status cache 32 KB, the MQTT picker about 13 KB, the reply chunks, built files and the
//   Grenton TCP frames up to 64 KiB each) keep about 1 MB.
// - 6 ESP32 pin channels (the six terminal and analog pins of kPins) and 2 PCF857x instances (the two board PCF8574,
//   no operator expanders): the configuration of this board is fixed (operator 2026-10-16: nothing is ever added).
// - No Modbus channels or file (no RS485 transceiver).
// - Plugin files 12 KB (the S3 boards: 4 KB): the plugin file writer takes the largest of the plugin, MQTT and Modbus
//   file limits (cfg::kCluPlugWriteMaxBytes), which is 12 KB on the S3 boards through their Modbus file; without
//   Modbus the 1-Wire calibration file of 160 sensors (45 + 160 x 70 = 11 245 B, onewire_model cal_text_max) needs it
//   from this limit.  The blocks are in PSRAM, taken per operation.
// - Config body 48.5 KB: the largest backup, settings 4 KB + MQTT file 8 KB + board, ESP32 and 1-Wire files 12 KB
//   each + 512 B framing (cfg::kHttpBackupBodyBytes; read into PSRAM).
// - SmartPanel 0 (no display, I-28).
// Fault list 8 per code / 64 in total (D8, operator 2026-11-25): the snapshot is in PSRAM.
// Pin sampling (operator 2026-10-19, Z-752; 10 ms operator 2026-10-20, Z-770): the cluplug task samples every input
// pin, the PCF8574 inputs included (no interrupt pin), every 10 ms.
// Web server idle floor 250 per mille (Z-726, the same on every board).  Stack threshold 512 B (AC-11.2).
inline constexpr Limits kLimits_full{ 48, 0, 160, 25, 400, 1u << 20, 256, 16, 0, 1000,
                                      64u << 10, 16u << 10, (48u << 10) + 512u, 24u << 10, 8u << 10,
                                      256, 16, 24u << 10, 4, 6, 2,
                                      BufferLimits{ .telnet_queue_bytes = 10000, .mqtt_outbox_bytes = 8192,
                                                    .registry_rows = 32, .registry_blocks = 32,
                                                    .tcp_conns = 30, .http_clients = 6,
                                                    .tcp_frame_bytes = 65536, .generated_file_bytes = 16u << 10,
                                                    .cluplug_file_bytes = 12288, .mqtt_file_bytes = 8192,
                                                    .modbus_file_bytes = 0,
                                                    .mqtt_in_buffer_bytes = 1024, .mqtt_out_buffer_bytes = 1024,
                                                    .mqtt_start_free_bytes = 32u << 10,
                                                    .http_chunk_bytes = 4096, .status_cache_bytes = 32u << 10,
                                                    .log_tail_bytes = 4096,
                                                    .notify_log_entries = 100, .notify_faults_max = 20,
                                                    .notify_outbox = 16 },
                                      512, 250, 10, 8, 64 };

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
static_assert(kDisplay.present == kFeatures_full.display, "kc868_a8: display block and feature differ");
static_assert(display_timing_ok(kDisplay), "kc868_a8: display timing block invalid");
static_assert((kDisplay.oled_addr != kNoDisplayLine) == kFeatures_full.oled_service,
              "kc868_a8: OLED address and feature differ");

// Module families (ModuleTypes): the families of the fixed module set, IO_MODULE_DIN_8, DIGITAL_INPUT_MINI_FM and
// ONE_WIRE (the ONEW_SENSOR objects on the hub); no ANALOG_DIN and no SMART_PANEL_FM_4 (operator 2026-10-18, kept
// 2026-12-01).
// Order: io_din8, din_mini, analog_din, one_wire, smartpanel.
inline constexpr ModuleTypes kModuleTypes_full{true,true,false,true,false};

// Task stacks (StackPlan, board_memory.h): only the clu (grenton) stack in PSRAM, every other stack in internal RAM
// (op. 2026-12-04, Z-1014, replacing op. 2026-12-01; logcon, cluplug, cluio and mqttio stay internal).  On the plain
// ESP32 the code cannot run from PSRAM, so every flash read or write through the flash driver (LittleFS, NVS) turns the
// cache off and ESP-IDF v5.5.4 asserts that the calling task's stack is internal (components/spi_flash/
// cache_utils.c:56-64 and :125-127); the clu task reads and writes the project files, so its esp_partition calls go
// through the flash I/O task of espPlatform (platform/docs/contract.md §32; flash_proxy true here).  The SDK package
// allows a PSRAM stack on esp32 since panel.10 (CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM).  The sizes of the S3 full
// boards (KC868-A2v3, DevKitC: grenton 24 KB with the 10 KB Lua C-stack reserve, httpd 8 KB, loopTask 8 KB,
// logcon 4 KB, cluplug and cluio 6 KB, esp-mqtt 6 KB for the TLS handshake, tfbus and portal 4 KB): the 1.36.0
// build takes 53 628 B of static internal RAM and its DRAM heap starts at 0x3FFCACE0 (about 210 KB at boot) for
// them; to be resized from the free stack figures of the first board run (docs/testy.md 253, Z-996).  The malloc
// PSRAM threshold is 512 B (op. 2026-12-04, Z-1014: the internal RAM is about 100 KB free after start; the audit of
// the 513-1024 B plain allocations is in Z-1014), so the esp-mqtt buffers and the httpd header scratch of 1024 B move
// to PSRAM.
inline constexpr StackPlan kStacks{ .grenton = 24u * 1024u, .httpd = 8u * 1024u, .loop_task = 8u * 1024u,
                                    .logcon = 4u * 1024u, .cluplug = 6u * 1024u,
                                    .cluio = 6u * 1024u, .mqtt_client = 6u * 1024u, .tfbus = 4u * 1024u,
                                    .portal = 4u * 1024u,
                                    .psram = false, .grenton_psram = true,
                                    .httpd_psram = false, .lua_c_stack_reserve = 10u * 1024u,
                                    .malloc_extmem_threshold = 512u };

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

// Firmware classes of the board (docs/architektura.md "Build targets"): the full class only (operator 2026-12-01).
inline constexpr ClassSpec kClasses[] = {
  { Firmware::Full, kFeatures_full, kLimits_full, kModuleTypes_full,
    // Locked, factory inputs, open: own modules may follow the fixed ones like on the other fixed-I/O boards
    // (Z-1010, op. 2026-12-03; the closed set was left from the LITE line).
    ModuleSet{ kFixedModules, static_cast<uint8_t>(sizeof kFixedModules / sizeof kFixedModules[0]),
               true, true, true } },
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
  OutputKind::Relay, // the relays K1-K8 of the "rel" PCF8574 (op. 2026-11-29: "Przekaźnik K1")
  kNoTfbusIo8, // no IO_MODULE_DIN_8 model in a tfbus image
  false, // no automatic CPU clock: the RMII EMAC keeps APB_FREQ_MAX, so 240 MHz (Z-1014)
};

// GATE ALARM sizes (docs/gate-alarm/alarm.md 6.2): no GateAlarm class on this board, every size 0.
inline constexpr GateAlarmPlan kGateAlarm{ .devices = 0, .zones = 0, .scenes = 0, .stale_topics = 0, .name_bytes = 0,
                                           .command_queue = 0 };
static_assert(gate_alarm_plan_ok(kGateAlarm, class_index(kBoard, Firmware::GateAlarm) < kBoard.class_count),
              "kc868_a8: GATE ALARM size block invalid");

// The board with its full class (the class of its variants): the pin lookups below, the tests.
inline constexpr BoardSpec kSpec = resolve(kBoard, kClasses[0]);

static_assert(validate_board(kBoard) == SpecError::Ok, "kc868_a8: board spec breaks a validate() rule");
static_assert(validate_board_stacks(kStacks, kBoard) == StackError::Ok,
              "kc868_a8: stack table breaks a validate_stacks() rule");

} // namespace board_spec::kc868_a8

#pragma once

// Board spec of the Espressif ESP32-S3-DevKitC-1 with the ESP32-S3-WROOM-1-N16R8 module: a bare development
// board without display, touch, SmartPanel and assets.  One table of all GPIO with their roles, network
// interface, default plugin buses, features, limits and the module variant, checked at compile time by
// validate() (docs/clu-plugins.md 3.1).
// Sources: ESP32-S3 datasheet (strapping pins 0, 3, 45, 46; USB-Serial-JTAG on GPIO19/20; ADC1 = GPIO1-10,
// ADC2 = GPIO11-20 not usable while Wi-Fi runs; JTAG on GPIO39-42), ESP32-S3-WROOM-1 datasheet (GPIO26-32 used by
// flash/PSRAM and therefore not in the table, GPIO35-37 used by the octal PSRAM of the R8 modules), DevKitC-1 user
// guide (BOOT button on GPIO0, console UART0 on GPIO43/44 through the USB-UART bridge, RGB LED on GPIO48 in v1.0 and
// on GPIO38 in v1.1).
//
// Only types and constants: include from any task.  The types come from lib/core/board_spec; lib/ never includes
// src/.

#include "board_memory.h"
#include "board_types.h"
#include "board_validate.h"

#include <cstdint>

namespace board_spec::esp32s3_devkit
{

using namespace board_model;

// Capabilities of a general pin: digital in/out, 1-Wire, UART and own I2C bus.
inline constexpr PinCap kCapGpio = kCapDin | kCapDout | kCapOneWire | kCapUartTx | kCapUartRx | kCapI2c;
// General pin with ADC1 (usable together with Wi-Fi).
inline constexpr PinCap kCapAdc1 = kCapGpio | kCapAin;

// ---------------------------------------------------------------------------
// GPIO table
// ---------------------------------------------------------------------------
// Columns: gpio, role, caps (0 when role != None), strapping, connector, reason (Polish, shown in the web UI).
// All GPIO of the ESP32-S3 from 0 to 48 without 22..25 (absent on the chip) and 26..32 (flash/PSRAM of the
// module), sorted by GPIO number.  GPIO11-20 have only ADC2, which Wi-Fi takes, so no analog input there.
inline constexpr BoardPin kPins[] = {
  // gpio role           caps      strap  connector  reason (Polish, web UI)
  { 0,  Role::Button,   kCapNone, true,  "", "przycisk BOOT – tryb serwisowy" },
  { 1,  Role::None,     kCapAdc1, false, "", "" },
  { 2,  Role::None,     kCapAdc1, false, "", "" },
  { 3,  Role::None,     kCapDin | kCapAin | kCapUartRx, true, "", "pin JTAG – tylko wejście" },
  { 4,  Role::None,     kCapAdc1, false, "", "" },
  { 5,  Role::None,     kCapAdc1, false, "", "" },
  { 6,  Role::None,     kCapAdc1, false, "", "" },
  { 7,  Role::None,     kCapAdc1, false, "", "" },
  { 8,  Role::None,     kCapAdc1, false, "", "" },
  { 9,  Role::None,     kCapAdc1, false, "", "" },
  { 10, Role::None,     kCapAdc1, false, "", "" },
  { 11, Role::None,     kCapGpio, false, "", "" },
  { 12, Role::None,     kCapGpio, false, "", "" },
  { 13, Role::None,     kCapGpio, false, "", "" },
  { 14, Role::None,     kCapGpio, false, "", "" },
  { 15, Role::None,     kCapGpio, false, "", "" },
  { 16, Role::None,     kCapGpio, false, "", "" },
  { 17, Role::None,     kCapGpio, false, "", "" },
  { 18, Role::None,     kCapGpio, false, "", "" },
  { 19, Role::UsbJtag,  kCapNone, false, "", "USB D− (USB-Serial-JTAG)" },
  { 20, Role::UsbJtag,  kCapNone, false, "", "USB D+ (USB-Serial-JTAG)" },
  { 21, Role::None,     kCapGpio, false, "", "" },
  { 35, Role::Psram,    kCapNone, false, "", "pamięć PSRAM (moduł R8)" },
  { 36, Role::Psram,    kCapNone, false, "", "pamięć PSRAM (moduł R8)" },
  { 37, Role::Psram,    kCapNone, false, "", "pamięć PSRAM (moduł R8)" },
  { 38, Role::None,     kCapGpio, false, "dioda RGB (v1.1: 38, v1.0: 48) obciąża linię", "" },
  // GPIO39-42 are the JTAG pins; free while the debugger uses USB-Serial-JTAG.
  { 39, Role::None,     kCapGpio, false, "", "" },
  { 40, Role::None,     kCapGpio, false, "", "" },
  { 41, Role::None,     kCapGpio, false, "", "" },
  { 42, Role::None,     kCapGpio, false, "", "" },
  { 43, Role::Uart0Tx,  kCapNone, false, "", "UART0 TXD → mostek USB-UART (konsola)" },
  { 44, Role::Uart0Rx,  kCapNone, false, "", "UART0 RXD ← mostek USB-UART (konsola)" },
  { 45, Role::Strap,    kCapNone, true,  "", "pin rozruchowy (napięcie flash)" },
  { 46, Role::Strap,    kCapNone, true,  "", "pin rozruchowy (tryb rozruchu)" },
  { 47, Role::None,     kCapGpio, false, "", "" },
  { 48, Role::None,     kCapGpio, false, "dioda RGB (v1.1: 38, v1.0: 48) obciąża linię", "" },
};

// Number of entries in kPins.
inline constexpr uint8_t kPinCount = static_cast<uint8_t>(sizeof kPins / sizeof kPins[0]);

// ---------------------------------------------------------------------------
// Network, default buses, variants, features, limits
// ---------------------------------------------------------------------------
// Wi-Fi of the ESP32-S3 only.
inline constexpr NetIf kNetifs[] = { { NetKind::WifiNative } };

// Factory buses, all disabled: 1-Wire on GPIO4, RS485 on UART1 (TX 17, RX 18, DE 16), own I2C on GPIO8/9.
inline constexpr DefaultBus kDefaultBuses[] = {
  { BusKind::OneWire, "ow1", false, 4, 0xFF, 0xFF, 0 },
  { BusKind::Uart, "rs485", false, 17, 18, 16, 1 },
  { BusKind::I2c, "i2c1", false, 8, 9, 0xFF, 0 },
};

// ESP32-S3-WROOM-1-N16R8: 16 MB flash, 8 MB octal PSRAM, OTA with 5 MB app slots, no assets partition.
inline constexpr Variant kVariant_n16r8{ "n16r8", 16u << 20, 8u << 20, PsramType::Octal, true, 5u << 20,
                                         0x5E0000, 512u << 10, 2u << 20, Firmware::Full };
// The gatealarm image of the same module (docs/gate-alarm/alarm.md 1.3): the same flash, PSRAM and partitions.
inline constexpr Variant kVariant_n16r8_gatealarm{ "n16r8_gatealarm", 16u << 20, 8u << 20, PsramType::Octal, true,
                                                  5u << 20, 0x5E0000, 512u << 10, 2u << 20, Firmware::GateAlarm };
static_assert(kVariant_n16r8_gatealarm.flash_bytes == kVariant_n16r8.flash_bytes &&
                  kVariant_n16r8_gatealarm.psram_bytes == kVariant_n16r8.psram_bytes &&
                  kVariant_n16r8_gatealarm.psram == kVariant_n16r8.psram &&
                  kVariant_n16r8_gatealarm.ota == kVariant_n16r8.ota &&
                  kVariant_n16r8_gatealarm.app_slot_bytes == kVariant_n16r8.app_slot_bytes &&
                  kVariant_n16r8_gatealarm.fs_bytes == kVariant_n16r8.fs_bytes &&
                  kVariant_n16r8_gatealarm.tftp_file_bytes == kVariant_n16r8.tftp_file_bytes &&
                  kVariant_n16r8_gatealarm.tftp_store_bytes == kVariant_n16r8.tftp_store_bytes,
              "esp32s3_devkit: the gatealarm variant has the module facts of n16r8");
inline constexpr Variant kVariants[] = { kVariant_n16r8, kVariant_n16r8_gatealarm };

// Order: display, touch, smartpanel, assets, deep_sleep, backlight_channel; wifi, ethernet, mqtt_tls;
// onewire, rs485, modbus, i2c_expander, adc_value; lua, psram (the Lua engine, PSRAM on every variant); rtc (no
// RTC chip on this board); eth_spi (no Ethernet);
// clu, tfbus_slave, mqtt (the CLU emulation with MQTT, no TF-Bus module);
// usb_console (off: the log console is UART0 or none); oled_service (off: no SSD1306 service OLED, Z-793);
// ws_push (the WebSocket status push of the web page, operator 2026-11-02: classes full and tfbus);
// gate_alarm (off: not the GATE ALARM class); notify (the fault notifier).
inline constexpr Features kFeatures_full{false,false,false,false,false,false,true,false,true,
                                         true,true,true,true,true,true,true,false,false,
                                         true,false,true,false,false,true,false,true};

// Order: tfbus_modules, smartpanels, sensors, sensors_per_hub, object_slots, lua_heap_bytes, coroutines,
// mqtt_channels, modbus_channels, log_slots, devices_json_bytes, client_report_bytes, http_config_body_bytes,
// heap_min_free_internal, heap_min_block_internal, mqtt_last_payload_bytes, mqtt_listen_topics,
// script_reserve_internal, req_answer_slots, esp32_channels, pcf_instances, buffers,
// stack_min_free, http_idle_min_permille, pin_sample_ms, fault_instances, fault_entries.
// Fault list 8 per code / 64 in total (D8, operator 2026-11-25): the snapshot is in PSRAM; 8 covers the per-device
// codes of one kind (buses, expanders, tasks) on these boards.
// Pin sampling (operator 2026-10-19, Z-752; 10 ms operator 2026-10-20, Z-770): the cluplug task samples every input
// pin every 10 ms.
// Web server idle floor 250 per mille (Z-726, the same on every board): back-to-back clients pause httpd until a
// quarter of its core (core 0) is idle again for cluplug, cluio, logcon (priority 1) and the watched idle task.
// Stack threshold 512 B: the acceptance run requires more than 512 B free on every task (AC-11.2).
// Buffers (BufferLimits), the values of 0.5.1 (app_config.h before 0.5.2): the CLU telnet queue of 10 000 B, an 8 KB
// MQTT outbox, 32 + 32 memory registry rows, 30 Grenton TCP 2001 connections like the CLU and 6 web clients (the
// lwIP budget of the 48-socket SDK, Z-877, 0.5.49) and frames up to the CLU's 64 KiB, built
// files up to 16 KB, plugin files of 4 KB (a 4096-bit PEM CA fits), the MQTT file of 8 KB (16 channels at every
// maximum take about 7.2 KB) and the Modbus file of 12 KB (32 channels, about 10.1 KB).  All in PSRAM, so no internal
// budget.  esp-mqtt receive and send buffers 1 024 B each and the client task stack 6 KB (the values of 0.5.2; the TLS
// handshake runs on that stack).  MQTT start threshold 32 KB (Z-742): the 24 KB low-memory floor plus the session's
// internal share, estimated at 8 KB here (not measured on an S3 board: the 6 KB task stack, the socket and the
// client blocks below the 1 KB malloc threshold; the plugin state and the event queue are in PSRAM; the KC868-A8
// takes 24 388 B with everything internal), so it only refuses a heap already near the floor.
// Web replies (Z-743): chunks of 4 KB in PSRAM (an 8 KB /api/status reply goes out in two sends) and the
// /api/status reply cache of Z-726 for replies up to 32 KB (PSRAM; the 0.5.3 cache had no bound).
// The script reserve only bounds the per-object blocks that fall back to internal RAM when PSRAM is full (the Lua
// heap is in PSRAM): the low-memory restart threshold.
// No display: no SmartPanel module (I-28).
// MQTT picker memory (PSRAM): the whole message (cfg::kMqttPayloadMax) of 16 channels and of 16 listen topics, about
// 13 KB with the topics.
inline constexpr Limits kLimits_full{ 48, 0, 160, 25, 400, 2u << 20, 256, 16, 32, 1000,
                                      64u << 10, 16u << 10, 36u << 10, 24u << 10, 8u << 10,
                                      256, 16, 24u << 10, 4, 8, 10,
                                      BufferLimits{ .telnet_queue_bytes = 10000, .mqtt_outbox_bytes = 8192,
                                                    .registry_rows = 32, .registry_blocks = 32,
                                                    .tcp_conns = 30, .http_clients = 6,
                                                    .tcp_frame_bytes = 65536, .generated_file_bytes = 16u << 10,
                                                    .cluplug_file_bytes = 4096, .mqtt_file_bytes = 8192,
                                                    .modbus_file_bytes = 12288,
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
static_assert(kDisplay.present == kFeatures_full.display, "esp32s3_devkit: display block and feature differ");
static_assert(display_timing_ok(kDisplay), "esp32s3_devkit: display timing block invalid");
static_assert((kDisplay.oled_addr != kNoDisplayLine) == kFeatures_full.oled_service,
              "esp32s3_devkit: OLED address and feature differ");

// Module families (ModuleTypes): every catalogue type is compiled; the module list is configured on the web page.
// Order: io_din8, din_mini, analog_din, one_wire, smartpanel.
inline constexpr ModuleTypes kModuleTypes_full{true,true,true,true,true};

// Gatealarm class (docs/gate-alarm/alarm.md 1.3, 7.2 G6, 9.1): the CLU_GATE_ALARM identity in the Lua engine; the
// network, RTC, console, service screen and status push of the full class; no TF-Bus modules, SmartPanel or Modbus
// (D8); RS-485, 1-Wire, I2C expanders and analog inputs off: their plugins feed module ports and the class has no
// module objects (the board check allows them, op. 2026-12-04).  mqtt on: the alarm gateway uses the broker
// session of the MQTT plugin with the slot receive path and no channels (6.2, 6.4); mqtt_tls off: the CA file of
// "mqtts://" belongs to the channel file code, which the image does not link (Z-594).
// Order: as kFeatures_full.
inline constexpr Features kFeatures_gatealarm{false,false,false,false,false,false,true,false,false,
                                              false,false,false,false,false,true,true,false,false,
                                              true,false,true,false,false,true,true,true};

// Limits of the gatealarm class: the full values without TF-Bus modules (0) and Modbus (channels and file 0, rule
// 16); MQTT receive buffer 1 536 B: the longest gateway PUBLISH (topic 172 B, payload 1 024 B, 1 203 B with its
// header, cfg::kGateAlarm*) arrives whole; the config body is the settings plus the largest map file of the backup
// (60.5 KB: settings 4 KB + map 48 KB + board and ESP32 plugin files 4 KB each + 512 B framing, D12, M2;
// cfg::kHttpOwnBackupBytes; read into PSRAM).  No 1-Wire: one
// sensor and one per hub, the least the backup format takes (its thermometer
// table is sized by the limit on every image, G6, and its correction file must fit the plugin file writer).
inline constexpr Limits kLimits_gatealarm{ 0, 0, 1, 1, 400, 2u << 20, 256, 16, 0, 1000,
                                           64u << 10, 16u << 10, (60u << 10) + 512u, 24u << 10, 8u << 10,
                                           256, 16, 24u << 10, 4, 8, 10,
                                           BufferLimits{ .telnet_queue_bytes = 10000, .mqtt_outbox_bytes = 8192,
                                                         .registry_rows = 32, .registry_blocks = 32,
                                                         .tcp_conns = 30, .http_clients = 6,
                                                         .tcp_frame_bytes = 65536, .generated_file_bytes = 16u << 10,
                                                         .cluplug_file_bytes = 4096, .mqtt_file_bytes = 8192,
                                                         .modbus_file_bytes = 0,
                                                         .mqtt_in_buffer_bytes = 1536, .mqtt_out_buffer_bytes = 1024,
                                                         .mqtt_start_free_bytes = 32u << 10,
                                                         .http_chunk_bytes = 4096, .status_cache_bytes = 32u << 10,
                                                         .log_tail_bytes = 4096,
                                                         .notify_log_entries = 100, .notify_faults_max = 20,
                                                         .notify_outbox = 16 },
                                           512, 250, 10, 8, 64 };

// Module families of the gatealarm class: none (no TF-Bus module).
inline constexpr ModuleTypes kModuleTypes_gatealarm{false,false,false,false,false};

// Task stacks (StackPlan, board_memory.h), with PSRAM: the sizes measured on the Waveshare board, the same ESP32-S3
// module class (cfg comments in app_config.h); grenton, logcon, cluplug and cluio in PSRAM, httpd internal
// (its handlers map flash: self-test, OTA; operator 2026-10-16).  Lua reserve 10 KB on the 24 KB grenton stack
// (operator 2026-10-16, Z-557).
// portal task 4 KB in internal RAM on every board (Z-878, 0.5.47): its TCP connect computes the sequence number
// in the calling task and lwIP asserts that this stack is not in PSRAM; 4 KB as on the KC868-A8 (1 432 B free
// measured there 2026-10-29, Z-856).
inline constexpr StackPlan kStacks{ .grenton = 24u * 1024u, .httpd = 8u * 1024u, .loop_task = 8u * 1024u,
                                    .logcon = 4u * 1024u, .cluplug = 6u * 1024u,
                                    .cluio = 6u * 1024u, .mqtt_client = 6u * 1024u, .tfbus = 4u * 1024u,
                                    .portal = 4u * 1024u,
                                    .psram = true, .grenton_psram = false,
                                    .httpd_psram = false, .lua_c_stack_reserve = 10u * 1024u,
                                    .malloc_extmem_threshold = 1024u };

// Firmware classes of the board (docs/architektura.md "Build targets"): full and gatealarm.
inline constexpr ClassSpec kClasses[] = {
  { Firmware::Full, kFeatures_full, kLimits_full, kModuleTypes_full,
    // module list configured on the web page
    ModuleSet{ nullptr, 0, false, false } },
  { Firmware::GateAlarm, kFeatures_gatealarm, kLimits_gatealarm, kModuleTypes_gatealarm,
    ModuleSet{ nullptr, 0, false, false } },
};

// The spec of this board: no board functions, no board I2C chips, no plugin devices.
inline constexpr BoardDef kBoard{
  "esp32s3-devkit",
  "ESP32-S3 DevKitC-1 (N16R8)",
  Chip::Esp32S3,
  BusMax{ 2, 4, 2 },
  kPins,
  kPinCount,
  nullptr,
  0,
  nullptr,
  0,
  nullptr,
  0,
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
  OutputKind::None, // no fixed outputs
  kNoTfbusIo8, // no IO_MODULE_DIN_8 model in a tfbus image
  true, // the cpu_clock setting "auto" lowers the CPU clock
};

// GATE ALARM sizes of the gatealarm class (docs/gate-alarm/alarm.md 6.2 proposal): 128 devices (77 device ids seen
// on the observed hub, with room), 32 zones (beWave arming profiles, SatelZone), 56 scenes (the scene range 201-256
// of spec 2.5), 16 stale duplicate state topics, names up to 96 bytes (the topic limit of spec 6.2) and a command
// queue 16 deep (spec D13).
inline constexpr GateAlarmPlan kGateAlarm{ .devices = 128, .zones = 32, .scenes = 56, .stale_topics = 16,
                                           .name_bytes = 96, .command_queue = 16 };
static_assert(gate_alarm_plan_ok(kGateAlarm, class_index(kBoard, Firmware::GateAlarm) < kBoard.class_count),
              "esp32s3_devkit: GATE ALARM size block invalid");

// The board with its full class (the class of its variants): the pin lookups below, the tests.
inline constexpr BoardSpec kSpec = resolve(kBoard, kClasses[0]);

static_assert(validate_board(kBoard) == SpecError::Ok, "esp32s3_devkit: board spec breaks a validate() rule");
static_assert(validate_board_stacks(kStacks, kBoard) == StackError::Ok,
              "esp32s3_devkit: stack table breaks a validate_stacks() rule");

} // namespace board_spec::esp32s3_devkit

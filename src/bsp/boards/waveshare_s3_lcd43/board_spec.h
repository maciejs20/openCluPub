#pragma once

// Board spec of the Waveshare ESP32-S3-Touch-LCD-4.3 (variant without "B"): the one table of all
// GPIO with their roles, the board functions (pins free only in some modes), the I2C addresses
// taken by the board chips, network interface, default plugin bus, features, limits and module
// variants, checked at compile time by validate() (docs/clu-plugins.md 3.1).
// Sources: Waveshare schematic, documentation and example code, measurements on the board
// (HARDWARE.md ch. 2.3, which shows the same table).  GPIO numbers appear only in src/bsp/boards/;
// src/bsp/board.h derives the bsp constants from this spec with pin_of().
//
// Only types and constants: include from any task.  The types come from lib/core/board_spec, so the
// plugin logic in lib/ uses the same structures; lib/ never includes src/.

#include "board_lookup.h"
#include "board_memory.h"
#include "board_types.h"
#include "board_validate.h"

#include <cstdint>

namespace board_spec::waveshare_s3_lcd43
{

using namespace board_model;

// ---------------------------------------------------------------------------
// GPIO table
// ---------------------------------------------------------------------------
// Columns: gpio, role, caps (0 when role != None), strapping, connector, reason (Polish, shown in
// the web UI), line.  `line` orders the pins of a multi-pin role: LcdData = D0..D15 of the RGB bus
// in the order the LCD driver takes them (D0..D4 = B3..B7, D5..D10 = G2..G7, D11..D15 = R3..R7);
// SdSpi = kSdLineMosi / kSdLineSck / kSdLineMiso.  Single-pin roles and free pins use 0.
// All GPIO of the ESP32-S3 from 0 to 48 without 22..37 (absent or used by flash/PSRAM in the
// WROOM-1 module), sorted by GPIO number.
inline constexpr BoardPin kPins[] = {
  // gpio role           caps      strap  connector         reason (Polish, web UI)            line
  { 0,  Role::LcdData,  kCapNone, true,  "",              "ekran RGB – G3 (DATA6); pin rozruchowy (BOOT)", 6 },
  { 1,  Role::LcdData,  kCapNone, false, "",              "ekran RGB – R3 (DATA11)", 11 },
  { 2,  Role::LcdData,  kCapNone, false, "",              "ekran RGB – R4 (DATA12)", 12 },
  { 3,  Role::LcdVsync, kCapNone, true,  "",              "ekran RGB – VSYNC; pin rozruchowy (JTAG)" },
  { 4,  Role::TouchInt, kCapNone, false,
      "", "GT911 INT; RTC GPIO – źródło wybudzenia z głębokiego snu" },
  { 5,  Role::LcdDe,    kCapNone, false, "",              "ekran RGB – DE" },
  { 6,  Role::None,     kCapDin | kCapDout | kCapAin | kCapOneWire, false, "Sensor (HY2.0 3P)", "" },
  { 7,  Role::LcdPclk,  kCapNone, false, "",              "ekran RGB – PCLK" },
  { 8,  Role::I2cSda,   kCapNone, false, "I2C (HY2.0 4P)", "magistrala I2C – SDA" },
  { 9,  Role::I2cScl,   kCapNone, false, "I2C (HY2.0 4P)", "magistrala I2C – SCL" },
  { 10, Role::LcdData,  kCapNone, false, "",              "ekran RGB – B7 (DATA4)", 4 },
  { 11, Role::SdSpi,    kCapNone, false,
      "microSD (gniazdo)", "microSD MOSI; podciąganie 10 kΩ na płytce", kSdLineMosi },
  { 12, Role::SdSpi,    kCapNone, false,
      "microSD (gniazdo)", "microSD SCK; podciąganie 10 kΩ na płytce", kSdLineSck },
  { 13, Role::SdSpi,    kCapNone, false,
      "microSD (gniazdo)", "microSD MISO; podciąganie 10 kΩ na płytce", kSdLineMiso },
  { 14, Role::LcdData,  kCapNone, false, "",              "ekran RGB – B3 (DATA0)", 0 },
  { 15, Role::Rs485Tx,  kCapNone, false, "",              "RS485 TXD przez SP3485 – nie jako GPIO" },
  { 16, Role::Rs485Rx,  kCapNone, false, "",              "RS485 RXD przez SP3485 – nie jako GPIO" },
  { 17, Role::LcdData,  kCapNone, false, "",              "ekran RGB – B6 (DATA3)", 3 },
  { 18, Role::LcdData,  kCapNone, false, "",              "ekran RGB – B5 (DATA2)", 2 },
  { 19, Role::UsbCan,   kCapNone, false, "",              "USB D− albo CAN RX – nieużywane (decyzja 2026-10-09)" },
  { 20, Role::UsbCan,   kCapNone, false, "",              "USB D+ albo CAN TX – nieużywane (decyzja 2026-10-09)" },
  { 21, Role::LcdData,  kCapNone, false, "",              "ekran RGB – G7 (DATA10)", 10 },
  { 38, Role::LcdData,  kCapNone, false, "",              "ekran RGB – B4 (DATA1)", 1 },
  { 39, Role::LcdData,  kCapNone, false, "",              "ekran RGB – G2 (DATA5)", 5 },
  { 40, Role::LcdData,  kCapNone, false, "",              "ekran RGB – R7 (DATA15)", 15 },
  { 41, Role::LcdData,  kCapNone, false, "",              "ekran RGB – R6 (DATA14)", 14 },
  { 42, Role::LcdData,  kCapNone, false, "",              "ekran RGB – R5 (DATA13)", 13 },
  { 43, Role::Uart0Tx,  kCapNone, false, "",              "UART0 TXD → CH343P (konsola USB-C #1)" },
  { 44, Role::Uart0Rx,  kCapNone, false, "",              "UART0 RXD ← CH343P (konsola USB-C #1)" },
  { 45, Role::LcdData,  kCapNone, true,
      "", "ekran RGB – G4 (DATA7); pin rozruchowy (napięcie flash)", 7 },
  { 46, Role::LcdHsync, kCapNone, true,  "",              "ekran RGB – HSYNC; pin rozruchowy" },
  { 47, Role::LcdData,  kCapNone, false, "",              "ekran RGB – G6 (DATA9)", 9 },
  { 48, Role::LcdData,  kCapNone, false, "",              "ekran RGB – G5 (DATA8)", 8 },
};

// Number of entries in kPins.
inline constexpr uint8_t kPinCount = static_cast<uint8_t>(sizeof kPins / sizeof kPins[0]);

// Returns the GPIO of the table pin with `role` and `line` (0xFF when none); used before kSpec exists.
constexpr uint8_t table_pin(Role role, uint8_t line)
{
  for (uint8_t i = 0; i < kPinCount; ++i)
  {
    if (kPins[i].role == role && kPins[i].line == line)
    {
      return kPins[i].gpio;
    }
  }
  return 0xFF;
}

// ---------------------------------------------------------------------------
// Board functions (pins free only in mode "gpio")
// ---------------------------------------------------------------------------
// microSD: "gpio" first = default (operator decision 2026-10-09: the card is not used, GPIO11-13
// are free).  The pins are the SdSpi pins of the table, in line order.
inline constexpr const char *kSdModes[] = { "gpio", "sd" };
inline constexpr uint8_t kSdPins[] = { table_pin(Role::SdSpi, kSdLineMosi), table_pin(Role::SdSpi, kSdLineSck),
                                       table_pin(Role::SdSpi, kSdLineMiso) };

inline constexpr BoardFunction kFunctions[] = {
  {
    "sd",
    "microSD",
    kSdModes,
    2,
    kSdPins,
    3,
    // 10 kOhm pull-ups on the board: digital in/out and I2C (the S3 GPIO matrix routes I2C to any pin; supervisor
    // decision 2026-10-15, Z-512); no ADC on GPIO11-13.
    static_cast<PinCap>(kCapDin | kCapDout | kCapI2c),
    "podciąganie 10 kΩ na płytce; dostęp tylko przez gniazdo karty (adapter microSD → przewody)",
  },
};

inline constexpr uint8_t kFunctionCount = static_cast<uint8_t>(sizeof kFunctions / sizeof kFunctions[0]);

// ---------------------------------------------------------------------------
// I2C addresses taken by the board chips (measured 2026-10-09, firmware 0.1.86, Z-18)
// ---------------------------------------------------------------------------
inline constexpr I2cRange kI2cReserved[] = {
  { 0x14, 0x14, "GT911 (dotyk, adres zapasowy)" },
  { 0x20, 0x27, "CH422G (ekspander płytki)" },
  { 0x30, 0x3F, "CH422G (ekspander płytki)" },
  { 0x5D, 0x5D, "GT911 (dotyk)" },
};

// ---------------------------------------------------------------------------
// Network, default bus, variants, features, limits
// ---------------------------------------------------------------------------
// Wi-Fi of the ESP32-S3 only.
inline constexpr NetIf kNetifs[] = { { NetKind::WifiNative } };

// 1-Wire on the Sensor connector, disabled in the factory configuration.
inline constexpr DefaultBus kDefaultBuses[] = { { BusKind::OneWire, "ow1", false, 6, 0xFF, 0xFF, 0 } };

// ESP32-S3-WROOM-1-N16R8: 16 MB flash, 8 MB octal PSRAM, OTA with 5 MB app slots.
inline constexpr Variant kVariant_n16r8{ "n16r8", 16u << 20, 8u << 20, PsramType::Octal, true, 5u << 20,
                                         0x3E0000, 512u << 10, 2u << 20, Firmware::Full };
inline constexpr Variant kVariants[] = { kVariant_n16r8 };

// Order: display, touch, smartpanel, assets, deep_sleep, backlight_channel; wifi, ethernet, mqtt_tls;
// onewire, rs485, modbus, i2c_expander, adc_value; lua, psram (the Lua engine, PSRAM on every variant); rtc (no
// RTC chip on this board); eth_spi (no Ethernet);
// clu, tfbus_slave, mqtt (the CLU emulation with MQTT, no TF-Bus module);
// usb_console (off: the log console is UART0 or none); oled_service (off: no SSD1306 service OLED, Z-793);
// ws_push (the WebSocket status push of the web page, operator 2026-11-02); gate_alarm (off: not the GATE ALARM
// class); notify (the fault notifier).
inline constexpr Features kFeatures_full{true,true,true,true,true,true,true,false,true,
                                         true,true,true,true,true,true,true,false,false,
                                         true,false,true,false,false,true,false,true};

// Order: tfbus_modules, smartpanels, sensors, sensors_per_hub, object_slots, lua_heap_bytes, coroutines,
// mqtt_channels, modbus_channels, log_slots, devices_json_bytes, client_report_bytes, http_config_body_bytes,
// heap_min_free_internal, heap_min_block_internal, mqtt_last_payload_bytes, mqtt_listen_topics,
// script_reserve_internal, req_answer_slots, esp32_channels, pcf_instances, script_line_bytes,
// static_anomalies, static_waits, static_text_max, buffers,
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
// Lua engine: the static engine sizes (script_line_bytes to static_text_max) are 0, that engine is not compiled.
// The script reserve only bounds the per-object blocks that fall back to internal RAM when PSRAM is full (the Lua
// heap is in PSRAM): the low-memory restart threshold.
// MQTT picker memory (PSRAM): the whole message (cfg::kMqttPayloadMax) of 16 channels and of 16 listen topics, about
// 13 KB with the topics.
inline constexpr Limits kLimits_full{ 48, 1, 160, 20, 400, 2u << 20, 256, 16, 32, 1000,
                                      64u << 10, 16u << 10, 36u << 10, 24u << 10, 8u << 10,
                                      256, 16, 24u << 10, 4, 8, 10, 0, 0, 0, 0,
                                      BufferLimits{ .telnet_queue_bytes = 10000, .mqtt_outbox_bytes = 8192,
                                                    .registry_rows = 32, .registry_blocks = 32,
                                                    .tcp_conns = 30, .http_clients = 6,
                                                    .tcp_frame_bytes = 65536, .generated_file_bytes = 16u << 10,
                                                    .cluplug_file_bytes = 4096, .mqtt_file_bytes = 8192,
                                                    .modbus_file_bytes = 12288, .fixed_internal_budget = 0,
                                                    .mqtt_in_buffer_bytes = 1024, .mqtt_out_buffer_bytes = 1024,
                                                    .mqtt_start_free_bytes = 32u << 10,
                                                    .http_chunk_bytes = 4096, .status_cache_bytes = 32u << 10,
                                                    .log_tail_bytes = 4096,
                                                    .notify_log_entries = 100, .notify_faults_max = 20,
                                                    .notify_outbox = 16 },
                                      512, 250, 10, 8, 64 };

// Display block (Z-578): ST7262 RGB panel 800x480, GT911 touch, CH422G expander (Waveshare schematic and examples).
// Bounce lines 20 (2 x 32 KB SRAM): board test 2026-10-14, 10 lines made the image jump under web load (Z-200);
// Waveshare recommends 20 lines against screen drift (ESP32_Display_Panel FAQ).  Reset: LCD_RST low 10 ms, the
// ST7262 starts 100 ms after the release.  GT911 at 0x5D (INT low during reset) or 0x14.  The self-test probes the
// CH422G at 0x24.  EXIO lines: 1 TP_RST (active low), 2 DISP (backlight converter enable), 3 LCD_RST (active low),
// 4 microSD CS (active low), 5 USB_SEL (0 = USB on the USB-C socket, 1 = CAN on GPIO19/20); EXIO0, 6, 7 are not
// connected.
// RGB timings (Z-866): 15 MHz pixel clock, about 37 frames/s with the ST7262 porches and sync widths below.  Checked
// on the board with the high_perf SDK: 14-18 MHz stable, below 14 MHz no image.  15 instead of the 16 MHz of the
// Waveshare examples leaves PSRAM headroom for the LCD interrupt while Wi-Fi works.
inline constexpr DisplayPlan kDisplay{ .present = true, .expander = true, .width = 800, .height = 480,
                                       .lcd_bounce_lines = 20, .lcd_reset_pulse_ms = 10,
                                       .lcd_reset_startup_ms = 100,
                                       .lcd_pclk_hz = 15u * 1000u * 1000u, .hsync_pulse = 4, .hsync_back = 8,
                                       .hsync_front = 8, .vsync_pulse = 4, .vsync_back = 8, .vsync_front = 8,
                                       .lcd_pclk_active_neg = true,
                                       .touch_addr = 0x5D, .touch_addr_alt = 0x14,
                                       .expander_probe_addr = 0x24, .exio_touch_reset = 1, .exio_backlight = 2,
                                       .exio_lcd_reset = 3, .exio_sd_cs = 4, .exio_usb_sel = 5,
                                       .oled_addr = kNoDisplayLine };
static_assert(kDisplay.present == kFeatures_full.display, "waveshare_s3_lcd43: display block and feature differ");
static_assert(display_timing_ok(kDisplay), "waveshare_s3_lcd43: display timing block invalid");
static_assert((kDisplay.oled_addr != kNoDisplayLine) == kFeatures_full.oled_service,
              "waveshare_s3_lcd43: OLED address and feature differ");
static_assert(kDisplay.height % kDisplay.lcd_bounce_lines == 0, "waveshare_s3_lcd43: bounce lines divide height");

// Module families (ModuleTypes): every catalogue type is compiled; the module list is configured on the web page.
// Order: io_din8, din_mini, analog_din, one_wire, smartpanel.
inline constexpr ModuleTypes kModuleTypes_full{true,true,true,true,true};

// Task stacks (StackPlan, board_memory.h), with PSRAM: the sizes measured on the Waveshare board (cfg comments in
// app_config.h); grenton, logcon, cluplug and cluio in PSRAM, httpd internal (its handlers map flash:
// self-test, OTA; operator 2026-10-16).  Lua reserve 10 KB on the 24 KB grenton stack (operator 2026-10-16, Z-557).
// portal task 4 KB in internal RAM on every board (Z-878, 0.5.47): its TCP connect computes the sequence number
// in the calling task and lwIP asserts that this stack is not in PSRAM; 4 KB as on the KC868-A8 (1 432 B free
// measured there 2026-10-29, Z-856).
inline constexpr StackPlan kStacks{ .grenton = 24u * 1024u, .httpd = 8u * 1024u, .loop_task = 8u * 1024u,
                                    .logcon = 4u * 1024u, .cluplug = 6u * 1024u,
                                    .cluio = 6u * 1024u, .mqtt_client = 6u * 1024u, .tfbus = 4u * 1024u,
                                    .portal = 4u * 1024u,
                                    .psram = true,
                                    .httpd_psram = false, .lua_c_stack_reserve = 10u * 1024u };

// Firmware classes of the board (docs/architektura.md "Build targets"): full only (the tfbus class
// was dropped in 1.12.0, operator 2026-11-15: TF-Bus module firmware only on the RS485-CAN board).
inline constexpr ClassSpec kClasses[] = {
  { Firmware::Full, kFeatures_full, kLimits_full, kModuleTypes_full,
    // module list configured on the web page
    ModuleSet{ nullptr, 0, false, false } },
};

// The spec of this board (CH422G and GT911 are bsp chips, not plugin devices: no devices).
inline constexpr BoardDef kBoard{
  "waveshare-s3-lcd43",
  "Waveshare ESP32-S3-Touch-LCD-4.3",
  Chip::Esp32S3,
  BusMax{ 2, 1, 1 },
  kPins,
  kPinCount,
  kFunctions,
  kFunctionCount,
  kI2cReserved,
  static_cast<uint8_t>(sizeof kI2cReserved / sizeof kI2cReserved[0]),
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
};

// GATE ALARM sizes (docs/gate-alarm/alarm.md 6.2): no GateAlarm class on this board, every size 0.
inline constexpr GateAlarmPlan kGateAlarm{ .devices = 0, .zones = 0, .scenes = 0, .stale_topics = 0, .name_bytes = 0,
                                           .command_queue = 0 };
static_assert(gate_alarm_plan_ok(kGateAlarm, class_index(kBoard, Firmware::GateAlarm) < kBoard.class_count),
              "waveshare_s3_lcd43: GATE ALARM size block invalid");

// The board with its full class (the class of its variants): the pin lookups below, the tests.
inline constexpr BoardSpec kSpec = resolve(kBoard, kClasses[0]);

static_assert(validate_board(kBoard) == SpecError::Ok, "waveshare_s3_lcd43: board spec breaks a validate() rule");
static_assert(validate_board_stacks(kStacks, kBoard) == StackError::Ok,
              "waveshare_s3_lcd43: stack table breaks a validate_stacks() rule");

// The pins src/bsp/board.h derives with the same lookups match the board schematic (HARDWARE.md ch. 2.3).
static_assert(pin_of(kSpec, Role::I2cSda) == 8, "waveshare_s3_lcd43: I2C SDA from the table");
static_assert(pin_of(kSpec, Role::I2cScl) == 9, "waveshare_s3_lcd43: I2C SCL from the table");
static_assert(pin_of(kSpec, Role::TouchInt) == 4, "waveshare_s3_lcd43: touch INT from the table");
static_assert(pin_of(kSpec, Role::LcdPclk) == 7, "waveshare_s3_lcd43: LCD PCLK from the table");
static_assert(pin_of(kSpec, Role::LcdDe) == 5, "waveshare_s3_lcd43: LCD DE from the table");
static_assert(pin_of(kSpec, Role::LcdHsync) == 46, "waveshare_s3_lcd43: LCD HSYNC from the table");
static_assert(pin_of(kSpec, Role::LcdVsync) == 3, "waveshare_s3_lcd43: LCD VSYNC from the table");
static_assert(pin_of(kSpec, Role::LcdData, 0) == 14 && pin_of(kSpec, Role::LcdData, 6) == 0 &&
                  pin_of(kSpec, Role::LcdData, 15) == 40,
              "waveshare_s3_lcd43: LCD data lines from the table");
static_assert(pin_of(kSpec, Role::SdSpi, kSdLineMosi) == 11 && pin_of(kSpec, Role::SdSpi, kSdLineSck) == 12 &&
                  pin_of(kSpec, Role::SdSpi, kSdLineMiso) == 13,
              "waveshare_s3_lcd43: microSD pins from the table");
static_assert(free_pin_with_cap(kSpec, kCapAin) == 6, "waveshare_s3_lcd43: Sensor ADC pin from the table");

} // namespace board_spec::waveshare_s3_lcd43

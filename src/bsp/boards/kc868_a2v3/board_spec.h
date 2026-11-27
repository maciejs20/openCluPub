#pragma once

// Board spec of the Kincony KC868-A2v3 (v3.1 layout) with the ESP32-S3-WROOM-1 N16R8 module: two relays, two
// optocoupler inputs, RS485 on the board transceiver, two 1-Wire terminals, Ethernet on a W5500 (SPI), DS3231 RTC with
// a CR1220 cell, an SSD1306 OLED (header P9, driven as the 5-minute service screen, Z-793), microSD and GSM sockets;
// no RGB display, touch, SmartPanel or assets.  One table
// of all GPIO with their roles, network interfaces, default plugin buses, features, limits, the module variant and
// the fixed factory module, checked at compile time by validate() (docs/clu-plugins.md 3.1).  HARDWARE.md ch. 6,
// docs/targets.md ch. 2, docs/boards/kc868_a2v3.md.
// Sources: Kincony pin page (forum tid 7958), Kincony ESPHome configuration (forum tid 7959), the product page, the
// PCB layout KC868-A2v3.1.PcbDoc (forum tid 9193) and the ESP32-S3-WROOM-1 datasheet (strapping pins 0, 3, 45, 46;
// USB-Serial-JTAG on GPIO19/20; GPIO26-32 flash, GPIO35-37 octal PSRAM of the R8 module).
//
// Only types and constants: include from any task.  The types come from lib/core/board_spec; lib/ never includes
// src/.

#include "board_lookup.h"
#include "board_memory.h"
#include "board_types.h"
#include "board_validate.h"

#include <cstdint>

namespace board_spec::kc868_a2v3
{

using namespace board_model;

// Capabilities of a general header pin: digital in/out, 1-Wire, UART and own I2C bus.
inline constexpr PinCap kCapGpio = kCapDin | kCapDout | kCapOneWire | kCapUartTx | kCapUartRx | kCapI2c;
// General header pin with ADC1.
inline constexpr PinCap kCapAdc1 = kCapGpio | kCapAin;
// 1-Wire terminal of P6 (board pull-up and series resistor): no own I2C, no analog input.
inline constexpr PinCap kCapTerminal = kCapDin | kCapDout | kCapOneWire | kCapUartTx | kCapUartRx;
// Optocoupler input DI1/DI2: digital input that reads low with the contact closed (Z-794).
inline constexpr PinCap kCapOpto = kCapDin | kCapActiveLow;
// Relay K1/K2 driver: digital output, active high.
inline constexpr PinCap kCapRelay = kCapDout;

// ---------------------------------------------------------------------------
// GPIO table
// ---------------------------------------------------------------------------
// Columns: gpio, role, caps (0 when role != None), strapping, connector, reason (Polish, shown in the web UI), line.
// Sorted by GPIO number.  Left out: 22-25 absent on the chip, 26-32 flash of the module, 33/34 not on the WROOM-1
// pins.  No Uart0Tx/Uart0Rx pin: GPIO43/44 carry the W5500, the board has no serial console (Z-792).  Relays K1/K2 are
// active high (board pull-downs keep them off from reset); DI1/DI2 read low with the contact closed (kCapActiveLow:
// the factory channel starts inverted, closed = 1, Z-794).  GPIO9/10 are the UART of a fitted GSM module on socket
// P4 (the CLU has no modem; offered as free pins with the socket named, Z-793).
inline constexpr BoardPin kPins[] = {
  // gpio role          caps          strap  connector  reason (Polish, web UI)  line
  { 0,  Role::Button,  kCapNone,     true,  "", "przycisk S2 (Download)" },
  { 1,  Role::Eth,     kCapNone,     false, "", "Ethernet W5500 – RESET", kEthLineRst },
  { 2,  Role::Eth,     kCapNone,     false, "", "Ethernet W5500 – INT", kEthLineInt },
  { 3,  Role::Strap,   kCapNone,     true,  "", "pin rozruchowy (JTAG), rezystor na płytce" },
  { 4,  Role::None,    kCapAdc1,     false, "P7 pin 1 (FIO1)", "" },
  { 5,  Role::None,    kCapAdc1,     false, "P7 pin 2 (FIO2)", "" },
  { 6,  Role::None,    kCapAdc1,     false, "P7 pin 3 (FIO3)", "" },
  { 7,  Role::Rs485Tx, kCapNone,     false, "", "RS485 TXD (nadajnik płytki) – nie jako GPIO" },
  { 8,  Role::None,    kCapTerminal, false, "P6 TMP2 (1-Wire)", "" },
  { 9,  Role::None,    kCapAdc1,     false, "P4 pin 4 (gniazdo GSM, RXD)", "" },
  { 10, Role::None,    kCapAdc1,     false, "P4 pin 3 (gniazdo GSM, TXD)", "" },
  { 11, Role::SdSpi,   kCapNone,     false, "microSD (gniazdo)", "microSD CS – nieużywane", kSdLineCs },
  { 12, Role::SdSpi,   kCapNone,     false, "microSD (gniazdo)", "microSD MOSI – nieużywane", kSdLineMosi },
  { 13, Role::SdSpi,   kCapNone,     false, "microSD (gniazdo)", "microSD SCK – nieużywane", kSdLineSck },
  { 14, Role::SdSpi,   kCapNone,     false, "microSD (gniazdo)", "microSD MISO – nieużywane", kSdLineMiso },
  { 15, Role::Rs485Rx, kCapNone,     false, "", "RS485 RXD (nadajnik płytki) – nie jako GPIO" },
  { 16, Role::None,    kCapOpto,     false, "P6 DI1 (transoptor)", "" },
  { 17, Role::None,    kCapOpto,     false, "P6 DI2 (transoptor)", "" },
  { 18, Role::None,    kCapTerminal, false, "P6 TMP1 (1-Wire)", "" },
  { 19, Role::UsbJtag, kCapNone,     false, "", "USB D− (USB-Serial-JTAG, gniazdo USB-C)" },
  { 20, Role::UsbJtag, kCapNone,     false, "", "USB D+ (USB-Serial-JTAG, gniazdo USB-C)" },
  { 21, Role::SdSpi,   kCapNone,     false, "microSD (gniazdo)", "microSD wykrycie karty – nieużywane", kSdLineCd },
  { 35, Role::Psram,   kCapNone,     false, "", "pamięć PSRAM (moduł R8)" },
  { 36, Role::Psram,   kCapNone,     false, "", "pamięć PSRAM (moduł R8)" },
  { 37, Role::Psram,   kCapNone,     false, "", "pamięć PSRAM (moduł R8)" },
  { 38, Role::None,    kCapGpio,     false, "P7 pin 4 (FIO4)", "" },
  { 39, Role::None,    kCapRelay,    false, "P12 przekaźnik K2", "" },
  { 40, Role::None,    kCapRelay,    false, "P11 przekaźnik K1", "" },
  { 41, Role::Eth,     kCapNone,     false, "", "Ethernet W5500 – CS", kEthLineSpiCs },
  { 42, Role::Eth,     kCapNone,     false, "", "Ethernet W5500 – SCLK", kEthLineSpiSclk },
  { 43, Role::Eth,     kCapNone,     false, "", "Ethernet W5500 – MOSI (pin UART0 TXD)", kEthLineSpiMosi },
  { 44, Role::Eth,     kCapNone,     false, "", "Ethernet W5500 – MISO (pin UART0 RXD)", kEthLineSpiMiso },
  { 45, Role::Strap,   kCapNone,     true,  "", "pin rozruchowy (napięcie flash), rezystor na płytce" },
  { 46, Role::Strap,   kCapNone,     true,  "", "pin rozruchowy, rezystor na płytce" },
  { 47, Role::I2cScl,  kCapNone,     false, "P8", "I2C płytki (DS3231, EEPROM, OLED, złącze P8) – SCL" },
  { 48, Role::I2cSda,  kCapNone,     false, "P8", "I2C płytki (DS3231, EEPROM, OLED, złącze P8) – SDA" },
};

// Number of entries in kPins.
inline constexpr uint8_t kPinCount = static_cast<uint8_t>(sizeof kPins / sizeof kPins[0]);

// Chips on the board I2C bus (GPIO48 SDA / 47 SCL, header P8): the SSD1306 OLED on header P9 (the service screen,
// Z-793), the board EEPROM and the DS3231 RTC.
inline constexpr I2cRange kI2cReserved[] = {
  { 0x3C, 0x3C, "wyświetlacz OLED SSD1306 (ekran serwisowy)" },
  { 0x50, 0x50, "EEPROM płytki (24C64)" },
  { 0x68, 0x68, "DS3231 (zegar RTC płytki)" },
};

// ---------------------------------------------------------------------------
// Network, default buses, variants, features, limits
// ---------------------------------------------------------------------------
// Ethernet W5500 on SPI at 20 MHz (Kincony's examples state no clock).  The Wi-Fi radio of the module is a hardware
// fact but unused: the feature `wifi` is off (Ethernet only, operator 2026-10-23, Z-790), its drivers are not built.
inline constexpr NetIf kNetifs[] = {
  { NetKind::EthSpiW5500, EthPhy::None, 0, -1, EthClock::None, 20 },
  { NetKind::WifiNative },
};

// Factory buses, all disabled: RS485 on the board transceiver (P6-3/4, bus file "uart":"board", no DE pin), 1-Wire
// on the terminals TMP1 (GPIO18) and TMP2 (GPIO8).  No own I2C bus (the board bus reaches header P8).
inline constexpr DefaultBus kDefaultBuses[] = {
  { BusKind::Uart, "rs485", false, 0xFF, 0xFF, 0xFF, kDefaultBusBoardUart },
  { BusKind::OneWire, "ow1", false, 18, 0xFF, 0xFF, 0 },
  { BusKind::OneWire, "ow2", false, 8, 0xFF, 0xFF, 0 },
};

// ESP32-S3-WROOM-1 N16R8: 16 MB flash, 8 MB octal PSRAM, OTA with 5 MB app slots, no assets partition (the DevKitC
// values).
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
              "kc868_a2v3: the gatealarm variant has the module facts of n16r8");
inline constexpr Variant kVariants[] = { kVariant_n16r8, kVariant_n16r8_gatealarm };

// Order: display, touch, smartpanel, assets, deep_sleep, backlight_channel; wifi, ethernet, mqtt_tls;
// onewire, rs485, modbus, i2c_expander, adc_value; lua, psram; rtc; eth_spi;
// clu, tfbus_slave, mqtt (the CLU emulation with MQTT, no TF-Bus module);
// usb_console (the log on the native USB-C port: no UART0 console pins, no Wi-Fi; operator 2026-10-27, Z-792);
// oled_service (the SSD1306 128x64 OLED on header P9 shows the service screen for 5 minutes after start; operator
// 2026-10-23 and 2026-10-27, Z-793); ws_push (the WebSocket status push of the web page, operator 2026-11-02:
// classes full and tfbus); gate_alarm (off: not the GATE ALARM class); notify.
// No RGB display: the SSD1306 OLED is driven as the service screen (oled_service), not as `display`.  No Wi-Fi
// (Ethernet only, operator 2026-10-23, Z-790).  The Lua engine with PSRAM on every variant; the DS3231 RTC (Z-791,
// A-110); Ethernet on the W5500 (eth_spi).
inline constexpr Features kFeatures_full{false,false,false,false,false,false,false,true,true,
                                         true,true,true,true,true,true,true,true,true,
                                         true,false,true,true,true,true,false,true};

// Order: as in the DevKitC spec (esp32s3_devkit/board_spec.h, which explains every value).  DevKitC values (same
// module, PSRAM and features apart from Ethernet), provisional until the first board run: the W5500 driver adds its
// own receive task in internal RAM (ESP-IDF esp_eth), measured at the first boot (mem: lines, docs/testy.md 165).
// No display: no SmartPanel module (I-28).  ESP32 pin channels 12 (the DevKitC has 8): one per free pin of the table,
// so the relays GPIO39/40 at its end get channels for the fixed bindings (rule 22; board.ini passes the same
// ESP32_MODEL_CHANNEL_CAP).
inline constexpr Limits kLimits_full{ 48, 0, 160, 20, 400, 2u << 20, 256, 16, 32, 1000,
                                      64u << 10, 16u << 10, 36u << 10, 24u << 10, 8u << 10,
                                      256, 16, 24u << 10, 4, 12, 10, 0, 0, 0, 0,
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

// Display block (Z-578): no RGB display, touch or expander on this board, those values marked absent; the SSD1306
// service OLED at 0x3C (the board fact of Z-793; oled_service).
inline constexpr DisplayPlan kDisplay{ .present = false, .expander = false, .width = 0, .height = 0,
                                       .lcd_bounce_lines = 0, .lcd_reset_pulse_ms = 0, .lcd_reset_startup_ms = 0,
                                       .lcd_pclk_hz = 0, .hsync_pulse = 0, .hsync_back = 0, .hsync_front = 0,
                                       .vsync_pulse = 0, .vsync_back = 0, .vsync_front = 0,
                                       .lcd_pclk_active_neg = false,
                                       .touch_addr = kNoDisplayLine, .touch_addr_alt = kNoDisplayLine,
                                       .expander_probe_addr = kNoDisplayLine, .exio_touch_reset = kNoDisplayLine,
                                       .exio_backlight = kNoDisplayLine, .exio_lcd_reset = kNoDisplayLine,
                                       .exio_sd_cs = kNoDisplayLine, .exio_usb_sel = kNoDisplayLine,
                                       .oled_addr = 0x3C };
static_assert(kDisplay.present == kFeatures_full.display, "kc868_a2v3: display block and feature differ");
static_assert(display_timing_ok(kDisplay), "kc868_a2v3: display timing block invalid");
static_assert((kDisplay.oled_addr != kNoDisplayLine) == kFeatures_full.oled_service,
              "kc868_a2v3: OLED address and feature differ");

// Module families (ModuleTypes): every catalogue type is compiled (SMART_PANEL_FM_4 is refused without a display).
// Order: io_din8, din_mini, analog_din, one_wire, smartpanel.
inline constexpr ModuleTypes kModuleTypes_full{true,true,true,true,true};

// Gatealarm class (docs/gate-alarm/alarm.md 1.3, 7.2 G6, 9.1): the CLU_GATE_ALARM identity in the Lua engine; the
// network, RTC, console, service screen and status push of the full class; no TF-Bus modules, SmartPanel, RS-485,
// Modbus, 1-Wire, I2C expanders or analog inputs.  mqtt on: the alarm gateway uses the broker
// session of the MQTT plugin with the slot receive path and no channels (6.2, 6.4); mqtt_tls off: the CA file of
// "mqtts://" belongs to the channel file code, which the image does not link (Z-594).
// Order: as kFeatures_full.
inline constexpr Features kFeatures_gatealarm{false,false,false,false,false,false,false,true,false,
                                              false,false,false,false,false,true,true,true,true,
                                              true,false,true,true,true,true,true,true};

// Limits of the gatealarm class: the full values without TF-Bus modules (0) and Modbus (channels and file 0, rule
// 16); MQTT receive buffer 1 536 B: the longest gateway PUBLISH (topic 172 B, payload 1 024 B, 1 203 B with its
// header, cfg::kGateAlarm*) arrives whole; the config body is the settings plus the largest map file of the backup
// (60.5 KB: settings 4 KB + map 48 KB + board and ESP32 plugin files 4 KB each + 512 B framing, D12, M2;
// cfg::kHttpOwnBackupBytes; read into PSRAM).  No 1-Wire: one
// sensor and one per hub, the least the backup format takes (its thermometer
// table is sized by the limit on every image, G6, and its correction file must fit the plugin file writer).
inline constexpr Limits kLimits_gatealarm{ 0, 0, 1, 1, 400, 2u << 20, 256, 16, 0, 1000,
                                           64u << 10, 16u << 10, (60u << 10) + 512u, 24u << 10, 8u << 10,
                                           256, 16, 24u << 10, 4, 12, 10, 0, 0, 0, 0,
                                           BufferLimits{ .telnet_queue_bytes = 10000, .mqtt_outbox_bytes = 8192,
                                                         .registry_rows = 32, .registry_blocks = 32,
                                                         .tcp_conns = 30, .http_clients = 6,
                                                         .tcp_frame_bytes = 65536, .generated_file_bytes = 16u << 10,
                                                         .cluplug_file_bytes = 4096, .mqtt_file_bytes = 8192,
                                                         .modbus_file_bytes = 0, .fixed_internal_budget = 0,
                                                         .mqtt_in_buffer_bytes = 1536, .mqtt_out_buffer_bytes = 1024,
                                                         .mqtt_start_free_bytes = 32u << 10,
                                                         .http_chunk_bytes = 4096, .status_cache_bytes = 32u << 10,
                                                         .log_tail_bytes = 4096,
                                                         .notify_log_entries = 100, .notify_faults_max = 20,
                                                         .notify_outbox = 16 },
                                           512, 250, 10, 8, 64 };

// Module families of the gatealarm class: none (no TF-Bus module).
inline constexpr ModuleTypes kModuleTypes_gatealarm{false,false,false,false,false};

// Task stacks (StackPlan, board_memory.h): the DevKitC values (same module and PSRAM), provisional until the first
// board run.
// portal task 4 KB in internal RAM on every board (Z-878, 0.5.47): its TCP connect computes the sequence number
// in the calling task and lwIP asserts that this stack is not in PSRAM; 4 KB as on the KC868-A8 (1 432 B free
// measured there 2026-10-29, Z-856).
inline constexpr StackPlan kStacks{ .grenton = 24u * 1024u, .httpd = 8u * 1024u, .loop_task = 8u * 1024u,
                                    .logcon = 4u * 1024u, .cluplug = 6u * 1024u,
                                    .cluio = 6u * 1024u, .mqtt_client = 6u * 1024u, .tfbus = 4u * 1024u,
                                    .portal = 4u * 1024u,
                                    .psram = true,
                                    .httpd_psram = false, .lua_c_stack_reserve = 10u * 1024u };

// Fixed factory module (operator 2026-10-23, Z-794): one IO_MODULE_DIN_8 (the only IO8 type of the Grenton sources)
// whose first two outputs drive the relays K1 (GPIO40) and K2 (GPIO39) and whose first two inputs read DI1 (GPIO16)
// and DI2 (GPIO17).  The set is locked (op. 2026-11-09, Z-936): the module is named INTERNAL_IO_MODULE_DIN_8, the four
// bindings are the board wiring and its other twelve ports stay empty on every path; the set is open, so further
// modules the user adds after it, and every other pin, stay configurable.  No fixed 1-Wire hub (op. 2026-11-09).
inline constexpr FixedBinding kIo8Bindings[] = {
  { "dout0", "esp32/gpio40", true },
  { "dout1", "esp32/gpio39", true },
  { "din0", "esp32/gpio16", true },
  { "din1", "esp32/gpio17", true },
};
inline constexpr FixedModule kFixedModules[] = {
  { "IO_MODULE_DIN_8", "INTERNAL_IO_MODULE_DIN_8", kIo8Bindings,
    static_cast<uint8_t>(sizeof kIo8Bindings / sizeof kIo8Bindings[0]) },
};

// Firmware classes of the board (docs/architektura.md "Build targets"): full and gatealarm.
inline constexpr ClassSpec kClasses[] = {
  { Firmware::Full, kFeatures_full, kLimits_full, kModuleTypes_full,
    // Locked, factory inputs, open (Z-794, Z-936).
    ModuleSet{ kFixedModules, static_cast<uint8_t>(sizeof kFixedModules / sizeof kFixedModules[0]),
               true, true, true } },
  { Firmware::GateAlarm, kFeatures_gatealarm, kLimits_gatealarm, kModuleTypes_gatealarm,
    ModuleSet{ nullptr, 0, false, false } },
};

// The spec of this board: no board functions, no plugin devices; the board I2C chips of kI2cReserved.
inline constexpr BoardDef kBoard{
  "kc868-a2v3",
  "Kincony KC868-A2v3",
  Chip::Esp32S3,
  // UART 2 (UART1 = the board transceiver, UART2 free for an own bus), 1-Wire 4, own I2C 1 (I2C0 = the board bus).
  BusMax{ 2, 4, 1 },
  kPins,
  kPinCount,
  nullptr,
  0,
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
  RtcLoad::None, // the DS3231 has its own crystal (no load to set)
  RtcChip::Ds3231,
  kNoTfbus, // no tfbus class
  kClasses,
  static_cast<uint8_t>(sizeof kClasses / sizeof kClasses[0]),
};

// GATE ALARM sizes of the gatealarm class (docs/gate-alarm/alarm.md 6.2 proposal): 128 devices (77 device ids seen
// on the observed hub, with room), 32 zones (beWave arming profiles, SatelZone), 56 scenes (the scene range 201-256
// of spec 2.5), 16 stale duplicate state topics, names up to 96 bytes (the topic limit of spec 6.2) and a command
// queue 16 deep (spec D13).
inline constexpr GateAlarmPlan kGateAlarm{ .devices = 128, .zones = 32, .scenes = 56, .stale_topics = 16,
                                           .name_bytes = 96, .command_queue = 16 };
static_assert(gate_alarm_plan_ok(kGateAlarm, class_index(kBoard, Firmware::GateAlarm) < kBoard.class_count),
              "kc868_a2v3: GATE ALARM size block invalid");

// The board with its full class (the class of its variants): the pin lookups below, the tests.
inline constexpr BoardSpec kSpec = resolve(kBoard, kClasses[0]);

static_assert(validate_board(kBoard) == SpecError::Ok, "kc868_a2v3: board spec breaks a validate() rule");
static_assert(validate_board_stacks(kStacks, kBoard) == StackError::Ok,
              "kc868_a2v3: stack table breaks a validate_stacks() rule");
static_assert(pin_of(kSpec, Role::I2cSda) == 48, "kc868_a2v3: board I2C SDA is GPIO48");
static_assert(pin_of(kSpec, Role::I2cScl) == 47, "kc868_a2v3: board I2C SCL is GPIO47");
static_assert(pin_of(kSpec, Role::Rs485Tx) == 7, "kc868_a2v3: RS485 TXD is GPIO7");
static_assert(pin_of(kSpec, Role::Rs485Rx) == 15, "kc868_a2v3: RS485 RXD is GPIO15");
static_assert(pin_of(kSpec, Role::Rs485De) == 0xFF, "kc868_a2v3: the board transceiver has no DE pin");
static_assert(pin_of(kSpec, Role::Eth, kEthLineSpiCs) == 41, "kc868_a2v3: W5500 CS is GPIO41");
static_assert(pin_of(kSpec, Role::Eth, kEthLineSpiSclk) == 42, "kc868_a2v3: W5500 SCLK is GPIO42");
static_assert(pin_of(kSpec, Role::Uart0Tx) == 0xFF, "kc868_a2v3: no console UART0 pins (Z-792)");

} // namespace board_spec::kc868_a2v3

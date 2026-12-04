#pragma once

// Board spec of the Waveshare ESP32-S3-POE-ETH-8DI-8DO with the ESP32-S3-WROOM-1U-N16R8 module: eight optocoupler
// inputs DI1-DI8 on GPIO4-11, eight transistor outputs DO1-DO8 (ULN2803A, DC loads up to 40 V only, never 230 V AC)
// driven by a TCA9554 expander at 0x20, isolated RS485 with DE on GPIO21, Ethernet on a W5500 (SPI) with PoE, a
// PCF85063 RTC at 0x51 with a CR1220 cell; an isolated CAN transceiver, a WS2812 LED, a buzzer and a microSD socket the
// firmware does not use; no display, touch, SmartPanel or assets.  One table of all GPIO with their roles, network
// interfaces, default plugin buses, the board device, the firmware classes full and tfbus (features, limits,
// module families), the fixed factory module and the TF-Bus facts, checked at compile time by validate_board()
// (docs/clu-plugins.md 3.1).  HARDWARE.md ch. 7, docs/targets.md ch. 2, docs/boards/waveshare_s3_poe_8di8do.md.
// Sources (docs/boards/waveshare_s3_poe_8di8do.md "Źródła"; Waveshare publishes no schematic of this board): the
// Waveshare wiki page and docs pages of the board, the product page (SKU 32108), the board photo, the Arduino demo
// ESP32-S3-POE-ETH-8DI-8DO-Demo.zip (WS_DIN.h, WS_Dout.h, WS_TCA9554PWR.h, I2C_Driver.h, WS_ETH.h, WS_GPIO.h,
// WS_PCF85063.h, WS_SD.h), the ESPHome device page, the ESP32-S3-WROOM-1/1U datasheet v1.2 (strapping pins 0, 3, 45,
// 46; USB-Serial-JTAG on GPIO19/20; GPIO26-32 flash, GPIO35-37 octal PSRAM of the R8 module) and the TI TCA9554
// datasheet SCPS233E (registers, power-up state).
//
// Only types and constants: include from any task.  The types come from lib/core/board_spec; lib/ never includes
// src/.

#include "board_lookup.h"
#include "board_memory.h"
#include "board_types.h"
#include "board_validate.h"

#include <cstdint>

namespace board_spec::waveshare_s3_poe_8di8do
{

using namespace board_model;

// GPIO1 (header and terminal IO1, ADC1_CH0): the only pin without a board function: digital in/out, 1-Wire, analog
// input.  No UART or own I2C caps: both need a second free pin, the board has none.
inline constexpr PinCap kCapIo1 = kCapDin | kCapDout | kCapOneWire | kCapAin;
// Optocoupler input DI1-DI8: digital input that reads low when the input is active (the demo and ESPHome read it
// with the internal pull-up, ESPHome inverted), so the factory channel starts inverted (Z-794).
inline constexpr PinCap kCapDi = kCapDin | kCapActiveLow;

// ---------------------------------------------------------------------------
// GPIO table
// ---------------------------------------------------------------------------
// Columns: gpio, role, caps (0 when role != None), strapping, connector, reason (Polish, shown in the web UI), line.
// Sorted by GPIO number.  Left out: 22-25 absent on the chip, 26-32 flash of the module, 33/34 not on the WROOM-1U
// pins.  Pins of unused board parts keep the closest existing role (espPlatform has no LED, buzzer or SDMMC role):
// the CAN lines and the WS2812 data line UsbCan (an unused line of a board peripheral, as the CAN lines of the
// RS485-CAN), the microSD CMD/CLK lines SdSpi (lines MOSI and SCK, the closest of the SPI socket roles), the buzzer
// (GPIO46) and microSD D0 (GPIO45) Strap (both are strapping pins, as on the KC868-A2v3).
inline constexpr BoardPin kPins[] = {
  // gpio role          caps      strap  connector  reason (Polish, web UI)  line
  { 0,  Role::Button,  kCapNone, true,  "złącze (0), zacisk IO0", "przycisk BOOT" },
  { 1,  Role::None,    kCapIo1,  false, "złącze (1), zacisk IO1", "" },
  { 2,  Role::UsbCan,  kCapNone, false, "", "CAN TX (izolowany) – nieużywane" },
  { 3,  Role::UsbCan,  kCapNone, true,  "", "CAN RX (izolowany) – nieużywane, pin rozruchowy (JTAG)" },
  { 4,  Role::None,    kCapDi,   false, "DI1 (transoptor)", "" },
  { 5,  Role::None,    kCapDi,   false, "DI2 (transoptor)", "" },
  { 6,  Role::None,    kCapDi,   false, "DI3 (transoptor)", "" },
  { 7,  Role::None,    kCapDi,   false, "DI4 (transoptor)", "" },
  { 8,  Role::None,    kCapDi,   false, "DI5 (transoptor)", "" },
  { 9,  Role::None,    kCapDi,   false, "DI6 (transoptor)", "" },
  { 10, Role::None,    kCapDi,   false, "DI7 (transoptor)", "" },
  { 11, Role::None,    kCapDi,   false, "DI8 (transoptor)", "" },
  { 12, Role::Eth,     kCapNone, false, "", "Ethernet W5500 – INT", kEthLineInt },
  { 13, Role::Eth,     kCapNone, false, "", "Ethernet W5500 – MOSI", kEthLineSpiMosi },
  { 14, Role::Eth,     kCapNone, false, "", "Ethernet W5500 – MISO", kEthLineSpiMiso },
  { 15, Role::Eth,     kCapNone, false, "", "Ethernet W5500 – SCLK", kEthLineSpiSclk },
  { 16, Role::Eth,     kCapNone, false, "", "Ethernet W5500 – CS", kEthLineSpiCs },
  { 17, Role::Rs485Tx, kCapNone, false, "", "RS485 TXD (izolowany) – nie jako GPIO" },
  { 18, Role::Rs485Rx, kCapNone, false, "", "RS485 RXD (izolowany) – nie jako GPIO" },
  { 19, Role::UsbJtag, kCapNone, false, "złącze (DN)", "USB D− (USB-Serial-JTAG, gniazdo USB-C)" },
  { 20, Role::UsbJtag, kCapNone, false, "złącze (DP)", "USB D+ (USB-Serial-JTAG, gniazdo USB-C)" },
  { 21, Role::Rs485De, kCapNone, false, "", "RS485 DE (izolowany) – nie jako GPIO" },
  { 35, Role::Psram,   kCapNone, false, "", "pamięć PSRAM (moduł R8)" },
  { 36, Role::Psram,   kCapNone, false, "", "pamięć PSRAM (moduł R8)" },
  { 37, Role::Psram,   kCapNone, false, "", "pamięć PSRAM (moduł R8)" },
  { 38, Role::UsbCan,  kCapNone, false, "złącze (38)", "dioda RGB WS2812 – nieużywana" },
  { 39, Role::Eth,     kCapNone, false, "", "Ethernet W5500 – RESET", kEthLineRst },
  { 40, Role::RtcInt,  kCapNone, false, "", "PCF85063 INT (zegar RTC)" },
  { 41, Role::I2cScl,  kCapNone, false, "złącze, zacisk SCL", "I2C płytki (TCA9554, PCF85063) – SCL" },
  { 42, Role::I2cSda,  kCapNone, false, "złącze, zacisk SDA", "I2C płytki (TCA9554, PCF85063) – SDA" },
  { 43, Role::Uart0Tx, kCapNone, false, "złącze (TX0)", "UART0 TXD – konsola (bez mostka USB-UART)" },
  { 44, Role::Uart0Rx, kCapNone, false, "złącze (RX0)", "UART0 RXD – konsola (bez mostka USB-UART)" },
  { 45, Role::Strap,   kCapNone, true,  "złącze (45)", "pin rozruchowy (VDD_SPI), microSD D0 – nieużywane" },
  { 46, Role::Strap,   kCapNone, true,  "", "pin rozruchowy, brzęczyk – nieużywany" },
  { 47, Role::SdSpi,   kCapNone, false, "złącze (47)", "microSD CMD (SDMMC) – nieużywane", kSdLineMosi },
  { 48, Role::SdSpi,   kCapNone, false, "złącze (48)", "microSD CLK (SDMMC) – nieużywane", kSdLineSck },
};

// Number of entries in kPins.
inline constexpr uint8_t kPinCount = static_cast<uint8_t>(sizeof kPins / sizeof kPins[0]);

// Chips on the board I2C bus (GPIO42 SDA / 41 SCL, also on the header and the SDA/SCL terminals): the TCA9554 of the
// outputs DO1-DO8 and the PCF85063 RTC.
inline constexpr I2cRange kI2cReserved[] = {
  { 0x20, 0x20, "TCA9554 (wyjścia DO1–DO8)" },
  { 0x51, 0x51, "PCF85063 (zegar RTC płytki)" },
};

// ---------------------------------------------------------------------------
// Board device
// ---------------------------------------------------------------------------
// Outputs DO1-DO8: TCA9554 lines P0-P7 (demo WS_Dout.h, ESPHome pin 0-7), no interrupt line, channels do1-do8.
// Active low, from the board traced by the operator (2026-12-01, docs/boards/waveshare_s3_poe_8di8do.md
// "Rozbieżności" 1): P0 has a 10 kOhm pull-up and sinks the LED of an ELQ3H7 optocoupler whose transistor drives
// ULN2803A input 1, so P0 low switches DO1 on; at power-on the lines are inputs and the pull-up keeps every output
// off.  The TCA9554 has no reset line: after a software, watchdog or OTA restart its outputs keep their state until
// bsp::init() writes them off (board_model::output_off_writes()).
inline constexpr BoardDevice kDevices[] = {
  { "dout", "Wyjścia DO1–DO8 (TCA9554 0x20)", DeviceKind::Tca9554, 0x20, false, true, 0xFF, "do", 8 },
};

// ---------------------------------------------------------------------------
// Network, default buses, variants, features, limits
// ---------------------------------------------------------------------------
// Ethernet W5500 on SPI at 20 MHz (the demo uses the Arduino default and states no clock; 20 MHz as on the
// KC868-A2v3).  The Wi-Fi radio of the module is a hardware fact but unused: the feature `wifi` is off, its drivers
// are not built (Ethernet only, operator 2026-12-01; Wi-Fi with a dual uplink later, Z-993).
inline constexpr NetIf kNetifs[] = {
  { NetKind::EthSpiW5500, EthPhy::None, 0, -1, EthClock::None, 20 },
  { NetKind::WifiNative },
};

// Factory buses, all disabled: RS485 on the board transceiver (bus file "uart":"board", UART1, TX 17, RX 18, DE 21),
// 1-Wire on GPIO1 (terminal IO1).  No own I2C bus (no two free pins; operator expanders go on the board bus, which
// reaches the SDA/SCL terminals).
inline constexpr DefaultBus kDefaultBuses[] = {
  { BusKind::Uart, "rs485", false, 0xFF, 0xFF, 0xFF, kDefaultBusBoardUart },
  { BusKind::OneWire, "ow1", false, 1, 0xFF, 0xFF, 0 },
};

// ESP32-S3-WROOM-1U N16R8: 16 MB flash, 8 MB octal PSRAM, OTA with 5 MB app slots, no assets partition (the DevKitC
// values).
inline constexpr Variant kVariant_n16r8{ "n16r8", 16u << 20, 8u << 20, PsramType::Octal, true, 5u << 20,
                                         0x5E0000, 512u << 10, 2u << 20, Firmware::Full };
// The tfbus image of the same module (docs/tfbus-spec.md 1.3, Z-992): the same flash, PSRAM and partitions.
inline constexpr Variant kVariant_n16r8_tfbus{ "n16r8_tfbus", 16u << 20, 8u << 20, PsramType::Octal, true, 5u << 20,
                                               0x5E0000, 512u << 10, 2u << 20, Firmware::Tfbus };
static_assert(kVariant_n16r8_tfbus.flash_bytes == kVariant_n16r8.flash_bytes &&
                  kVariant_n16r8_tfbus.psram_bytes == kVariant_n16r8.psram_bytes &&
                  kVariant_n16r8_tfbus.psram == kVariant_n16r8.psram &&
                  kVariant_n16r8_tfbus.ota == kVariant_n16r8.ota &&
                  kVariant_n16r8_tfbus.app_slot_bytes == kVariant_n16r8.app_slot_bytes &&
                  kVariant_n16r8_tfbus.fs_bytes == kVariant_n16r8.fs_bytes &&
                  kVariant_n16r8_tfbus.tftp_file_bytes == kVariant_n16r8.tftp_file_bytes &&
                  kVariant_n16r8_tfbus.tftp_store_bytes == kVariant_n16r8.tftp_store_bytes,
              "waveshare_s3_poe_8di8do: the tfbus variant has the module facts of n16r8");
inline constexpr Variant kVariants[] = { kVariant_n16r8, kVariant_n16r8_tfbus };

// Order: display, touch, smartpanel, assets, deep_sleep, backlight_channel; wifi, ethernet, mqtt_tls;
// onewire, rs485, modbus, i2c_expander, adc_value; lua, psram; rtc; eth_spi;
// clu, tfbus_slave, mqtt (the CLU emulation with MQTT, no TF-Bus module);
// usb_console (off: the log console is UART0 on the header pins TX0/RX0, as on the RS485-CAN; it stays when Wi-Fi
// comes with Z-993, which rule 28 would refuse with the USB console); oled_service (off: no SSD1306 service OLED);
// ws_push (the WebSocket status push of the web page, operator 2026-11-02: classes full and tfbus); gate_alarm (off:
// not the GATE ALARM class); notify.
// No Wi-Fi (Ethernet only, operator 2026-12-01).  i2c_expander on: the TCA9554 outputs run in the expander plugin,
// which is built only with this feature.  The Lua engine with PSRAM; the PCF85063 RTC; Ethernet on the W5500
// (eth_spi).
inline constexpr Features kFeatures_full{false,false,false,false,false,false,false,true,true,
                                         true,true,true,true,true,true,true,true,true,
                                         true,false,true,false,false,true,false,true};

// Order: as in the DevKitC spec (esp32s3_devkit/board_spec.h, which explains every value).  KC868-A2v3 values (same
// module, PSRAM, W5500 and features apart from the console and the service screen), provisional until the first
// board run (mem: lines, docs/testy.md 165).  No display: no SmartPanel module (I-28).  ESP32 pin channels 9: one per
// free pin of the table (GPIO1 and DI1-DI8), so the inputs get channels for the fixed bindings (rule 22; board.ini
// passes the same ESP32_MODEL_CHANNEL_CAP).  PCF857x instances 10: the TCA9554 board device and the operator
// expanders.
inline constexpr Limits kLimits_full{ 48, 0, 160, 25, 400, 2u << 20, 256, 16, 32, 1000,
                                      64u << 10, 16u << 10, 36u << 10, 24u << 10, 8u << 10,
                                      256, 16, 24u << 10, 4, 9, 10,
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

// Tfbus class (docs/tfbus-spec.md 5.7, op. 2026-12-04, Z-992): openClu as one IO_MODULE_DIN_8 on the board's RS485
// transceiver, inputs DI1-DI8 and outputs DO1-DO8 as the module's DIN and DOUT; the board's own network, Ethernet on
// the W5500 with Wi-Fi off as in the full class (op. 2026-12-01); no CLU emulation, no Lua, no Modbus; MQTT only for
// the fault notifier (op. 2026-11-25).  rs485 and i2c_expander stay off: they gate the CLU's plugins; the TF-Bus UART
// takes its lines from kTfbus and the module drives the TCA9554 directly (src/tfbus/io8/).  Order: as kFeatures_full.
inline constexpr Features kFeatures_tfbus{false,false,false,false,false,false,false,true,false,
                                          false,false,false,false,false,false,true,true,true,
                                          false,true,true,false,false,true,false,true};

// Limits of the tfbus class: the full values without the Lua engine (heap and coroutines 0, rule 14) and without
// Modbus (channels and file 0, rule 16), the config body 24 KB as on the RS485-CAN tfbus class.
inline constexpr Limits kLimits_tfbus{ 48, 0, 160, 25, 400, 0, 0, 16, 0, 1000,
                                       64u << 10, 16u << 10, 24u << 10, 24u << 10, 8u << 10,
                                       256, 16, 24u << 10, 4, 9, 10,
                                       BufferLimits{ .telnet_queue_bytes = 10000, .mqtt_outbox_bytes = 8192,
                                                     .registry_rows = 32, .registry_blocks = 32,
                                                     .tcp_conns = 30, .http_clients = 6,
                                                     .tcp_frame_bytes = 65536, .generated_file_bytes = 16u << 10,
                                                     .cluplug_file_bytes = 4096, .mqtt_file_bytes = 8192,
                                                     .modbus_file_bytes = 0,
                                                     .mqtt_in_buffer_bytes = 1024, .mqtt_out_buffer_bytes = 1024,
                                                     .mqtt_start_free_bytes = 32u << 10,
                                                     .http_chunk_bytes = 4096, .status_cache_bytes = 32u << 10,
                                                     .log_tail_bytes = 4096,
                                                     .notify_log_entries = 100, .notify_faults_max = 20,
                                                     .notify_outbox = 16 },
                                       512, 250, 10, 8, 64 };

// Module families of the tfbus class: none (the CLU module tables are not built).
inline constexpr ModuleTypes kModuleTypes_tfbus{false,false,false,false,false};

// TF-Bus facts (TfbusSpec): UART1 on the board transceiver, TX 17, RX 18, DE 21 (the RS485 lines of the pin table).
// Module type IO_MODULE_DIN_8 only (op. 2026-12-04).
inline constexpr TfbusSpec kTfbus{ 1, 17, 18, 21, { true, false, false } };
// IO_MODULE_DIN_8 lines (TfbusIo8, op. 2026-12-04): DIN1-DIN8 on DI1-DI8 (GPIO4-11, active low), DOUT1-DOUT8 on the
// TCA9554 at 0x20 (board device 0, "dout").
inline constexpr TfbusIo8 kTfbusIo8{ { 4, 5, 6, 7, 8, 9, 10, 11 }, 0 };

// Display block (Z-578): no display, touch, expander or service OLED on this board; every value marked absent.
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
static_assert(kDisplay.present == kFeatures_full.display, "waveshare_s3_poe_8di8do: display block and feature differ");
static_assert(display_timing_ok(kDisplay), "waveshare_s3_poe_8di8do: display timing block invalid");
static_assert((kDisplay.oled_addr != kNoDisplayLine) == kFeatures_full.oled_service,
              "waveshare_s3_poe_8di8do: OLED address and feature differ");

// Module families (ModuleTypes): every catalogue type is compiled (SMART_PANEL_FM_4 is refused without a display).
// Order: io_din8, din_mini, analog_din, one_wire, smartpanel.
inline constexpr ModuleTypes kModuleTypes_full{true,true,true,true,true};

// Task stacks (StackPlan, board_memory.h): the DevKitC values (same module and PSRAM), provisional until the first
// board run.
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

// Fixed factory module (CLAUDE.md §7, docs/fixed-board-io.md; op. 2026-11-29: locked like the KC868-A2v3): one
// IO_MODULE_DIN_8 whose eight outputs drive DO1-DO8 (TCA9554 "dout", channels do1-do8) and whose eight inputs read
// DI1-DI8 (GPIO4-11).  The set is locked (op. 2026-11-09, Z-936): the module is named INTERNAL_IO_MODULE_DIN_8 and its
// sixteen bindings are the board wiring; the set is open, so further modules the user adds after it, and GPIO1, stay
// configurable.  No fixed 1-Wire hub (op. 2026-11-09: the board has no 1-Wire terminal).
inline constexpr FixedBinding kIo8Bindings[] = {
  { "dout0", "dout/do1", true }, { "dout1", "dout/do2", true }, { "dout2", "dout/do3", true },
  { "dout3", "dout/do4", true }, { "dout4", "dout/do5", true }, { "dout5", "dout/do6", true },
  { "dout6", "dout/do7", true }, { "dout7", "dout/do8", true },
  { "din0", "esp32/gpio4", true },  { "din1", "esp32/gpio5", true },  { "din2", "esp32/gpio6", true },
  { "din3", "esp32/gpio7", true },  { "din4", "esp32/gpio8", true },  { "din5", "esp32/gpio9", true },
  { "din6", "esp32/gpio10", true }, { "din7", "esp32/gpio11", true },
};
inline constexpr FixedModule kFixedModules[] = {
  { "IO_MODULE_DIN_8", "INTERNAL_IO_MODULE_DIN_8", kIo8Bindings,
    static_cast<uint8_t>(sizeof kIo8Bindings / sizeof kIo8Bindings[0]) },
};

// Firmware classes of the board (docs/architektura.md "Build targets"): full and tfbus (gatealarm removed,
// op. 2026-12-02; tfbus op. 2026-12-04, Z-992).
inline constexpr ClassSpec kClasses[] = {
  { Firmware::Full, kFeatures_full, kLimits_full, kModuleTypes_full,
    // Locked, factory inputs, open (Z-794, Z-936).
    ModuleSet{ kFixedModules, static_cast<uint8_t>(sizeof kFixedModules / sizeof kFixedModules[0]),
               true, true, true } },
  { Firmware::Tfbus, kFeatures_tfbus, kLimits_tfbus, kModuleTypes_tfbus, ModuleSet{ nullptr, 0, false, false } },
};

// The spec of this board: no board functions; the TCA9554 output device and the RTC as board I2C chips.
inline constexpr BoardDef kBoard{
  "waveshare-s3-poe-8di8do",
  "Waveshare ESP32-S3-POE-ETH-8DI-8DO",
  Chip::Esp32S3,
  // UART 1 (UART1 = the board transceiver; an own bus needs two free pins), 1-Wire 1 (GPIO1), own I2C 0.
  BusMax{ 1, 1, 0 },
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
  // Crystal load 12.5 pF: the Waveshare demo WS_PCF85063 sets CAP_SEL (the sibling RS485-CAN board does the same)
  RtcLoad::Pf12_5,
  RtcChip::Pcf85063,
  kTfbus,
  kClasses,
  static_cast<uint8_t>(sizeof kClasses / sizeof kClasses[0]),
  OutputKind::Transistor, // DO1-DO8: ULN2803A transistor switches of DC loads (op. 2026-11-29: "Wyjście DO1")
  kTfbusIo8,
  true, // the cpu_clock setting "auto" lowers the CPU clock
};

// GATE ALARM sizes (docs/gate-alarm/alarm.md 6.2): no GateAlarm class on this board (op. 2026-12-02), every size 0.
inline constexpr GateAlarmPlan kGateAlarm{ .devices = 0, .zones = 0, .scenes = 0, .stale_topics = 0, .name_bytes = 0,
                                           .command_queue = 0 };
static_assert(gate_alarm_plan_ok(kGateAlarm, class_index(kBoard, Firmware::GateAlarm) < kBoard.class_count),
              "waveshare_s3_poe_8di8do: GATE ALARM size block invalid");

// The board with its full class (the class of n16r8): the pin lookups below, the tests.
inline constexpr BoardSpec kSpec = resolve(kBoard, kClasses[0]);

static_assert(validate_board(kBoard) == SpecError::Ok, "waveshare_s3_poe_8di8do: board spec breaks a validate() rule");
static_assert(validate_board_stacks(kStacks, kBoard) == StackError::Ok,
              "waveshare_s3_poe_8di8do: stack table breaks a validate_stacks() rule");
static_assert(pin_of(kSpec, Role::I2cSda) == 42, "waveshare_s3_poe_8di8do: board I2C SDA is GPIO42");
static_assert(pin_of(kSpec, Role::I2cScl) == 41, "waveshare_s3_poe_8di8do: board I2C SCL is GPIO41");
static_assert(pin_of(kSpec, Role::Rs485Tx) == 17, "waveshare_s3_poe_8di8do: RS485 TXD is GPIO17");
static_assert(pin_of(kSpec, Role::Rs485Rx) == 18, "waveshare_s3_poe_8di8do: RS485 RXD is GPIO18");
static_assert(pin_of(kSpec, Role::Rs485De) == 21, "waveshare_s3_poe_8di8do: RS485 DE is GPIO21");
static_assert(pin_of(kSpec, Role::Eth, kEthLineSpiCs) == 16, "waveshare_s3_poe_8di8do: W5500 CS is GPIO16");
static_assert(pin_of(kSpec, Role::Eth, kEthLineSpiSclk) == 15, "waveshare_s3_poe_8di8do: W5500 SCLK is GPIO15");
static_assert(pin_of(kSpec, Role::RtcInt) == 40, "waveshare_s3_poe_8di8do: RTC INT is GPIO40");
static_assert(pin_of(kSpec, Role::Uart0Tx) == 43, "waveshare_s3_poe_8di8do: console UART0 TXD is GPIO43");

} // namespace board_spec::waveshare_s3_poe_8di8do

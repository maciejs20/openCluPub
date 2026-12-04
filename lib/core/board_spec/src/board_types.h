#pragma once

// Product types of the board specs (src/bsp/boards/<board>/board_spec.h), also read by the plugin model
// (lib/plugins/plugins_model), on top of the shared lib/core/board_base (pin table, chip, PSRAM type, network
// interfaces, VariantBase, the concepts): board functions, I2C address ranges, plugin devices, default buses, features,
// limits, module variants, the compiled module families, the firmware classes (ClassSpec), the TF-Bus module facts
// (TfbusSpec), the kind of the fixed outputs (OutputKind), the BoardDef a board spec writes and the BoardSpec (a board
// with one of its classes) the firmware reads (docs/clu-plugins.md 3.1, 3.3; docs/architektura.md "Build targets").
// lib/ includes nothing from src/; the board specs in src/ include this header.
//
// Only types and constants: include from any task.

#include "board_base.h"

#include <array>
#include <cstdint>

namespace board_model
{

// Board function: pins that are free only in some modes (e.g. microSD), docs/clu-plugins.md 3.3.
struct BoardFunction
{
  const char *id;           // "sd"
  const char *title;        // shown in the web UI
  const char *const *modes; // e.g. {"gpio", "sd"}; the first one is the default
  uint8_t mode_count;
  const uint8_t *pins;      // pins the function takes in any mode other than "gpio"
  uint8_t pin_count;
  PinCap gpio_caps;         // capabilities of these pins in mode "gpio"
  const char *note;         // shown in the web UI
};

// I2C address range taken by a board chip.
struct I2cRange
{
  uint8_t first;
  uint8_t last;
  const char *owner; // name for the web UI, Polish
};

// Kind of an I2C expander device on the board: a plain port (PCF8574, PCF8575: the bytes written are the port, a read
// returns it), a register-addressed port (TCA9554: output, input and configuration registers, board_expander.h) or
// an MCP23017 (no driver).
enum class DeviceKind : uint8_t
{
  Pcf8574,
  Pcf8575,
  Mcp23017,
  Tca9554,
};

// I2C expander of the board whose channels are plugin inputs or outputs.
struct BoardDevice
{
  const char *id;             // stable id, e.g. "in1"
  const char *title;          // shown in the web UI
  DeviceKind kind;
  uint8_t i2c_addr;           // 7-bit address; must lie in an i2c_reserved range
  bool input;                 // true = inputs, false = outputs
  bool active_low;            // channel active at logic 0
  uint8_t int_gpio;           // interrupt GPIO, 0xFF none
  const char *channel_prefix; // channel names: prefix + number
  uint8_t channels;
};

// Most plugin buses of each kind the board can run (console UART excluded).
struct BusMax
{
  uint8_t uart;
  uint8_t onewire;
  uint8_t i2c_own;
};

// What the board (with its firmware) offers.  `lua`: the project runs in the Lua engine of the CLU (off: a class
// without the CLU emulation, the Lua sources are not compiled).  `psram`: every variant of the board has PSRAM;
// required on every openClu board (validate() rule 8, Z-995), kept as a field because espPlatform reads it.
struct Features
{
  bool display, touch, smartpanel, assets, deep_sleep, backlight_channel;
  bool wifi, ethernet, mqtt_tls;
  bool onewire, rs485, modbus, i2c_expander, adc_value;
  bool lua, psram;
  // board RTC chip (system time restored at start, written after SNTP and SetDateTime; operator 2026-10-22, Z-776)
  bool rtc;
  // Ethernet chip on SPI (W5500) instead of the RMII EMAC; operator 2026-10-23, Z-790
  bool eth_spi;
  // Firmware class facts (operator 2026-10-23, docs/tfbus-spec.md 1.3): `clu` the CLU emulation (Grenton protocol,
  // script engine, plugins, the module tables); `tfbus_slave` openClu answers on the TF-Bus as one module; `mqtt`
  // the MQTT broker session (with `clu`: the MQTT plugin; without: the notifier connection only, operator 2026-11-25).
  bool clu, tfbus_slave, mqtt;
  // The log console on the native USB-Serial-JTAG port instead of UART0 (operator 2026-10-27, Z-792): only on an
  // ESP32-S3 board without Wi-Fi that wires the USB port (rule 28; an open USB-Serial-JTAG terminal stalls Wi-Fi
  // transmission, so a Wi-Fi board keeps UART0).
  bool usb_console;
  // The SSD1306 128x64 OLED on the board I2C bus as a read-only service screen (address, version, Grenton state,
  // faults), lit for the first minutes after start and then off for good (operator 2026-10-23 and 2026-10-27, Z-793;
  // address DisplayPlan::oled_addr).
  bool oled_service;
  // WebSocket push of the device status to the web page instead of polling (operator 2026-11-02: every board of class
  // full and tfbus; web::kWsPush, platform/src/web/ws_push.cpp).
  bool ws_push;
  // Firmware class fact of the GATE ALARM image (docs/gate-alarm/alarm.md 9.1): the image runs the GATE ALARM object
  // set instead of the CLU class set; off on every CLU and TF-Bus class.
  bool gate_alarm;
  // The fault notifier (platform/docs/contract.md §31, sms-alerts.md), on every class of every board; without it no
  // notifier code, route, file, health check or page script is in the image.
  bool notify;
};
static_assert(PlatformFeatures<Features>, "Features lacks a field platform code reads");

// TF-Bus module families the firmware of the board compiles, one per catalogue type of grenton_devices:
// IO_MODULE_DIN_8, DIGITAL_INPUT_MINI_FM, ANALOG_DIN, ONE_WIRE (the hub module and its ONEW_SENSOR objects) and
// SMART_PANEL_FM_4.  Every type of the fixed module set must be in a compiled family (validate() rule 15).
struct ModuleTypes
{
  bool io_din8, din_mini, analog_din, one_wire, smartpanel;
};

// Display, touch and expander facts of a board (Z-578): every board spec has one block (kDisplay); a board without a
// display sets `present` false, the sizes and times 0 and every address and EXIO line kNoDisplayLine.  The address of
// the SSD1306 service OLED (oled_service, Z-793) is here too, independent of `present`.
inline constexpr uint8_t kNoDisplayLine = 0xFF;
struct DisplayPlan
{
  bool present;                  // an RGB panel driven by the firmware (equals Features::display)
  bool expander;                 // an I/O expander (CH422G) that drives the panel and touch resets and the backlight
  uint16_t width, height;        // panel size in pixels
  uint8_t lcd_bounce_lines;      // lines of each SRAM bounce buffer of the RGB driver (must divide `height`)
  uint16_t lcd_reset_pulse_ms;   // LCD_RST low time
  uint16_t lcd_reset_startup_ms; // panel start time after the reset release
  // RGB timings of the panel (Z-866, A1-12): pixel clock in Hz, horizontal and vertical sync pulse, back and front
  // porch in clocks or lines, and the pixel clock edge (true = data sampled on the falling edge).  0/false without a
  // display (display_timing_ok()).
  uint32_t lcd_pclk_hz;
  uint8_t hsync_pulse, hsync_back, hsync_front;
  uint8_t vsync_pulse, vsync_back, vsync_front;
  bool lcd_pclk_active_neg;
  uint8_t touch_addr;            // GT911 address when INT is low during its reset
  uint8_t touch_addr_alt;        // GT911 address when INT is high during its reset
  uint8_t expander_probe_addr;   // address the self-test probes for the expander
  // Expander output lines (bit numbers of its output register).
  uint8_t exio_touch_reset, exio_backlight, exio_lcd_reset, exio_sd_cs, exio_usb_sel;
  // I2C address of the SSD1306 service OLED on the board bus (Features::oled_service, Z-793); kNoDisplayLine without
  // one.
  uint8_t oled_addr;
};

// Buffer sizes of the firmware on this board: blocks taken once at start, the bounded blocks of one
// operation (validate() rule 16).
struct BufferLimits
{
  // Taken once at start: the telnet 23 log queue (the CLU queue is 10 000 B, telnet_log), the bytes the esp-mqtt
  // outbox may hold, the rows and tracked blocks of the memory registry (core/mem_registry), the Grenton TCP 2001
  // connections served at once and the web server's client sockets (lwIP socket budget cfg::kSocketPlan, Z-877;
  // docs/odstepstwa.md I-21; rule 16: 1..30 connections, at least 2 web clients).
  uint16_t telnet_queue_bytes;
  uint32_t mqtt_outbox_bytes;
  uint8_t registry_rows, registry_blocks, tcp_conns, http_clients;
  // Per operation: the largest Grenton TCP frame read at once (the CLU reads up to 64 KiB; a larger frame is dropped
  // and counted), the largest file openClu builds (CONFIG.JSON, DIAGNOSTIC_PACK.JSON, ...), the plugin files
  // (board/ESP32/1-Wire/CA, the MQTT channel file and the Modbus channel file; 0 without the modbus feature).
  uint32_t tcp_frame_bytes, generated_file_bytes;
  uint16_t cluplug_file_bytes, mqtt_file_bytes, modbus_file_bytes;
  // esp-mqtt client (Z-742): its receive and send buffer (each allocated by the client while MQTT is on; both hold
  // the longest MQTT frame of the plugin, checked in plugins/mqtt/mqtt_client.cpp), and the internal free RAM the
  // panel needs before it starts an MQTT session: the session's internal share, the low-memory floor and the room of
  // the web replies that run meanwhile (rule 16: at least heap_min_free_internal plus both buffers).
  uint16_t mqtt_in_buffer_bytes, mqtt_out_buffer_bytes;
  uint32_t mqtt_start_free_bytes;
  // Web replies (Z-743): the chunk buffer of one streamed JSON reply (the reply is sent in parts of this size, never
  // held whole; rule 16: kHttpChunkMin..kHttpChunkMax), and the most bytes of the /api/status reply cache (Z-726: a
  // copy of the last reply served again while fresh; 0 = no cache, every request streams a new reply).
  uint16_t http_chunk_bytes;
  uint32_t status_cache_bytes;
  // Log tail kept across a software restart (Z-881): bytes of the RTC_NOINIT region (header + text) the restart
  // path fills with the last log lines and the next boot replays; 0 = none (rule 16: 0 or
  // kLogTailMin..kLogTailMax, RTC slow memory 8 KB with about 0.5 KB in use).
  uint16_t log_tail_bytes;
  // Fault notifier (platform/docs/contract.md §31, sms-alerts-impl.md §GUI): entries of the notification log (kept in
  // memory and in the state file), faults listed in one generic MQTT message and messages waiting in its delivery
  // queue (rule 31: 1..100, 1..20 and 1..16, the ranges of notify::valid()).
  uint16_t notify_log_entries;
  uint8_t notify_faults_max, notify_outbox;
};

// Sizes of the firmware on this board.
struct Limits
{
  uint8_t tfbus_modules, smartpanels, sensors, sensors_per_hub;
  uint16_t object_slots;
  // Lua heap and coroutines of the Lua engine: both above 0 with `Features::lua`, both 0 without it (rule 14).
  uint32_t lua_heap_bytes;
  uint16_t coroutines;
  uint8_t mqtt_channels, modbus_channels;
  uint16_t log_slots;
  uint32_t devices_json_bytes, client_report_bytes, http_config_body_bytes, heap_min_free_internal,
      heap_min_block_internal;
  // MQTT field picker (docs/clu-plugins.md 12.9): bytes kept of the last message of each input channel and of
  // each topic of a listen session (0 = nothing kept), and the most topics one listen session keeps.
  uint16_t mqtt_last_payload_bytes;
  uint8_t mqtt_listen_topics;
  // Internal RAM the script engine leaves free (Z-515; the Lua heap and the per-object state of the script): an
  // allocation of either in internal RAM is refused when it would leave less, so
  // the network (lwIP, Ethernet receive buffers, MQTT) keeps its room.  At least heap_min_free_internal (rule 11).
  uint32_t script_reserve_internal;
  // Finished req: answers of parked scripts that wait at once for their send (1..4, 2 KB each; a smaller queue only
  // delays answers to the next loop pass, Z-515).
  uint8_t req_answer_slots;
  // Plugin channel tables: ESP32 pin channels and PCF857x instances (board devices plus operator expanders).
  uint8_t esp32_channels, pcf_instances;
  // Buffer sizes (BufferLimits).
  BufferLimits buffers;
  // Free stack bytes (high-water mark) of a task below which its stack counts as low: logged once
  // per state change, `stack_low` on /api/status, /api/memory and /health/ready, an anomaly on the dashboard.
  uint16_t stack_min_free;
  // Idle share of the web server's core [per mille] the web server leaves under back-to-back requests (Z-726): after
  // a request httpd pauses while the idle task of its core got less over the last pacing window, so the tasks of
  // priority 1 on that core and its idle task (task watchdog) keep running.  0 = never pause; below 1000 (rule 18).
  uint16_t http_idle_min_permille;
  // Pin sample period [ms] (operator 2026-10-19, Z-752; 10 ms on every board, operator 2026-10-20, Z-770): the
  // cluplug task samples every input pin (ESP32 channels with or without a module filter, expander ports) once per
  // period; above 0 and a multiple of the cluplug pass (rule 19 and app_config.h).
  uint8_t pin_sample_ms;
  // Fault list (operator 2026-11-25, D8): the most instances of one fault code listed in the fault snapshot (the rest
  // of that code only counted) and the most instances the snapshot holds in total; 1..16 and fault_instances at most
  // fault_entries (rule 30).
  uint8_t fault_instances;
  uint8_t fault_entries;
};

// Firmware class of an image (operator 2026-10-23, docs/tfbus-spec.md 1.3): Full the CLU emulation with the Lua
// engine (PSRAM boards only), Tfbus openClu as one TF-Bus module,
// GateAlarm the CLU_GATE_ALARM identity with the Lua engine and no TF-Bus modules (PSRAM boards only,
// docs/gate-alarm/alarm.md 1.3, 9.1).
enum class Firmware : uint8_t
{
  Full,
  Tfbus,
  GateAlarm,
};

// Module variant (flash, PSRAM) of a board, the partition sizes that follow from it and the firmware class its image
// carries (-DOPENCLU_VARIANT=<id> selects both).  The common fields come from VariantBase, the initializers of the
// board specs stay flat.
struct Variant : VariantBase
{
  uint32_t tftp_file_bytes, tftp_store_bytes;
  Firmware firmware;
};

// Kind of a default plugin bus.
enum class BusKind : uint8_t
{
  OneWire,
  Uart,
  I2c,
};

// Plugin bus created with the factory configuration.
// OneWire: pin_a = GPIO.  Uart: pin_a TX, pin_b RX, pin_c DE (0xFF none), unit = UART number.
// Uart with unit kDefaultBusBoardUart: the board transceiver, pin_a/b/c 0xFF.
// I2c: pin_a SDA, pin_b SCL, unit = controller.  Unused pins are 0xFF.
// `id` names the OneWire and I2c buses; a Uart bus is always named rs485-<n> by buses_defaults() (its `id` is not
// read, kept only for a readable spec line).
struct DefaultBus
{
  BusKind kind;
  const char *id;
  bool enabled;
  uint8_t pin_a, pin_b, pin_c;
  uint8_t unit;
};

// DefaultBus::unit of a UART default bus on the board's own RS485 transceiver (pins 0xFF; the bus file says
// "uart":"board").
constexpr uint8_t kDefaultBusBoardUart = 0xFE;

// One port of a fixed module and the plugin channel it is bound to ("din0" <- "din/di1", docs/clu-plugins.md 4.4).
// `locked`: the binding is wired on the board and cannot change even in a set that is not locked (operator
// 2026-10-23, Z-794): the port keeps this target, and an ESP32 channel it names keeps the mode of the port (din or
// dout) and the factory invert (true on a kCapActiveLow input pin, false otherwise).
struct FixedBinding
{
  const char *port;   // port id of the module type (grenton_devices catalogue)
  const char *target; // "<plugin>/<channel>"
  bool locked = false;
};

// Longest FixedModule::name (grenton_devices kNameMax, checked there by a static_assert).
constexpr uint8_t kFixedNameMax = 32;

// One TF-Bus module the board always carries: its catalogue type, its name (1..kFixedNameMax printable characters;
// with a locked set the only name the module may have, Z-936) and the bindings of its ports (a port not listed
// has no binding).  Its serial number is the one openClu gives the module in this position of the list
// (grenton_devices default_sn, slot = position + 1).
struct FixedModule
{
  const char *type;
  const char *name;
  const FixedBinding *bindings;
  uint8_t binding_count;
};

// Module set of the board.  count 0: the module list is configured on the web page (add, remove, bind).  count > 0:
// the list holds exactly these modules in this order (no add or remove; 1-Wire sensors hang on their hub module);
// `locked` also fixes their names and every port to this table (a port the table does not list stays empty; every
// binding counts as locked, FixedBinding::locked implied; a write that changes one is refused, op. 2026-11-09, Z-936).
// `open` (with count > 0): the fixed modules come first and cannot be removed or change type or serial number, further
// modules configured on the web page may follow them (Z-794).
// `factory_inputs`: the factory configuration of the ESP32 plugin (no /plugins/esp32.json yet) puts every pin channel
// a binding of an input port of this table names into the digital-input mode, so a fresh board reads its fixed inputs
// at once (Z-717); without it every channel starts off and the operator enables it on the web page.
struct ModuleSet
{
  const FixedModule *modules;
  uint8_t count;
  bool locked;
  bool factory_inputs;
  bool open = false;
};

// True when binding `bind` of a fixed module of `set` is locked: marked FixedBinding::locked (Z-794), or any binding
// of a locked set (ModuleSet::locked implies it, op. 2026-11-09, Z-936).  The one rule every lock check uses.
constexpr bool binding_locked(const ModuleSet &set, const FixedBinding &bind)
{
  return set.locked || bind.locked;
}

// Load capacitance the board RTC crystal needs (PCF85063 Control_1 CAP_SEL, Z-779): None on a board without an RTC.
enum class RtcLoad : uint8_t
{
  None,
  Pf7,
  Pf12_5,
};

// Chip of the board RTC (Features::rtc): None on a board without one.
enum class RtcChip : uint8_t
{
  None,
  Pcf85063,
  Ds3231,
};

// Sizes of the GATE ALARM identity of a board (docs/gate-alarm/alarm.md 6.2): every board spec has one block
// (kGateAlarm); a board without a GateAlarm class sets every field 0 (gate_alarm_plan_ok()).
struct GateAlarmPlan
{
  uint8_t devices;       // alarm devices (detectors, keypads) the image tracks by id
  uint8_t zones;         // alarm zones (partitions) of the panel, 1-32
  uint8_t scenes;        // scenes the image can trigger, at most 56
  uint8_t stale_topics;  // MQTT state topics remembered while they are stale
  uint8_t name_bytes;    // longest device, zone or scene name in bytes
  uint8_t command_queue; // commands waiting for the alarm bridge
};

// Kind of the board's fixed outputs (op. 2026-11-29): what the outputs of its board devices and fixed modules switch,
// so the web page names them by the terminal ("Przekaźnik K1" on the KC868 boards, "Wyjście DO1" on the Waveshare
// ESP32-S3-POE-ETH-8DI-8DO).  None on a board without fixed outputs (validate_board() rule 32).
enum class OutputKind : uint8_t
{
  None,
  Relay,      // relay contacts
  Transistor, // transistor (Darlington) switches of a DC load
};

// Pin value of TfbusSpec for "none" (no DE line: automatic direction; no TF-Bus class: every pin).
inline constexpr uint8_t kNoTfbusPin = 0xFF;

// TF-Bus module facts of a board (docs/tfbus-spec.md 5.1, 5.7): the UART and its TX, RX and DE pins (`de` kNoTfbusPin
// for a transceiver with automatic direction) and the module types the tfbus image of the board offers.  A board
// without a Tfbus class has every pin kNoTfbusPin and every type false.
struct TfbusSpec
{
  uint8_t uart, tx, rx, de;
  struct
  {
    bool io_din8, din_mini, smartpanel;
  } module_types;
};

// TfbusSpec of a board without a Tfbus class.
inline constexpr TfbusSpec kNoTfbus{ kNoTfbusPin, kNoTfbusPin, kNoTfbusPin, kNoTfbusPin, { false, false, false } };

// Lines of the IO_MODULE_DIN_8 model of the tfbus image (TfbusSpec::module_types.io_din8, Z-992): GPIO of the inputs
// DIN1..DIN8 (free input pins of the table; a kCapActiveLow pin reads active when low) and the index in
// BoardDef::devices of the 8-channel output device of DOUT1..DOUT8; kNoTfbusPin everywhere without the IO8 type.
// A block of its own (not in TfbusSpec): the build scripts read kTfbus as exactly five items.
struct TfbusIo8
{
  std::array<uint8_t, 8> din;
  uint8_t dout_device;
};

// TfbusIo8 of a board without the IO8 type.
inline constexpr TfbusIo8 kNoTfbusIo8{ { kNoTfbusPin, kNoTfbusPin, kNoTfbusPin, kNoTfbusPin, kNoTfbusPin, kNoTfbusPin,
                                        kNoTfbusPin, kNoTfbusPin },
                                      kNoTfbusPin };

// The facts of one firmware class of a board: its features, sizes, compiled module families and fixed module set.
struct ClassSpec
{
  Firmware firmware;
  Features features;
  Limits limits;
  ModuleTypes module_types;
  ModuleSet module_set;
};

// Everything a board spec writes about one board: one constexpr instance per board (kBoard), the facts shared by
// every class plus the class list (one ClassSpec per Firmware its variants name, validate_board()).
struct BoardDef
{
  const char *id, *title;
  Chip chip;
  BusMax bus_max;
  const BoardPin *pins;
  uint8_t pin_count;
  const BoardFunction *functions;
  uint8_t function_count;
  const I2cRange *i2c_reserved;
  uint8_t i2c_reserved_count;
  const BoardDevice *devices;
  uint8_t device_count;
  const NetIf *netifs;
  uint8_t netif_count;
  const DefaultBus *default_buses;
  uint8_t default_bus_count;
  const Variant *variants;
  uint8_t variant_count;
  RtcLoad rtc_load; // crystal load of the board RTC (Features::rtc), None without one
  RtcChip rtc_chip; // chip of the board RTC (Features::rtc), None without one
  TfbusSpec tfbus;
  const ClassSpec *classes;
  uint8_t class_count;
  OutputKind fixed_outputs; // kind of the outputs of the board devices and fixed modules (OutputKind)
  TfbusIo8 tfbus_io8 = kNoTfbusIo8; // IO8 model lines of the tfbus image (Z-992)
  // The cpu_clock setting "auto" lowers the CPU clock on this board (op. 2026-12-04, Z-1014).  False on a plain
  // ESP32 with RMII Ethernet: the EMAC driver holds an APB_FREQ_MAX lock all the time and on a 240 MHz ESP32 that
  // mode runs the CPU at 240 MHz too (ESP-IDF pm_impl.c:473-479), so "auto" would never lower; the setting then
  // offers only 80/160/240 with the default 240.
  bool cpu_auto_clock = true;
};

// A board with one of its classes: what a build reads (board::kSpec) and what validate() and the lookups check.  Made
// by resolve() from the BoardDef and the class of the selected variant.
struct BoardSpec : BoardDef, ClassSpec
{
};
static_assert(PlatformSpec<BoardSpec>, "BoardSpec lacks a field the lookups read");

// Returns the board `def` with its class `cls`.
constexpr BoardSpec resolve(const BoardDef &def, const ClassSpec &cls)
{
  return BoardSpec{ def, cls };
}

// Returns class `cls` as a build sees it: with `experimental` false (a build without -DOPENCLU_EXPERIMENTAL_BUILD=1,
// every public image) the RS485 bus and the Modbus channels are off, so the firmware runs as on a board without them
// (G6); the limits stay (the backup body still takes a Modbus file of an experimental image's backup, which a build
// without Modbus ignores); with `experimental` true `cls` unchanged.  op. 2026-11-27 (Z-991): RS485, Modbus
// and the GATE MODBUS identity only in an experimental build.
constexpr ClassSpec build_class(const ClassSpec &cls, bool experimental)
{
  ClassSpec out = cls;
  if (!experimental)
  {
    out.features.rs485 = false;
    out.features.modbus = false;
  }
  return out;
}

// Returns the index of the class of `firmware` in `def`, class_count when it has none.
constexpr uint8_t class_index(const BoardDef &def, Firmware firmware)
{
  for (uint8_t i = 0; i < def.class_count; ++i)
  {
    if (def.classes[i].firmware == firmware)
    {
      return i;
    }
  }
  return def.class_count;
}

} // namespace board_model

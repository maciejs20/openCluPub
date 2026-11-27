#pragma once

// Compile-time validation of a board (board_types.h) and of its task stack table (StackPlan, board_memory.h).
// validate() and validate_stacks() check a BoardSpec (a board with one class); validate_board() and
// validate_board_stacks() check a BoardDef: its class rules (23-28) and then every class with the first two.  Every
// board spec in src/bsp/boards/ ends with static_assert(validate_board(kBoard) == SpecError::Ok) and
// static_assert(validate_board_stacks(kStacks, kBoard) == StackError::Ok); the native test checks one failing case
// per rule.  All return the first rule broken, in the order of their enumerators.
//
// Only constexpr functions: call from any task.

#include "board_lookup.h"
#include "board_memory.h"
#include "board_types.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace board_model
{

// Result of validate(): Ok or the first rule the spec breaks.
enum class SpecError : uint8_t
{
  Ok = 0,
  DuplicateGpio,          // (1) a GPIO appears twice in the pin table
  RoleWithCaps,           // (2) a pin with a role has caps
  MissingDisplayPin,      // (3) display: LcdData D0..D15, LcdPclk/De/Hsync/Vsync
  MissingTouchPin,        // (3) touch: TouchInt, I2cSda, I2cScl
  MissingEthernet,        // (3) ethernet: an Ethernet netif with its PHY facts (RMII) or SPI clock (W5500) and
                          //     Role::Eth pins; or eth_spi without ethernet
  EthernetNoDriver,       // (3) a netif whose driver the build leaves out: a W5500 without eth_spi, RMII with it
  CapOnNoPullPin,         // (4) Dout/UartTx/OneWire/I2c cap on a kCapNoPull pin
  FunctionPinWithoutRole, // (5) a board function pin is missing or has no role
  DeviceNotReserved,      // (6) a device address outside every i2c_reserved range
  DefaultBusPin,          // (7) a default bus pin not free or without the matching cap, or a board-UART default
                          //     bus with a pin, without the transceiver roles or without the rs485 feature
  DefaultBusCount,        // (7) more default buses of a kind than bus_max (a board-UART bus not counted, as in
                          //     resource_alloc), or more than one board-UART default bus
  VariantWithoutPsram,    // (8) the psram feature on and a variant without PSRAM
  VariantPsramUnused,     // (8) the psram feature off and a variant with PSRAM
  NoPsramDynamicFeature,  // (8) the psram feature off with lua, display, smartpanel or assets
  SmartpanelLimit,        // (9) smartpanels > 1, or > 0 without the smartpanel feature
  LimitAboveClu,          // (10) a limit above the CLU (48 modules, 160 sensors, 400 object slots)
  ReserveBelowHeapMin,    // (11) script_reserve_internal below heap_min_free_internal
  FixedAboveLimit,        // (12) more fixed modules than tfbus_modules
  PcfBelowDevices,        // (13) pcf_instances below the number of board devices
  ScriptLimits,           // (14) Lua heap/coroutines not matching the lua feature, static engine sizes 0 without it
  FixedTypeNotCompiled,   // (15) a fixed module of a type whose family ModuleTypes leaves out
  BufferLimits,           // (16) buffers: telnet queue above the CLU, a Modbus file without Modbus, or (no PSRAM) the
                          //      start blocks above their internal budget or one operation block above the heap floor
  SmartpanelWithoutLua,   // (17) the smartpanel feature without lua (the SmartPanel objects run in the Lua engine),
                          //      unless the image is the TF-Bus SmartPanel module (tfbus_slave and the board's
                          //      kTfbus.module_types.smartpanel: the screen shows the module model)
  HttpIdleFloor,          // (18) the web server's idle floor of 1000 per mille or more (pausing never reaches it)
  PinSampling,            // (19) pin sample period 0
  FileStore,              // (20) a variant's file store limits: per file above the total, or the total not below its
                          //      LittleFS partition (the plugin files, devices.json and the metadata need room too)
  RtcLoad,                // (21) the rtc feature not matching rtc_chip (None without it, a chip with it), or a crystal
                          //      load (rtc_load) on a board whose RTC is not a PCF85063 or a PCF85063 without one
  FixedEsp32Channel,      // (22) a fixed binding to the ESP32 plugin that is not "esp32/gpio<n>" of a pin with an
                          //      ESP32 channel (a channel pin among the first esp32_channels of the table)
  VariantClass,           // (23) a variant whose firmware has not exactly one class, or a class no variant names
  FullWithoutPsram,       // (24) a variant of the Full or GateAlarm class without PSRAM (operator 2026-10-23, Q1)
  ClassFeatures,          // (25) class features not matching the class: Full lua, clu, no tfbus_slave; Lite no lua,
                          //      clu, no tfbus_slave; Tfbus no lua, no clu, tfbus_slave, no mqtt, no ethernet, wifi;
                          //      GateAlarm lua, clu, gate_alarm, no TF-Bus, bus, SmartPanel or display feature, no
                          //      module family or fixed module; gate_alarm only in GateAlarm; in every class mqtt
                          //      and modbus need clu, mqtt_tls needs mqtt
  TfbusPins,              // (26) a Tfbus class without the TF-Bus UART, TX or RX of TfbusSpec, a TF-Bus line that is
                          //      no pin with a hardware role (a user GPIO), or DE on a strapping pin
  TfbusSmartpanel,        // (27) a Tfbus class offering the SmartPanel module type without a display
  UsbConsole,             // (28) the usb_console feature on a chip other than the ESP32-S3, with Wi-Fi, or on a
                          //      board whose pin table has no USB-Serial-JTAG pin (Role::UsbJtag)
  FixedModuleName,        // (29) a fixed module without a name or with one longer than kFixedNameMax (Z-936)
  FaultLimits,            // (30) fault_instances outside 1..16 or above fault_entries
  NotifyLimits,           // (31) with the notify feature: notifier log entries outside 1..100, faults per message
                          //      outside 1..20 or delivery queue outside 1..16; without it: any of them not 0
};

// CLU limits a board may not exceed (rule 10).
constexpr uint8_t kCluMaxTfbusModules = 48;
constexpr uint8_t kCluMaxSensors = 160;
constexpr uint16_t kCluMaxObjectSlots = 400;
// Telnet 23 log queue of the CLU (rule 16; telnet_log kQueueBytes).
constexpr uint32_t kCluTelnetQueueBytes = 10000;
// Upper bounds of one item of the start blocks counted by rule 16 (checked in test_board_spec against the real
// sizes): a log ring slot with its 200-character text (logring::LogRing::storage_size(1, 200) = 216), a memory registry
// row (mem_registry::Entry, 64 B) and a tracked block (mem_registry::Block, 12 B on the ESP32, 16 B on a 64-bit host).
constexpr uint32_t kLogSlotBytesMax = 216;
constexpr uint32_t kRegistryRowBytesMax = 72;
constexpr uint32_t kRegistryBlockBytesMax = 16;
// The Grenton TCP block of one frame is at most this many times the frame (cipher, plaintext and two body rewrite
// buffers, grenton/proto/tcp/tcp_io.cpp) plus kTcpFrameBlockExtra.
constexpr uint32_t kTcpFrameBlockFactor = 4;
constexpr uint32_t kTcpFrameBlockExtra = 256;
// Web reply chunk bounds (rule 16, Z-743): at least 256 B, so the chunk framing (hex length and two CRLF, at most 10 B)
// stays below 4 % of a chunk; at most 16 KB, above which the chunk buffer holds a whole reply again.
constexpr uint32_t kHttpChunkMin = 256;
constexpr uint32_t kHttpChunkMax = 16384;
// Socket counts (rule 16, Z-877): the TCP frame channel 2001 serves at most the CLU's clients (MAX_CLIENTS = 30 of the
// CLU TCP task, dump 5.13.02 `tcp_prepare_socket_list` 0xbe4ca `CMP R4, #30`) and at least one; the web server keeps
// at least one client while the TFTP window borrows one of its sockets (socket_budget::http_clients_during_tftp).
constexpr uint8_t kCluTcpClients = 30;
constexpr uint8_t kHttpClientsMin = 2;
// Log tail region bounds (rule 16, Z-881): 2 KB keeps the last ~30 lines of ~70 B; 4 KB is half of the 8 KB RTC slow
// memory of the ESP32 and ESP32-S3, of which the 0.5.51 images use about 0.5 KB (.rtc_noinit 496 B, .rtc.data up to
// 8 B, .rtc_slow_reserved 24 B on the ESP32; xtensa size -A of every 0.5.51 firmware.elf).
constexpr uint32_t kLogTailMin = 2048;
constexpr uint32_t kLogTailMax = 4096;

namespace detail
{

// Returns the pin of `gpio` in the table, nullptr when absent.
constexpr const BoardPin *find_spec_pin(const BoardDef &spec, uint8_t gpio)
{
  for (uint8_t i = 0; i < spec.pin_count; ++i)
  {
    if (spec.pins[i].gpio == gpio)
    {
      return &spec.pins[i];
    }
  }
  return nullptr;
}

// Rule 1: true when every GPIO number appears at most once.
constexpr bool gpio_unique(const BoardSpec &spec)
{
  for (uint8_t i = 0; i < spec.pin_count; ++i)
  {
    for (uint8_t j = static_cast<uint8_t>(i + 1); j < spec.pin_count; ++j)
    {
      if (spec.pins[i].gpio == spec.pins[j].gpio)
      {
        return false;
      }
    }
  }
  return true;
}

// Rule 2: true when every pin with a role has caps 0.
constexpr bool roles_without_caps(const BoardSpec &spec)
{
  for (uint8_t i = 0; i < spec.pin_count; ++i)
  {
    if (spec.pins[i].role != Role::None && spec.pins[i].caps != kCapNone)
    {
      return false;
    }
  }
  return true;
}

// Rule 3 (display): true when D0..D15 each have one pin and the sync/clock roles exist.
constexpr bool display_pins(const BoardSpec &spec)
{
  for (uint8_t line = 0; line < 16; ++line)
  {
    if (pin_count_of(spec, Role::LcdData, line) != 1)
    {
      return false;
    }
  }
  return pin_of(spec, Role::LcdPclk) != 0xFF && pin_of(spec, Role::LcdDe) != 0xFF &&
         pin_of(spec, Role::LcdHsync) != 0xFF && pin_of(spec, Role::LcdVsync) != 0xFF;
}

// Rule 3 (touch): true when TouchInt, I2cSda and I2cScl have pins.
constexpr bool touch_pins(const BoardSpec &spec)
{
  return pin_of(spec, Role::TouchInt) != 0xFF && pin_of(spec, Role::I2cSda) != 0xFF &&
         pin_of(spec, Role::I2cScl) != 0xFF;
}

// Rule 3 (ethernet): true when every Eth line of `lines` has a pin.
constexpr bool eth_lines_present(const BoardSpec &spec, std::initializer_list<uint8_t> lines)
{
  for (const uint8_t line : lines)
  {
    if (pin_of(spec, Role::Eth, line) == 0xFF)
    {
      return false;
    }
  }
  return true;
}

// Rule 3 (ethernet): true when `nif` is an Ethernet interface with what its driver needs.  RMII: a PHY chip, a clock
// source and the Eth pins of the RMII lines, MDC, MDIO and the reference clock.  W5500: an SPI clock above 0 and the
// Eth pins of SCLK, MOSI, MISO and CS (INT and RST optional).  False for a Wi-Fi interface.  Whether the build carries
// the driver of the kind is netifs_with_driver().
constexpr bool ethernet_netif_ok(const BoardSpec &spec, const NetIf &nif)
{
  if (nif.kind == NetKind::EthSpiW5500)
  {
    return nif.spi_mhz > 0 &&
           eth_lines_present(spec, { kEthLineSpiSclk, kEthLineSpiMosi, kEthLineSpiMiso, kEthLineSpiCs });
  }
  if (nif.kind != NetKind::EthRmii || nif.phy == EthPhy::None || nif.clock == EthClock::None)
  {
    return false;
  }
  return eth_lines_present(spec, { kEthLineRmii, kEthLineMdc, kEthLineMdio, kEthLineClk });
}

// Rule 3 (ethernet): true when one netif is a complete Ethernet interface (ethernet_netif_ok()).
constexpr bool ethernet_pins(const BoardSpec &spec)
{
  bool ok = false;
  for (uint8_t i = 0; i < spec.netif_count; ++i)
  {
    ok = ok || ethernet_netif_ok(spec, spec.netifs[i]);
  }
  return ok;
}

// Rule 4: true when no kCapNoPull pin offers an output, UART TX, 1-Wire or I2C cap.
constexpr bool no_pull_caps(const BoardSpec &spec)
{
  constexpr PinCap kNeedPull = kCapDout | kCapUartTx | kCapOneWire | kCapI2c;
  for (uint8_t i = 0; i < spec.pin_count; ++i)
  {
    if ((spec.pins[i].caps & kCapNoPull) != 0 && (spec.pins[i].caps & kNeedPull) != 0)
    {
      return false;
    }
  }
  return true;
}

// Rule 5: true when every board function pin is in the table with a role.
constexpr bool function_pins_have_roles(const BoardSpec &spec)
{
  for (uint8_t f = 0; f < spec.function_count; ++f)
  {
    for (uint8_t k = 0; k < spec.functions[f].pin_count; ++k)
    {
      const BoardPin *p = find_spec_pin(spec, spec.functions[f].pins[k]);
      if (p == nullptr || p->role == Role::None)
      {
        return false;
      }
    }
  }
  return true;
}

// Rule 6: true when every device address lies in an i2c_reserved range.
constexpr bool devices_reserved(const BoardSpec &spec)
{
  for (uint8_t d = 0; d < spec.device_count; ++d)
  {
    bool inside = false;
    for (uint8_t r = 0; r < spec.i2c_reserved_count; ++r)
    {
      const I2cRange &range = spec.i2c_reserved[r];
      inside = inside || (spec.devices[d].i2c_addr >= range.first && spec.devices[d].i2c_addr <= range.last);
    }
    if (!inside)
    {
      return false;
    }
  }
  return true;
}

// Rule 7: true when `gpio` is 0xFF (unused, only if `optional`) or a free pin with `cap`.
constexpr bool bus_pin_ok(const BoardSpec &spec, uint8_t gpio, PinCap cap, bool optional)
{
  if (gpio == 0xFF)
  {
    return optional;
  }
  const BoardPin *p = find_spec_pin(spec, gpio);
  return p != nullptr && p->role == Role::None && (p->caps & cap) != 0;
}

// Rule 7: true when the spec has a pin with `role`.
constexpr bool has_role(const BoardSpec &spec, Role role)
{
  for (uint8_t i = 0; i < spec.pin_count; ++i)
  {
    if (spec.pins[i].role == role)
    {
      return true;
    }
  }
  return false;
}

// Rule 7: true when the pins of one default bus are free with the caps of its kind.  A UART default bus on the
// board transceiver (unit kDefaultBusBoardUart) has no pins of its own (all 0xFF) and needs the transceiver lines
// (Role::Rs485Tx and Role::Rs485Rx) in the spec.
constexpr bool default_bus_pins(const BoardSpec &spec, const DefaultBus &bus)
{
  switch (bus.kind)
  {
  case BusKind::OneWire:
    return bus_pin_ok(spec, bus.pin_a, kCapOneWire, false);
  case BusKind::Uart:
    if (bus.unit == kDefaultBusBoardUart)
    {
      return bus.pin_a == 0xFF && bus.pin_b == 0xFF && bus.pin_c == 0xFF && has_role(spec, Role::Rs485Tx) &&
             has_role(spec, Role::Rs485Rx);
    }
    return bus_pin_ok(spec, bus.pin_a, kCapUartTx, false) && bus_pin_ok(spec, bus.pin_b, kCapUartRx, false) &&
           bus_pin_ok(spec, bus.pin_c, kCapDout, true);
  case BusKind::I2c:
    return bus_pin_ok(spec, bus.pin_a, kCapI2c, false) && bus_pin_ok(spec, bus.pin_b, kCapI2c, false);
  }
  return false;
}

// Rule 7: true when `bus` is a UART default bus on the board transceiver.
constexpr bool is_board_uart(const DefaultBus &bus)
{
  return bus.kind == BusKind::Uart && bus.unit == kDefaultBusBoardUart;
}

// Rule 7: returns how many default buses have `kind`; board-UART buses are left out, as resource_alloc leaves the
// board UART out of the bus_max.uart count (it is not one of the plugin UARTs).
constexpr uint8_t default_bus_count(const BoardSpec &spec, BusKind kind)
{
  uint8_t n = 0;
  for (uint8_t i = 0; i < spec.default_bus_count; ++i)
  {
    const DefaultBus &b = spec.default_buses[i];
    n = static_cast<uint8_t>(n + (b.kind == kind && !is_board_uart(b) ? 1 : 0));
  }
  return n;
}

// Rule 7: returns how many default buses are on the board transceiver.
constexpr uint8_t board_uart_bus_count(const BoardSpec &spec)
{
  uint8_t n = 0;
  for (uint8_t i = 0; i < spec.default_bus_count; ++i)
  {
    n = static_cast<uint8_t>(n + (is_board_uart(spec.default_buses[i]) ? 1 : 0));
  }
  return n;
}

// Rule 8: the psram feature decides the memory model of the board.  On: every variant has PSRAM (the Lua heap, the
// stacks of most tasks and the large buffers live there, operator 2026-10-17).  Off: no variant has PSRAM and the
// board is a static-engine board without display, SmartPanel and assets (the no-PSRAM exception of the LITE
// variant, operator 2026-10-18, docs/architektura.md "LITE variant").
constexpr SpecError check_psram(const BoardSpec &spec)
{
  const Features &f = spec.features;
  for (uint8_t v = 0; v < spec.variant_count; ++v)
  {
    const bool has = spec.variants[v].psram != PsramType::None;
    if (f.psram != has)
    {
      return f.psram ? SpecError::VariantWithoutPsram : SpecError::VariantPsramUnused;
    }
  }
  if (!f.psram && (f.lua || f.display || f.smartpanel || f.assets))
  {
    return SpecError::NoPsramDynamicFeature;
  }
  return SpecError::Ok;
}

// Rule 14: true when every static engine size is 0.
constexpr bool static_sizes_zero(const Limits &l)
{
  return l.script_line_bytes == 0 && l.static_anomalies == 0 && l.static_waits == 0 && l.static_text_max == 0;
}

// Rule 14: true when every static engine size is above 0.
constexpr bool static_sizes_set(const Limits &l)
{
  return l.script_line_bytes > 0 && l.static_anomalies > 0 && l.static_waits > 0 && l.static_text_max > 0;
}

// Rule 14: true when the script sizes match the engine.  Lua: a Lua heap and coroutines, every static engine size 0
// (that engine is not compiled).  Static engine (no lua): no Lua heap or coroutine, and a parser line buffer, the
// anomaly list, the waiting bodies and the text limit above 0 (Z-719; the program tables are sized by each load,
// 2026-10-19; P-45).  No CLU emulation (no clu, the tfbus class): no script engine, every size 0.
constexpr bool script_limits_ok(const BoardSpec &spec)
{
  const Limits &l = spec.limits;
  const bool lua_zero = l.lua_heap_bytes == 0 && l.coroutines == 0;
  if (!spec.features.clu)
  {
    return lua_zero && static_sizes_zero(l);
  }
  if (spec.features.lua)
  {
    return l.lua_heap_bytes > 0 && l.coroutines > 0 && static_sizes_zero(l);
  }
  return lua_zero && static_sizes_set(l);
}

// Rule 22: true when `gpio` is a pin of a board function of `spec`.
constexpr bool on_function(const BoardSpec &spec, uint8_t gpio)
{
  for (uint8_t f = 0; f < spec.function_count; ++f)
  {
    for (uint8_t i = 0; i < spec.functions[f].pin_count; ++i)
    {
      if (spec.functions[f].pins[i] == gpio)
      {
        return true;
      }
    }
  }
  return false;
}

// Rule 22: index of the ESP32 channel of `gpio` (the channel pins in table order, as the ESP32 plugin takes them: a
// free pin with caps or a board function pin), 0xFF when `gpio` is no channel pin.
constexpr uint8_t esp32_channel_index(const BoardSpec &spec, uint8_t gpio)
{
  uint8_t n = 0;
  for (uint8_t i = 0; i < spec.pin_count; ++i)
  {
    const BoardPin &p = spec.pins[i];
    if (!((p.role == Role::None && p.caps != kCapNone) || on_function(spec, p.gpio)))
    {
      continue;
    }
    if (p.gpio == gpio)
    {
      return n;
    }
    ++n;
  }
  return 0xFF;
}

// Rule 22: true when `target` names the ESP32 plugin ("esp32/...").
constexpr bool esp32_target(const char *target)
{
  constexpr char kPrefix[] = "esp32/";
  for (unsigned i = 0; i + 1u < sizeof kPrefix; ++i)
  {
    if (target == nullptr || target[i] != kPrefix[i])
    {
      return false;
    }
  }
  return true;
}

// Rule 22: GPIO number of an ESP32 target "esp32/gpio<n>" (n 0-255) into `gpio`; false for any other text.
constexpr bool esp32_target_gpio(const char *target, uint8_t &gpio)
{
  constexpr char kChannel[] = "gpio";
  const char *d = target + sizeof "esp32/" - 1;
  for (unsigned i = 0; i + 1u < sizeof kChannel; ++i, ++d)
  {
    if (*d != kChannel[i])
    {
      return false;
    }
  }
  unsigned v = 0;
  if (*d == '\0')
  {
    return false;
  }
  for (; *d != '\0'; ++d)
  {
    if (*d < '0' || *d > '9' || v > 25)
    {
      return false;
    }
    v = v * 10 + static_cast<unsigned>(*d - '0');
  }
  gpio = static_cast<uint8_t>(v);
  return v < 256;
}

// Rule 22: true when every ESP32 target of the fixed bindings is "esp32/gpio<n>" of a pin with a channel among the
// first esp32_channels.
constexpr bool fixed_esp32_channels(const BoardSpec &spec)
{
  for (uint8_t m = 0; m < spec.module_set.count; ++m)
  {
    const FixedModule &mod = spec.module_set.modules[m];
    for (uint8_t b = 0; b < mod.binding_count; ++b)
    {
      uint8_t gpio = 0;
      if (esp32_target(mod.bindings[b].target) && (!esp32_target_gpio(mod.bindings[b].target, gpio) ||
                                                   esp32_channel_index(spec, gpio) >= spec.limits.esp32_channels))
      {
        return false;
      }
    }
  }
  return true;
}

// Rule 29 (Z-936): true when every module of the fixed set has a name of 1..kFixedNameMax characters.
constexpr bool fixed_names_ok(const BoardSpec &spec)
{
  for (uint8_t i = 0; i < spec.module_set.count; ++i)
  {
    const char *name = spec.module_set.modules[i].name;
    if (name == nullptr || name[0] == '\0')
    {
      return false;
    }
    std::size_t n = 0;
    while (name[n] != '\0' && n <= kFixedNameMax)
    {
      ++n;
    }
    if (n > kFixedNameMax)
    {
      return false;
    }
  }
  return true;
}

// Rule 15: true when every module of the fixed set has a type of a compiled family.
constexpr bool fixed_types_compiled(const BoardSpec &spec)
{
  for (uint8_t i = 0; i < spec.module_set.count; ++i)
  {
    if (!module_type_compiled(spec.module_types, spec.module_set.modules[i].type))
    {
      return false;
    }
  }
  return true;
}

// Rule 3 (ethernet): true when the build carries the driver of every Ethernet netif.  The eth_spi feature selects the
// W5500 driver (net/link/eth_w5500.cpp) and leaves out the RMII one (net/link/eth_rmii.cpp, scripts/build/
// features.py), so a W5500 needs eth_spi and an RMII interface needs it off; a mismatch is refused at compile time
// instead of failing at run time.
constexpr bool netifs_with_driver(const BoardSpec &spec)
{
  for (uint8_t i = 0; i < spec.netif_count; ++i)
  {
    const NetKind kind = spec.netifs[i].kind;
    if ((kind == NetKind::EthSpiW5500 && !spec.features.eth_spi) ||
        (kind == NetKind::EthRmii && spec.features.eth_spi))
    {
      return false;
    }
  }
  return true;
}

// Rules 1–2 and 3: pin table and the roles the features need.
constexpr SpecError check_pins(const BoardSpec &spec)
{
  if (!gpio_unique(spec))
  {
    return SpecError::DuplicateGpio;
  }
  if (!roles_without_caps(spec))
  {
    return SpecError::RoleWithCaps;
  }
  if (spec.features.display && !display_pins(spec))
  {
    return SpecError::MissingDisplayPin;
  }
  if (spec.features.touch && !touch_pins(spec))
  {
    return SpecError::MissingTouchPin;
  }
  if ((spec.features.ethernet && !ethernet_pins(spec)) || (spec.features.eth_spi && !spec.features.ethernet))
  {
    return SpecError::MissingEthernet;
  }
  if (!netifs_with_driver(spec))
  {
    return SpecError::EthernetNoDriver;
  }
  return SpecError::Ok;
}

// Rule 7: default bus pins and counts against bus_max; a board-UART bus needs the rs485 feature in a class with the
// CLU emulation (the plugin host drives the transceiver only with it) and there is one board transceiver.
constexpr SpecError check_buses(const BoardSpec &spec)
{
  for (uint8_t i = 0; i < spec.default_bus_count; ++i)
  {
    if (!default_bus_pins(spec, spec.default_buses[i]))
    {
      return SpecError::DefaultBusPin;
    }
  }
  const uint8_t board_uarts = board_uart_bus_count(spec);
  // The default buses are plugin buses: a class without the CLU emulation (no plugin host) does not use them, and a
  // GateAlarm class has no RS-485 plugin (docs/gate-alarm/alarm.md 1.3), so its board UART default stays unused.
  if (board_uarts > 0 && spec.features.clu && !spec.features.rs485 && !spec.features.gate_alarm)
  {
    return SpecError::DefaultBusPin;
  }
  if (board_uarts > 1 || default_bus_count(spec, BusKind::OneWire) > spec.bus_max.onewire ||
      default_bus_count(spec, BusKind::Uart) > spec.bus_max.uart ||
      default_bus_count(spec, BusKind::I2c) > spec.bus_max.i2c_own)
  {
    return SpecError::DefaultBusCount;
  }
  return SpecError::Ok;
}

// Rules 9–13: SmartPanel count, limits against the CLU, the script reserve against the low-memory restart, the fixed
// module set against the module limit and the PCF857x instances against the board devices.
constexpr SpecError check_limits(const BoardSpec &spec)
{
  if (spec.limits.smartpanels > 1 || (spec.limits.smartpanels > 0 && !spec.features.smartpanel))
  {
    return SpecError::SmartpanelLimit;
  }
  if (spec.limits.tfbus_modules > kCluMaxTfbusModules || spec.limits.sensors > kCluMaxSensors ||
      spec.limits.object_slots > kCluMaxObjectSlots)
  {
    return SpecError::LimitAboveClu;
  }
  // Rule 11: a script that may fill internal RAM down to its reserve must not reach the low-memory restart.
  if (spec.limits.script_reserve_internal < spec.limits.heap_min_free_internal)
  {
    return SpecError::ReserveBelowHeapMin;
  }
  // Rule 12: the fixed module set fits the module tables of the board.
  if (spec.module_set.count > spec.limits.tfbus_modules)
  {
    return SpecError::FixedAboveLimit;
  }
  // Rule 13: every board expander device has its PCF857x instance.
  if (spec.limits.pcf_instances < spec.device_count)
  {
    return SpecError::PcfBelowDevices;
  }
  return SpecError::Ok;
}

// Rule 16: internal RAM the start blocks take without PSRAM: log ring, telnet queue, MQTT outbox, memory registry and
// the MQTT picker (last message of every input channel and listen topic).
constexpr uint32_t fixed_internal_bytes(const Limits &l)
{
  const BufferLimits &b = l.buffers;
  return l.log_slots * kLogSlotBytesMax + b.telnet_queue_bytes + b.mqtt_outbox_bytes +
         b.registry_rows * kRegistryRowBytesMax + b.registry_blocks * kRegistryBlockBytesMax +
         static_cast<uint32_t>(l.mqtt_last_payload_bytes) * (l.mqtt_channels + l.mqtt_listen_topics);
}

// Rule 16: the largest block one operation takes (TCP frame block, built file, plugin files); 0 when all are 0.
constexpr uint32_t largest_operation_bytes(const BufferLimits &b)
{
  const uint32_t tcp = b.tcp_frame_bytes > 0 ? b.tcp_frame_bytes * kTcpFrameBlockFactor + kTcpFrameBlockExtra : 0;
  const uint32_t sizes[] = { tcp, b.generated_file_bytes,
                             b.cluplug_file_bytes, b.mqtt_file_bytes, b.modbus_file_bytes };
  uint32_t most = 0;
  for (const uint32_t n : sizes)
  {
    most = n > most ? n : most;
  }
  return most;
}

// Log tail part of rule 16 (Z-881): none (0) or kLogTailMin..kLogTailMax bytes.
constexpr bool log_tail_ok(const BufferLimits &b)
{
  return b.log_tail_bytes == 0 || (b.log_tail_bytes >= kLogTailMin && b.log_tail_bytes <= kLogTailMax);
}

// Rule 16: buffer sizes.  Every board: the telnet queue at most the CLU's, no Modbus file without the modbus feature,
// the MQTT start threshold at least the low-memory floor plus both esp-mqtt buffers (Z-742), the web reply chunk
// within kHttpChunkMin..kHttpChunkMax (Z-743), 1..kCluTcpClients TCP 2001 connections and at least kHttpClientsMin web
// clients (Z-877), a log tail of 0 or kLogTailMin..kLogTailMax bytes (Z-881).  Without PSRAM: no /api/status reply
// cache (Z-743), the start blocks within fixed_internal_budget, and no operation block above heap_min_free_internal
// (one operation must not take the room the low-memory restart keeps).
constexpr bool buffer_limits_ok(const BoardSpec &spec)
{
  const BufferLimits &b = spec.limits.buffers;
  if (b.telnet_queue_bytes > kCluTelnetQueueBytes || (!spec.features.modbus && b.modbus_file_bytes > 0))
  {
    return false;
  }
  if (b.mqtt_start_free_bytes <
      spec.limits.heap_min_free_internal + static_cast<uint32_t>(b.mqtt_in_buffer_bytes) + b.mqtt_out_buffer_bytes)
  {
    return false;
  }
  if (b.http_chunk_bytes < kHttpChunkMin || b.http_chunk_bytes > kHttpChunkMax)
  {
    return false;
  }
  if (b.tcp_conns < 1 || b.tcp_conns > kCluTcpClients || b.http_clients < kHttpClientsMin)
  {
    return false;
  }
  if (!log_tail_ok(b))
  {
    return false;
  }
  if (spec.features.psram)
  {
    return true;
  }
  return b.status_cache_bytes == 0 && fixed_internal_bytes(spec.limits) <= b.fixed_internal_budget &&
         largest_operation_bytes(b) <= spec.limits.heap_min_free_internal;
}

// Rules 14–16 and 29: script sizes of the engine, families and names of the fixed module set, buffer sizes.
constexpr SpecError check_script(const BoardSpec &spec)
{
  if (!script_limits_ok(spec))
  {
    return SpecError::ScriptLimits;
  }
  if (!fixed_types_compiled(spec))
  {
    return SpecError::FixedTypeNotCompiled;
  }
  if (!fixed_names_ok(spec))
  {
    return SpecError::FixedModuleName;
  }
  return buffer_limits_ok(spec) ? SpecError::Ok : SpecError::BufferLimits;
}

// Rule 17: the SmartPanel screen has a source.  In a CLU image it shows the PANEL objects of the Lua engine (their
// objects and hooks are in the lua dirs of features.py, supervisor decision 2026-10-19), so it needs the lua feature;
// in a tfbus image it shows the SMART_PANEL_FM_4 module model (operator 2026-10-24), so it needs tfbus_slave and the
// SmartPanel type among the board's TF-Bus module types.
constexpr bool smartpanel_source_ok(const BoardSpec &spec)
{
  const bool module_model = spec.features.tfbus_slave && spec.tfbus.module_types.smartpanel;
  return !spec.features.smartpanel || spec.features.lua || module_model;
}

// Rules 17 and 21.
constexpr SpecError check_features(const BoardSpec &spec)
{
  if (!smartpanel_source_ok(spec))
  {
    return SpecError::SmartpanelWithoutLua;
  }
  // Rule 21 (Z-779): a board RTC names its chip and a board without one names none; the PCF85063 driver sets CAP_SEL
  // from rtc_load, so a PCF85063 names its crystal load and every other board (no RTC, DS3231) names none.
  const bool chip_ok = spec.features.rtc == (spec.rtc_chip != RtcChip::None);
  const bool load_ok = (spec.rtc_load != RtcLoad::None) == (spec.rtc_chip == RtcChip::Pcf85063);
  return chip_ok && load_ok ? SpecError::Ok : SpecError::RtcLoad;
}

// Rule 18: the idle floor of the web server's pacing is a share below the whole core (Z-726); a floor of 1000 per
// mille or more would pause every request by the longest pause.
constexpr SpecError check_web(const BoardSpec &spec)
{
  return spec.limits.http_idle_min_permille >= 1000 ? SpecError::HttpIdleFloor : SpecError::Ok;
}

// Rule 19 (operator 2026-10-19, Z-752; 10 ms on every board 2026-10-20, Z-770): the cluplug task samples the pins
// every pin_sample_ms, so the period is above 0 (the multiple of the cluplug pass is checked next to that pass in
// app_config.h).
constexpr SpecError check_pin_sampling(const Limits &l)
{
  return l.pin_sample_ms == 0 ? SpecError::PinSampling : SpecError::Ok;
}

// Most fault instances of one code a board may list (rule 30): enough for every instance of a per-device code on the
// largest board (D8, operator 2026-11-25).
constexpr uint8_t kFaultInstancesMax = 16;

// Rule 30 (operator 2026-11-25, D8): the fault snapshot lists 1..kFaultInstancesMax instances of one code and holds at
// least that many in total.
constexpr SpecError check_fault_limits(const Limits &l)
{
  const bool ok = l.fault_instances >= 1 && l.fault_instances <= kFaultInstancesMax &&
                  l.fault_instances <= l.fault_entries;
  return ok ? SpecError::Ok : SpecError::FaultLimits;
}

// Notifier bounds (rule 31): the log of sms-alerts-impl.md §GUI holds at most 100 entries; faults per generic message
// and delivery queue as notify::valid() (platform/docs/contract.md §31: faults_max 1-20, outbox 1-16).
constexpr uint16_t kNotifyLogMax = 100;
constexpr uint8_t kNotifyFaultsMax = 20;
constexpr uint8_t kNotifyOutboxMax = 16;

// Rule 31: with the notify feature the notifier sizes of the board are within the bounds above, each at least 1;
// without it (LITE, operator 2026-11-25) all three are 0, since nothing uses them.
constexpr SpecError check_notify_limits(const BufferLimits &b, bool notify)
{
  if (!notify)
  {
    const bool none = b.notify_log_entries == 0 && b.notify_faults_max == 0 && b.notify_outbox == 0;
    return none ? SpecError::Ok : SpecError::NotifyLimits;
  }
  const bool ok = b.notify_log_entries >= 1 && b.notify_log_entries <= kNotifyLogMax && b.notify_faults_max >= 1 &&
                  b.notify_faults_max <= kNotifyFaultsMax && b.notify_outbox >= 1 &&
                  b.notify_outbox <= kNotifyOutboxMax;
  return ok ? SpecError::Ok : SpecError::NotifyLimits;
}

// Rules 19, 30 and 31 in that order: the pin sample period, the fault list and the notifier sizes (`notify` = the
// notify feature); the first broken.
constexpr SpecError check_runtime_lists(const Limits &l, bool notify)
{
  const SpecError sampling = check_pin_sampling(l);
  if (sampling != SpecError::Ok)
  {
    return sampling;
  }
  const SpecError faults = check_fault_limits(l);
  return faults != SpecError::Ok ? faults : check_notify_limits(l.buffers, notify);
}

// Rule 20 (A-60, 0.5.10): the Grenton file store limits of every variant (TFTP uploads and the CLU logs) fit its
// LittleFS partition: one file at most the total, and the total below the partition size, which also holds the plugin
// files, devices.json, user-storage.txt and the file system metadata.  A variant without a partition size (0) is not
// checked.
constexpr SpecError check_file_store(const BoardSpec &spec)
{
  for (uint8_t v = 0; v < spec.variant_count; ++v)
  {
    const Variant &var = spec.variants[v];
    if (var.tftp_file_bytes > var.tftp_store_bytes ||
        (var.fs_bytes != 0 && var.tftp_store_bytes >= var.fs_bytes))
    {
      return SpecError::FileStore;
    }
  }
  return SpecError::Ok;
}

// Rule 23: true when every variant's firmware has exactly one class and every class is named by a variant.
constexpr bool variant_classes_ok(const BoardDef &def)
{
  for (uint8_t v = 0; v < def.variant_count; ++v)
  {
    uint8_t n = 0;
    for (uint8_t c = 0; c < def.class_count; ++c)
    {
      n = static_cast<uint8_t>(n + (def.classes[c].firmware == def.variants[v].firmware ? 1 : 0));
    }
    if (n != 1)
    {
      return false;
    }
  }
  for (uint8_t c = 0; c < def.class_count; ++c)
  {
    bool named = false;
    for (uint8_t v = 0; v < def.variant_count; ++v)
    {
      named = named || def.variants[v].firmware == def.classes[c].firmware;
    }
    if (!named)
    {
      return false;
    }
  }
  return true;
}

// True for a firmware class whose image needs PSRAM: Full (operator 2026-10-23, Q1) and GateAlarm (the Lua engine,
// docs/gate-alarm/alarm.md 1.3).
constexpr bool class_needs_psram(Firmware fw)
{
  return fw == Firmware::Full || fw == Firmware::GateAlarm;
}

// Rule 24 (operator 2026-10-23, Q1): true when every variant of a class that needs PSRAM (Full, GateAlarm: the Lua
// engine and the SmartPanel need it) has PSRAM; a variant without PSRAM builds only lite or tfbus.
constexpr bool full_has_psram(const BoardDef &def)
{
  for (uint8_t v = 0; v < def.variant_count; ++v)
  {
    if (class_needs_psram(def.variants[v].firmware) && def.variants[v].psram == PsramType::None)
    {
      return false;
    }
  }
  return true;
}

// Rule 25: true when the Modbus plugin comes with the CLU emulation (its plugin host), MQTT over TLS with MQTT, and a
// broker session without the CLU emulation (no MQTT plugin) serves the fault notifier (operator 2026-11-25, Q3).
constexpr bool plugin_features_ok(const Features &f)
{
  return !(f.mqtt && !f.clu && !f.notify) && !(f.mqtt_tls && !f.mqtt) && !(f.modbus && !f.clu);
}

// Rule 25: true when a GateAlarm class runs the GATE ALARM identity alone (docs/gate-alarm/alarm.md 1.3, 7.2, 9.1):
// the Lua engine and the CLU emulation with the gate_alarm set, and none of the TF-Bus module, RS-485, Modbus,
// 1-Wire, I2C expander, analog input, SmartPanel and display features, no module family and an empty fixed module
// set.
constexpr bool gate_alarm_class_ok(const ClassSpec &cls)
{
  const Features &f = cls.features;
  const ModuleTypes &t = cls.module_types;
  const bool needed = f.lua && f.clu && f.gate_alarm;
  const bool none = !f.tfbus_slave && !f.rs485 && !f.modbus && !f.onewire && !f.i2c_expander && !f.adc_value &&
                    !f.smartpanel && !f.display;
  const bool no_modules = !t.io_din8 && !t.din_mini && !t.analog_din && !t.one_wire && !t.smartpanel &&
                          cls.module_set.count == 0;
  return needed && none && no_modules;
}

// Rule 25: true when the class features match the class (docs/tfbus-spec.md 1.3, 5.7): Full runs the CLU emulation in
// the Lua engine, Lite in the static engine, Tfbus is one TF-Bus module without the CLU emulation and Ethernet,
// configured over Wi-Fi (its MQTT broker session only for the notifier, operator 2026-11-25), GateAlarm as
// gate_alarm_class_ok().  Only a GateAlarm class has gate_alarm.  In every class the Modbus plugin needs the CLU
// emulation (the plugin host), MQTT without it the notifier, and MQTT over TLS needs MQTT.  The WebSocket
// status push is never in a Lite image (operator 2026-11-02).
constexpr bool class_features_ok(const ClassSpec &cls)
{
  const Features &f = cls.features;
  if (!plugin_features_ok(f) || f.gate_alarm != (cls.firmware == Firmware::GateAlarm))
  {
    return false;
  }
  switch (cls.firmware)
  {
  case Firmware::Full:
    return f.lua && f.clu && !f.tfbus_slave;
  case Firmware::Lite:
    return !f.lua && f.clu && !f.tfbus_slave && !f.ws_push;
  case Firmware::Tfbus:
    return !f.lua && !f.clu && f.tfbus_slave && !f.ethernet && f.wifi;
  case Firmware::GateAlarm:
    return gate_alarm_class_ok(cls);
  }
  return false;
}

// Rule 26: true when `gpio` is a pin of the table with a hardware role (never a user GPIO the plugins may take) and,
// with `no_strap`, not a strapping pin (the DE line must stay low from power-on, spec R-L6).
constexpr bool tfbus_line_ok(const BoardDef &def, uint8_t gpio, bool no_strap)
{
  const BoardPin *p = find_spec_pin(def, gpio);
  return p != nullptr && p->role != Role::None && !(no_strap && p->strapping);
}

// Rule 26: true when the TF-Bus UART, TX and RX are set, TX and RX are pins with a hardware role, and DE (when set) is
// such a pin and no strapping pin.
constexpr bool tfbus_pins_ok(const BoardDef &def)
{
  const TfbusSpec &t = def.tfbus;
  if (t.uart == kNoTfbusPin || !tfbus_line_ok(def, t.tx, false) || !tfbus_line_ok(def, t.rx, false))
  {
    return false;
  }
  return t.de == kNoTfbusPin || tfbus_line_ok(def, t.de, true);
}

// Rule 28 (operator 2026-10-27, Z-792): true when the class has no USB console, or has it on an ESP32-S3 (the chip
// with the USB-Serial-JTAG port) without Wi-Fi (an open USB-Serial-JTAG terminal stalls Wi-Fi transmission) and the
// pin table wires the port (a Role::UsbJtag pin).
constexpr bool usb_console_ok(const BoardDef &def, const ClassSpec &cls)
{
  if (!cls.features.usb_console)
  {
    return true;
  }
  bool wired = false;
  for (uint8_t i = 0; i < def.pin_count; ++i)
  {
    wired = wired || def.pins[i].role == Role::UsbJtag;
  }
  return def.chip == Chip::Esp32S3 && !cls.features.wifi && wired;
}

// Rules 25-28 of one class: its features, for a Tfbus class the TF-Bus UART pins and the SmartPanel type only with
// a display, and the USB console only where rule 28 allows it.
constexpr SpecError check_class(const BoardDef &def, const ClassSpec &cls)
{
  if (!class_features_ok(cls))
  {
    return SpecError::ClassFeatures;
  }
  if (cls.firmware == Firmware::Tfbus)
  {
    if (!tfbus_pins_ok(def))
    {
      return SpecError::TfbusPins;
    }
    if (def.tfbus.module_types.smartpanel && !cls.features.display)
    {
      return SpecError::TfbusSmartpanel;
    }
  }
  return usb_console_ok(def, cls) ? SpecError::Ok : SpecError::UsbConsole;
}

} // namespace detail

// Returns SpecError::Ok when `spec` keeps rules 1–22, else the first rule it breaks.
constexpr SpecError validate(const BoardSpec &spec)
{
  const SpecError pins = detail::check_pins(spec);
  if (pins != SpecError::Ok)
  {
    return pins;
  }
  if (!detail::no_pull_caps(spec))
  {
    return SpecError::CapOnNoPullPin;
  }
  if (!detail::function_pins_have_roles(spec))
  {
    return SpecError::FunctionPinWithoutRole;
  }
  if (!detail::devices_reserved(spec))
  {
    return SpecError::DeviceNotReserved;
  }
  const SpecError buses = detail::check_buses(spec);
  if (buses != SpecError::Ok)
  {
    return buses;
  }
  const SpecError psram = detail::check_psram(spec);
  if (psram != SpecError::Ok)
  {
    return psram;
  }
  const SpecError limits = detail::check_limits(spec);
  if (limits != SpecError::Ok)
  {
    return limits;
  }
  const SpecError script = detail::check_script(spec);
  if (script != SpecError::Ok)
  {
    return script;
  }
  const SpecError features = detail::check_features(spec);
  if (features != SpecError::Ok)
  {
    return features;
  }
  const SpecError web = detail::check_web(spec);
  if (web != SpecError::Ok)
  {
    return web;
  }
  const SpecError lists = detail::check_runtime_lists(spec.limits, spec.features.notify);
  if (lists != SpecError::Ok)
  {
    return lists;
  }
  const SpecError store = detail::check_file_store(spec);
  if (store != SpecError::Ok)
  {
    return store;
  }
  return detail::fixed_esp32_channels(spec) ? SpecError::Ok : SpecError::FixedEsp32Channel;
}

// Returns SpecError::Ok when board `def` keeps rules 23-27 and every class of it rules 1-22 (validate() of the board
// with that class), else the first rule broken: the class rules first, then the classes in table order.
constexpr SpecError validate_board(const BoardDef &def)
{
  if (!detail::variant_classes_ok(def))
  {
    return SpecError::VariantClass;
  }
  if (!detail::full_has_psram(def))
  {
    return SpecError::FullWithoutPsram;
  }
  for (uint8_t c = 0; c < def.class_count; ++c)
  {
    const SpecError cls = detail::check_class(def, def.classes[c]);
    if (cls != SpecError::Ok)
    {
      return cls;
    }
  }
  for (uint8_t c = 0; c < def.class_count; ++c)
  {
    const SpecError one = validate(resolve(def, def.classes[c]));
    if (one != SpecError::Ok)
    {
      return one;
    }
  }
  return SpecError::Ok;
}

// Result of validate_stacks(): Ok or the first rule the stack table breaks.
enum class StackError : uint8_t
{
  Ok = 0,
  StackBelowMinimum,    // (1) a stack below kMinTaskStackBytes
  ReserveNotAboveGap,   // (2) Lua board: the Lua reserve not above the require gap (kLuaRequireGapBytes, Z-557)
  ReserveNotBelowStack, // (3) Lua board: the Lua reserve not below the grenton stack; static-engine board: not 0
                        //     (a class without the CLU emulation runs no script engine and is not checked)
  PsramWithoutPsram,    // (4) PSRAM stacks (psram or httpd_psram) on a board without the psram feature or with a
                        //     variant without PSRAM
  MqttStackBelowTls,    // (5) mqtt_tls board: the esp-mqtt task stack below kMqttTlsStackBytes
};

namespace detail
{

// Stack rules 2-3: the C-stack guard of the Lua VM above the require gap and below the grenton stack; a static-engine
// board has no Lua VM and its reserve is 0; a class without the CLU emulation runs no script engine (not checked).
constexpr StackError check_lua_reserve(const StackPlan &stacks, const BoardSpec &spec)
{
  if (spec.features.lua && stacks.lua_c_stack_reserve <= kLuaRequireGapBytes)
  {
    return StackError::ReserveNotAboveGap;
  }
  if (spec.features.lua ? stacks.lua_c_stack_reserve >= stacks.grenton
                        : spec.features.clu && stacks.lua_c_stack_reserve != 0)
  {
    return StackError::ReserveNotBelowStack;
  }
  return StackError::Ok;
}

// Stack rule 4: true when PSRAM stacks (task or httpd) come only with the psram feature and PSRAM on every variant.
constexpr bool psram_stacks_ok(const StackPlan &stacks, const BoardSpec &spec)
{
  if (!(stacks.psram || stacks.httpd_psram))
  {
    return true;
  }
  if (!spec.features.psram)
  {
    return false;
  }
  for (uint8_t v = 0; v < spec.variant_count; ++v)
  {
    if (!has_psram(spec.variants[v]))
    {
      return false;
    }
  }
  return true;
}

} // namespace detail

// Returns StackError::Ok when `stacks` of board `spec` keeps rules 1-5, else the first rule it breaks.
constexpr StackError validate_stacks(const StackPlan &stacks, const BoardSpec &spec)
{
  for (const uint32_t bytes : { stacks.grenton, stacks.httpd, stacks.loop_task, stacks.logcon, stacks.cluplug,
                                stacks.cluio, stacks.mqtt_client, stacks.tfbus, stacks.portal })
  {
    if (bytes < kMinTaskStackBytes)
    {
      return StackError::StackBelowMinimum;
    }
  }
  const StackError reserve = detail::check_lua_reserve(stacks, spec);
  if (reserve != StackError::Ok)
  {
    return reserve;
  }
  if (!detail::psram_stacks_ok(stacks, spec))
  {
    return StackError::PsramWithoutPsram;
  }
  if (spec.features.mqtt_tls && stacks.mqtt_client < kMqttTlsStackBytes)
  {
    return StackError::MqttStackBelowTls;
  }
  return StackError::Ok;
}

// Returns StackError::Ok when `stacks` keeps rules 1-5 with every class of board `def` (validate_stacks() of the
// board with that class), else the first rule broken.
constexpr StackError validate_board_stacks(const StackPlan &stacks, const BoardDef &def)
{
  for (uint8_t c = 0; c < def.class_count; ++c)
  {
    const StackError one = validate_stacks(stacks, resolve(def, def.classes[c]));
    if (one != StackError::Ok)
    {
      return one;
    }
  }
  return StackError::Ok;
}

// Most lines of one RGB frame including the vertical porches and sync (ESP-IDF 5.4 LCD peripheral: the vertical
// counter is 10 bits wide; the former check in bsp/display).
constexpr uint32_t kLcdVTotalMax = 1024;

// RGB timing block of a board (Z-866, A1-12): with a display a pixel clock, every sync pulse at least one clock or line
// and the vertical total within kLcdVTotalMax; without a display every timing field 0 and the clock edge false.
constexpr bool display_timing_ok(const DisplayPlan &d)
{
  const uint32_t v_total = static_cast<uint32_t>(d.vsync_pulse) + d.vsync_back + d.height + d.vsync_front;
  if (!d.present)
  {
    return d.lcd_pclk_hz == 0 && d.hsync_pulse == 0 && d.hsync_back == 0 && d.hsync_front == 0 &&
           d.vsync_pulse == 0 && d.vsync_back == 0 && d.vsync_front == 0 && !d.lcd_pclk_active_neg;
  }
  return d.lcd_pclk_hz > 0 && d.hsync_pulse > 0 && d.vsync_pulse > 0 && v_total <= kLcdVTotalMax;
}

// Most alarm zones of the GATE ALARM identity (docs/gate-alarm/alarm.md 6.2) and most scenes (the scene number range
// 201-256 of spec 2.5: 56 numbers).
constexpr uint8_t kGateAlarmZonesMax = 32;
constexpr uint8_t kGateAlarmScenesMax = 56;

// GATE ALARM size block of a board: with a GateAlarm class (`present`) every size above 0, zones at most
// kGateAlarmZonesMax and scenes at most kGateAlarmScenesMax; without one every size 0.
constexpr bool gate_alarm_plan_ok(const GateAlarmPlan &p, bool present)
{
  if (!present)
  {
    return p.devices == 0 && p.zones == 0 && p.scenes == 0 && p.stale_topics == 0 && p.name_bytes == 0 &&
           p.command_queue == 0;
  }
  return p.devices > 0 && p.zones > 0 && p.zones <= kGateAlarmZonesMax && p.scenes > 0 &&
         p.scenes <= kGateAlarmScenesMax && p.stale_topics > 0 && p.name_bytes > 0 && p.command_queue > 0;
}

} // namespace board_model

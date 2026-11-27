#pragma once

// Resource allocation of the plugins (pure logic, no hardware), docs/clu-plugins.md 4.3.
// Two layers:
//   - check_pin_alloc(): may one GPIO be used in one channel mode, from the board table, the board
//     functions and their current modes (the ESP32 plugin channels use it directly);
//   - check_resources(): every claim of every plugin (pins with their use, UART units, I2C controllers,
//     I2C addresses, RMT pairs) against the board spec, the board function modes and each other.  The
//     first broken rule is the error; the warnings (boot pin as an input, pin without a pull-up) are
//     collected for every claim.  find_pin_conflicts() lists the pins claimed twice (the boot report:
//     both claimants lose the pin).
// Texts of the errors are Polish (the web page shows them under the field); the warnings are codes, the page
// (web/js/board.js) has their texts.
//
// Callable from any task (no I/O, no shared state).

#include "board_config.h"
#include "board_types.h"

#include <cstddef>
#include <cstdint>

namespace board_model
{

enum class PinAllocError : uint8_t
{
  Ok = 0,
  HasRole,       // the pin has a hardware role and belongs to no board function
  NotInTable,    // GPIO number outside the board table
  CapsMismatch,  // mode outside the pin's capabilities
  Strapping,     // boot pin as an output: never allowed
  FunctionBusy,  // pin of a board function that is not in mode "gpio"
};

// Mode a plugin channel wants for its pin.
enum class ChannelMode : uint8_t
{
  DigitalIn = 0,
  DigitalOut,
  AnalogIn,
  Disabled,
  OneWire,   // 1-Wire bus of the 1-Wire plugin (open drain, docs/clu-plugins.md 13)
};

// True when `mode` (an index into fn.modes) is the mode named "gpio".  False for an index outside
// the function's modes.
bool function_mode_is_gpio(const BoardFunction &fn, uint8_t mode);

// Checks whether pin `gpio` may be used in channel mode `mode`.
// `fns` / `fn_count` is the board's function table and `fn_modes[i]` the current mode index of
// function i (BoardConfig::mode).  A pin listed by a board function is free only while that
// function is in mode "gpio" and then has the function's `gpio_caps`; any other pin with a role is
// never free; a pin without a role has its own `caps`.  A boot pin is never an output nor a 1-Wire bus
// (the bus drives the line low).
PinAllocError check_pin_alloc(uint8_t gpio, ChannelMode mode, const BoardPin *pins, uint8_t pin_count,
                              const BoardFunction *fns, uint8_t fn_count, const uint8_t *fn_modes);

// Returns the table entry of `gpio`, or nullptr when the table has none.
const BoardPin *find_pin(uint8_t gpio, const BoardPin *pins, uint8_t count);

// ---------------------------------------------------------------------------
// Claims of the plugins
// ---------------------------------------------------------------------------

// What a plugin does with a pin.
enum class PinUse : uint8_t
{
  Din = 0,
  Dout,
  Ain,
  OneWire,
  UartTx,
  UartRx,
  UartDe,
  I2cSda,
  I2cScl,
  ExpanderInt,
};

// Kind of a claimed resource.
enum class ClaimKind : uint8_t
{
  Pin = 0,       // a = GPIO, use
  Uart,          // a = UART unit, or kUartBoard (the board's RS485 transceiver)
  I2cController, // a = controller number
  I2cAddr,       // a = bus (kI2cBusBoard or the index of an own bus), b = 7-bit address, chip
  RmtPair,       // a = RMT TX/RX channel pair
};

// Uart claim of the board's own RS485 transceiver (its pins have a role, no GPIO is claimed).
constexpr uint8_t kUartBoard = kDefaultBusBoardUart;
// I2cAddr claim on the board's I2C bus.
constexpr uint8_t kI2cBusBoard = 0xFE;
// UART unit the board's RS485 transceiver is wired to (Waveshare ESP32-S3-Touch-LCD-4.3 and ESP32-S3-RS485-CAN:
// UART1 of the two plugin UARTs, HARDWARE.md ch. 2.3 and ch. 5).  The board UART holds this unit whenever the board has
// the transceiver.
constexpr uint8_t kBoardUartUnit = 1;

// I2C expander chip of an I2cAddr claim (its address range is checked).
enum class I2cChip : uint8_t
{
  Any = 0,
  Pcf8574,
  Pcf8574A,
  Pcf8575,
};

// Address range and channel count of one PCF857x expander chip (NXP/TI data sheets: A2..A0 select the low three
// address bits).  The board page lists the same facts (web/js/board.js I2C_CHIPS).
struct PcfChipInfo
{
  I2cChip chip;
  uint8_t first; // lowest 7-bit address
  uint8_t last;  // highest 7-bit address
  uint8_t channels;
};

// The expander chips the PCF857x plugin drives.
constexpr PcfChipInfo kPcfChips[] = {
    {I2cChip::Pcf8574, 0x20, 0x27, 8},
    {I2cChip::Pcf8574A, 0x38, 0x3F, 8},
    {I2cChip::Pcf8575, 0x20, 0x27, 16},
};

// Entry of kPcfChips for `chip`; nullptr for I2cChip::Any.
constexpr const PcfChipInfo *pcf_chip_info(I2cChip chip)
{
  for (const PcfChipInfo &c : kPcfChips)
  {
    if (c.chip == chip)
    {
      return &c;
    }
  }
  return nullptr;
}

// True when `addr` lies in the address range of `chip` (kPcfChips; I2cChip::Any takes every address).
bool chip_addr_ok(I2cChip chip, uint8_t addr);

// One claimed resource.  `label` names the claim in an owner text ("ow1", "gpio6"); nullptr = the use.
// `bus` groups the pins of one bus inside a plugin (TX/RX, SDA/SCL must differ).  An inactive claim (a
// disabled bus) is checked against the board but owns nothing and is not counted for conflicts.
struct Claim
{
  ClaimKind kind = ClaimKind::Pin;
  uint8_t a = 0;
  uint8_t b = 0;
  PinUse use = PinUse::Din;
  I2cChip chip = I2cChip::Any;
  uint8_t bus = 0;
  bool active = true;
  const char *label = nullptr;
};

// Claims of one plugin instance ("rs485-1", "onewire", "esp32").  `esp32`: channels of the ESP32 plugin;
// they are validated by that plugin (check_pin_alloc) and only take part in ownership here; a bus pin an
// ESP32 channel owns answers Esp32Channel.
struct ResourceClaims
{
  const char *plugin = "";
  const Claim *claims = nullptr;
  uint8_t count = 0;
  bool esp32 = false;
};

// Bus kinds the counting rule talks about.
enum class BusCount : uint8_t
{
  Uart = 0,
  OneWire,
  I2c,
  Expander,
};

// Most buses of each kind this build accepts (min of the board's bus_max and the plugins in the build),
// and the analog value channels the variant allows.
struct ResourceLimits
{
  uint8_t uart = 0;
  uint8_t onewire = 0;
  uint8_t i2c = 0;
  uint8_t expanders = 0;
};

enum class AllocError : uint8_t
{
  Ok = 0,
  NotInTable,     // rule 1
  HasRole,        // rule 2
  FunctionBusy,   // rule 2
  CapsMismatch,   // rule 3
  Strapping,      // rule 4
  NoPull,         // rule 5
  PinTaken,       // rule 6
  SamePinInBus,   // rule 6: TX = RX or SDA = SCL
  TooManyBuses,   // rule 7 (`count` says which kind, `limit` the most)
  UartTaken,      // rule 8 (UART0 = console)
  UartUnknown,    // rule 8: a unit the board does not have
  I2cAddrBoard,   // rule 9: address of a board chip
  I2cAddrTaken,   // rule 9
  I2cAddrRange,   // rule 9: outside the chip's address range
  TooManyAnalog,  // rule 11
  Esp32Channel,   // the pin is an ESP32 channel (the existing owner keeps it: 409)
};

enum class AllocWarning : uint8_t
{
  StrappingInput = 0, // "strapping_input"
  NoPull,             // "no_pull"
};

// A warning about one claim.
struct WarningEntry
{
  uint8_t gpio = 0;
  AllocWarning code = AllocWarning::StrappingInput;
  uint8_t plugin = 0;
  uint8_t claim = 0;
};

// Most warnings one check reports (the rest are left out).
constexpr uint8_t kMaxAllocWarnings = 8;

// Claim index of a result not about one claim.
constexpr uint8_t kNoClaim = 0xFF;

struct AllocResult
{
  AllocError error = AllocError::Ok;
  uint8_t plugin = kNoClaim;       // claims group of the error
  uint8_t claim = kNoClaim;        // claim of the error within the group
  uint8_t other_plugin = kNoClaim; // PinTaken / UartTaken / I2cAddrTaken / Esp32Channel: the owner
  uint8_t other_claim = kNoClaim;
  BusCount count = BusCount::Uart; // TooManyBuses: which kind
  uint8_t limit = 0;               // TooManyBuses / TooManyAnalog: the most allowed
  WarningEntry warnings[kMaxAllocWarnings] = {};
  uint8_t warning_count = 0;
};

// Checks every claim of `all` (n groups, the existing owners first) against `spec`, the board function modes
// `cfg` and each other, in rule order 1-11.  The first error stops the check; the warnings are collected for
// every claim in any case.
AllocResult check_resources(const BoardSpec &spec, const BoardConfig &cfg, const ResourceClaims *all, size_t n,
                            const ResourceLimits &limits);

// Number of analog inputs the variant can read (pins without a role with the ADC capability).
uint8_t analog_pin_limit(const BoardSpec &spec);

// Writes the Polish message of `r` into `out` (at most `cap` bytes with the NUL): the rule texts of
// docs/clu-plugins.md 4.3 with the GPIO, the owner, the address or the limit.  "" for Ok.
void alloc_error_text(const AllocResult &r, const BoardSpec &spec, const ResourceClaims *all, size_t n, char *out,
                      size_t cap);

// API code of a warning ("strapping_input", "no_pull").
const char *alloc_warning_code(AllocWarning w);

// Writes the owner text of claim `claim` of group `plugin` ("rs485-1:rx", "onewire:ow1") into `out`.
void claim_owner_text(const ResourceClaims *all, size_t n, uint8_t plugin, uint8_t claim, char *out, size_t cap);

// API name of a pin use ("din", "dout", "ain", "onewire", "tx", "rx", "de", "sda", "scl", "int").
const char *pin_use_name(PinUse use);

// A claim of a group.
struct ClaimRef
{
  uint8_t plugin = kNoClaim;
  uint8_t claim = kNoClaim;
};

// Most claimants of one pin a conflict lists.
constexpr uint8_t kMaxConflictOwners = 4;

// A pin claimed (actively) by more than one claim.  At boot every claimant loses the pin.
struct PinConflict
{
  uint8_t gpio = 0;
  uint8_t count = 0;
  ClaimRef owners[kMaxConflictOwners] = {};
};

// Writes the pins claimed more than once into `out` (at most `cap`, in order of the first claim); returns how
// many were written.
size_t find_pin_conflicts(const ResourceClaims *all, size_t n, PinConflict *out, size_t cap);

// First active claim of pin `gpio`; false when no plugin claims it.
bool find_pin_owner(const ResourceClaims *all, size_t n, uint8_t gpio, ClaimRef &out);

// Collects the warnings of every claim (also inactive ones) into `r` (at most kMaxAllocWarnings).
void collect_warnings(const BoardSpec &spec, const ResourceClaims *all, size_t n, AllocResult &r);

// True when the board has its own RS485 transceiver (pins with the RS485 roles): it holds kBoardUartUnit.
bool board_has_uart(const BoardSpec &spec);

// Writes the UART units 1..bus_max.uart that neither the board UART nor any Uart claim (active or not) holds into
// `out` (at most `cap`); returns how many.
size_t free_uart_units(const BoardSpec &spec, const ResourceClaims *all, size_t n, uint8_t *out, size_t cap);

// Buses in use for "board.limits" of /api/status: own RS485 buses plus the board UART, 1-Wire buses, own I2C buses
// (every configured bus counts, enabled or not).
struct BusUsageCount
{
  uint8_t uart = 0;
  uint8_t onewire = 0;
  uint8_t i2c = 0;
};
BusUsageCount count_bus_usage(const BoardSpec &spec, const ResourceClaims *all, size_t n);

// Capabilities of `gpio` with the board function modes of `cfg`: a board function pin in mode "gpio" has the
// function's gpio_caps, every other pin its table caps; kCapNone outside the table (GET /api/board/pins, Z-511).
PinCap effective_pin_caps(const BoardSpec &spec, const BoardConfig &cfg, uint8_t gpio);

// Warning of pin `gpio` used as `use`, if any: true and `out` set.
bool pin_warning(const BoardSpec &spec, uint8_t gpio, PinUse use, AllocWarning &out);

} // namespace board_model

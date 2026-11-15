#pragma once

// Plugin buses of the board (docs/clu-plugins.md 4.3, formats in docs/api.md): the 1-Wire buses, the RS485 buses
// (`/plugins/rs485-<n>.json`), the own I2C buses (`/plugins/i2c.json`) and the I2C expanders (`/plugins/pcf<n>.json`,
// with the channels of the PCF857x plugin, pcf_model.h).  Pure logic: the factory configuration from the board spec,
// parsing and writing of the files and of the "buses" lists of GET / PUT /api/board/buses, and the claims every bus
// makes for check_resources() (resource_alloc.h) with the field path of an error.  The 1-Wire file itself is parsed by
// lib/plugins/onewire_model (onewire_config.h).
//
// Callable from any task (no I/O, no shared state).  BusesConfig is about 0.9 KB with the default storage: callers keep
// it in PSRAM.

#include "board_types.h"
#include "esp32_config.h"
#include "pcf_model.h"
#include "resource_alloc.h"

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

namespace board_model
{

// Storage of each list: at least the bus_max (and the operator expanders) of the board the build is for.  A board with
// less RAM passes its own counts as build flags of its board.ini (BOARD_MODEL_*_CAP, rule G8; the firmware checks them
// against the board spec at compile time); a list the board never uses keeps one entry (an array needs one), and the
// board limits refuse it.  Defaults: the largest S3 board.
#ifndef BOARD_MODEL_ONEWIRE_BUS_CAP
#define BOARD_MODEL_ONEWIRE_BUS_CAP 4
#endif
#ifndef BOARD_MODEL_RS485_BUS_CAP
#define BOARD_MODEL_RS485_BUS_CAP 2
#endif
#ifndef BOARD_MODEL_I2C_BUS_CAP
#define BOARD_MODEL_I2C_BUS_CAP 2
#endif
#ifndef BOARD_MODEL_EXPANDER_CAP
#define BOARD_MODEL_EXPANDER_CAP 8
#endif
constexpr uint8_t kMaxOneWireBuses = BOARD_MODEL_ONEWIRE_BUS_CAP;
constexpr uint8_t kMaxRs485Buses = BOARD_MODEL_RS485_BUS_CAP;
constexpr uint8_t kMaxI2cBuses = BOARD_MODEL_I2C_BUS_CAP;
constexpr uint8_t kMaxExpanders = BOARD_MODEL_EXPANDER_CAP;
static_assert(kMaxOneWireBuses >= 1 && kMaxOneWireBuses <= 4 && kMaxRs485Buses >= 1 && kMaxRs485Buses <= 2 &&
                  kMaxI2cBuses >= 1 && kMaxI2cBuses <= 2 && kMaxExpanders >= 1 && kMaxExpanders <= 8,
              "BOARD_MODEL_*_CAP out of range");

// Longest bus id ("rs485-1", "i2c1", "pcf8") and name.
constexpr uint8_t kBusIdMax = 11;
constexpr uint8_t kBusNameMax = 32;
// An expander instance name holds an operator expander name as well as a board device title (Z-761).
static_assert(plugins::kPcfNameMax >= kBusNameMax, "expander name shorter than the expander name limit");

// "No pin" (DE of an RS485 bus without one, the interrupt of an expander without one, the pins of the board UART).
constexpr uint8_t kNoGpio = 0xFF;

// Schema of the bus files.
constexpr uint16_t kBusFileSchema = 1;

// Parity and stop bits of a serial bus (enum values of the GATE serial object: 0/1/2).
enum class Parity : uint8_t
{
  None = 0,
  Odd = 1,
  Even = 2,
};

enum class StopBits : uint8_t
{
  One = 0,
  OneHalf = 1,
  Two = 2,
};

struct OneWireBus
{
  char id[kBusIdMax + 1] = {};
  bool enabled = false;
  uint8_t gpio = kNoGpio;
};

struct Rs485Bus
{
  char id[kBusIdMax + 1] = {}; // "rs485-<n>", n = position + 1
  char name[kBusNameMax + 1] = {};
  bool enabled = false;
  uint8_t uart = 1;           // UART unit, or kUartBoard
  uint8_t tx = kNoGpio;       // kNoGpio with the board UART
  uint8_t rx = kNoGpio;
  uint8_t de = kNoGpio;
  uint32_t baud = 9600;
  Parity parity = Parity::None;
  StopBits stop = StopBits::One;
};

struct I2cBus
{
  char id[kBusIdMax + 1] = {};
  bool enabled = false;
  uint8_t sda = kNoGpio;
  uint8_t scl = kNoGpio;
  uint32_t hz = 100000;
};

struct Expander
{
  char id[kBusIdMax + 1] = {};  // "pcf<n>", n = position + 1
  char name[kBusNameMax + 1] = {};
  I2cChip chip = I2cChip::Pcf8574;
  char bus[kBusIdMax + 1] = {}; // "board" or the id of an own I2C bus
  uint8_t addr = 0x20;
  uint8_t int_gpio = kNoGpio;
  // Channels of the PCF857x plugin (file only: the "expanders" lists of the API leave them out; a PUT of the lists
  // keeps the channels of each position, PUT /api/plugins/config?id=pcf<n> changes only them).
  plugins::PcfChannels channels;
};

struct BusesConfig
{
  uint8_t onewire_count = 0;
  OneWireBus onewire[kMaxOneWireBuses] = {};
  uint8_t rs485_count = 0;
  Rs485Bus rs485[kMaxRs485Buses] = {};
  uint8_t i2c_count = 0;
  I2cBus i2c[kMaxI2cBuses] = {};
  uint8_t expander_count = 0;
  Expander expanders[kMaxExpanders] = {};
};

enum class BusError : uint8_t
{
  Ok = 0,
  NotObject,     // the root or a list entry is not an object
  FileFields,    // type / schema / board missing or wrong
  OtherBoard,    // a file made for another board
  NotArray,      // a list is not an array
  TooMany,       // more entries than the storage holds
  Id,            // id missing, too long or repeated
  Enabled,       // "enabled" is not a bool
  Gpio,          // a pin is not 0..254 (or null where allowed)
  Uart,          // "uart" is not a number or "board"
  Baud,          // rule 10
  Parity,        // rule 10
  Stop,          // rule 10
  Name,          // name not 1..32 characters
  Hz,            // I2C clock outside 1000..1000000
  Chip,          // unknown expander chip
  Bus,           // expander bus not "board" nor an own I2C bus
  Addr,          // address outside 0x08..0x77
  Channels,      // expander file: a broken "channels" part (pcf_model.h)
};

// Result with the field path of the error ("rs485[0].baud", "expanders[1].bus").
struct BusResult
{
  BusError error = BusError::Ok;
  char field[32] = {};
};

// Factory configuration of the board: every default bus of the spec (docs/clu-plugins.md 3.1).
void buses_defaults(const BoardSpec &spec, BusesConfig &out);

// GATE identity (Z-551, operator 2026-10-16): the first RS485 bus (rs485-1), the port of the GATE objects, is always
// enabled.  True when entry 0 exists and is enabled.
bool rs485_first_enabled(const BusesConfig &cfg);
// Polish error of a save that would leave it off in the GATE identity (PUT /api/board/buses, settings restore).
inline constexpr char kGateRs485RequiredText[] = "W trybie bramki Modbus magistrala RS485 musi być włączona";

// Enables the first RS485 bus of `cfg`: when it is missing or off it becomes entry 0 of `defaults` (the board's
// pins and settings), enabled; an enabled one is kept.  A board without a default RS485 bus (pins chosen by the
// operator): a disabled entry 0 is enabled with its own pins, a missing one cannot be made.  True when `cfg` changed.
bool force_first_rs485(const BusesConfig &defaults, BusesConfig &cfg);

// Field by field.
bool buses_equal(const BusesConfig &a, const BusesConfig &b);

// Entry `i` of the RS485 / expander lists of `a` and `b` is the same (both absent counts as the same).
bool rs485_entry_equal(const BusesConfig &a, const BusesConfig &b, uint8_t i);
bool expander_entry_equal(const BusesConfig &a, const BusesConfig &b, uint8_t i);

// The own I2C lists are the same.
bool i2c_list_equal(const BusesConfig &a, const BusesConfig &b);

// Polish text of an error for the web page.
const char *bus_error_text(BusError error);

// Parses one RS485 file into `out` with id `id` ("rs485-1").
BusResult parse_rs485_file(JsonVariantConst root, const char *board_id, const char *id, Rs485Bus &out);
// Entry at list position `index` for a bus file that exists but is invalid or unreadable (Z-863 A4-06): defaults,
// disabled, id "rs485-<index + 1>", so the buses after it keep their position and id.
void rs485_placeholder(uint8_t index, Rs485Bus &out);
// Writes the RS485 file text; the length, 0 when it does not fit in `cap`.
std::size_t write_rs485_file(const Rs485Bus &bus, const char *board_id, JsonDocument &scratch, char *out,
                             std::size_t cap);

// Parses `/plugins/i2c.json` into the I2C list of `out` (the other lists unchanged).
BusResult parse_i2c_file(JsonVariantConst root, const char *board_id, BusesConfig &out);
// Writes `/plugins/i2c.json` from the I2C list of `cfg`.
std::size_t write_i2c_file(const BusesConfig &cfg, const char *board_id, JsonDocument &scratch, char *out,
                           std::size_t cap);

// Parses one expander file into `out` with id `id` ("pcf1").  The bus is checked against `i2c` (the own buses); the
// "channels" part (optional: every channel off) against the chip.
BusResult parse_expander_file(JsonVariantConst root, const char *board_id, const char *id, const BusesConfig &i2c,
                              Expander &out);
// Writes one expander file (bus fields, and "channels" when a channel is not off or is inverted).
std::size_t write_expander_file(const Expander &e, const char *board_id, JsonDocument &scratch, char *out,
                                std::size_t cap);

// Writes the lists "onewire", "rs485", "i2c", "expanders" into `buses` (GET /api/board/pins).
void buses_to_json(JsonObject buses, const BusesConfig &cfg);

// Applies the body of PUT /api/board/buses onto `out` (a copy of the saved configuration): every list present
// replaces the saved one; an expander keeps the channels of the saved entry at its position (cut to its chip).  On
// error `out` is unspecified.
BusResult parse_buses_body(JsonVariantConst root, BusesConfig &out);

// ---------------------------------------------------------------------------
// Claims
// ---------------------------------------------------------------------------

// Which list a claims group stands for.
enum class ClaimList : uint8_t
{
  Esp32 = 0,
  OneWire,
  Rs485,
  I2c,
  Expander,
};

constexpr uint8_t kMaxClaims = 64;
constexpr uint8_t kMaxClaimGroups = 1 + kMaxOneWireBuses + kMaxRs485Buses + kMaxI2cBuses + kMaxExpanders;

// Claims of all plugins with their storage (about 1.4 KB: PSRAM).  `groups[i]` belongs to list `list[i]`,
// entry `index[i]`.
struct ClaimSet
{
  Claim claims[kMaxClaims] = {};
  uint8_t claim_count = 0;
  ResourceClaims groups[kMaxClaimGroups] = {};
  ClaimList list[kMaxClaimGroups] = {};
  uint8_t index[kMaxClaimGroups] = {};
  uint8_t group_count = 0;
};

// Adds the channels of the ESP32 plugin that are not "off" (one group "esp32", claims labelled with the
// channel id).  False when the storage is full.
bool claims_add_esp32(const plugins::Esp32Config &esp, ClaimSet &set);

// Adds every bus of `cfg`: a group per bus ("onewire", "rs485-<n>", "i2c", "pcf<n>") with its pins, UART unit,
// I2C controller, address and RMT pair; a disabled bus's claims are inactive.  False when the storage is full.
bool claims_add_buses(const BusesConfig &cfg, ClaimSet &set);

// Field path of the error of `r` ("onewire[0].gpio", "rs485[0].tx", "expanders[0].addr"); "" when the error is
// about an ESP32 channel.
void claim_field(const ClaimSet &set, const AllocResult &r, char *out, std::size_t cap);

// Errors per claims group (Z-863 A4-03): check_resources() round by round; the failing group gets its error in
// `group_error` and leaves the check (its count is set to 0), so the next error shows.  Groups without an error get
// AllocError::Ok.  Bounded by the group count.  Callers decide what a failing group means (an expander in conflict,
// an own I2C bus not started).
void claim_conflicts(const BoardSpec &spec, const BoardConfig &cfg, ClaimSet &set, const ResourceLimits &limits,
                     AllocError (&group_error)[kMaxClaimGroups]);

// Board function change check (PUT /api/board/pins, Z-874 A4-03): the first active claim (an enabled plugin) of `set`
// that the function modes `next` would put on a pin of a function outside its "gpio" mode (AllocError::FunctionBusy),
// found round by round like claim_conflicts() so an unrelated earlier error does not hide it; Ok when the change keeps
// every claim.  The groups of other errors are emptied in `set` (the caller's work copy); the returned group stays
// intact for alloc_error_text() and claim_field().
AllocResult function_change_conflict(const BoardSpec &spec, const BoardConfig &next, ClaimSet &set,
                                     const ResourceLimits &limits);

// Polish refusal text of a function_change_conflict() result `r` over `set`: "GPIO<n> używa „<plugin>” –
// wyłącz albo przenieś tę magistralę, zanim zmienisz funkcję płytki".
void function_change_text(const AllocResult &r, const ClaimSet &set, char *out, size_t cap);

// Effective limits of this build: min(bus_max, plugins in the build); `expanders` as given.
ResourceLimits build_limits(const BoardSpec &spec, uint8_t uart_plugins, uint8_t onewire_plugins,
                            uint8_t i2c_plugins, uint8_t expander_plugins);

} // namespace board_model

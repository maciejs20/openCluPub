#pragma once

// File of the 1-Wire plugin `/plugins/onewire.json` (docs/clu-plugins.md 13, format in docs/api.md):
// the common plugin fields and the bus list (schema 2: "buses":[{"id","enabled","gpio"}], at most the board's
// bus_max.onewire entries; schema 1 had the switch and the pin at the top level and is read as bus "ow1").  The
// plugin runs every enabled bus.  A pin must have the 1-Wire capability in the board table (check_pin_alloc, mode
// OneWire), carries one bus only and is exclusive: an ESP32 channel on it that is not "off" is a conflict
// (pin_conflict).
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

#include "board_types.h"
#include "bus_config.h"
#include "esp32_config.h"
#include "instance_file.h"
#include "resource_alloc.h"

namespace onewire_model
{

// Schema version the file is written with, and the old one still read (and taken by the flat PUT body).
constexpr uint16_t kSchema = 2;
constexpr uint16_t kSchemaV1 = 1;

// Id of the bus of a schema 1 file.
inline constexpr char kDefaultBusId[] = "ow1";

// Longest bus id.
constexpr std::size_t kBusIdMax = 11;

// Default name of the plugin.
inline constexpr char kDefaultName[] = "1-Wire";

// "No pin chosen".
constexpr uint8_t kNoPin = 0xFF;

// Most buses the file holds (the largest bus_max.onewire of the boards; the board's own limit is BoardView::bus_max).
constexpr uint8_t kBusMax = board_model::kMaxOneWireBuses;

// One bus: id ("ow1"), switch, pin (kNoPin = none, only while disabled).  Same shape as the bus list of the board.
using BusConfig = board_model::OneWireBus;

struct Config
{
  char name[plugins::kInstanceNameMax + 1] = {};
  uint8_t bus_count = 0;       // entries of `buses`; a bus off without a pin is not listed
  BusConfig buses[kBusMax] = {};
};

enum class ConfigError : uint8_t
{
  Ok = 0,
  NotObject,       // the root is not a JSON object
  File,            // a common field (type, name, schema, board): see ConfigResult::file
  WrongType,       // "type" is not "onewire"
  EnabledInvalid,  // "enabled" missing or not a JSON bool
  GpioInvalid,     // "gpio" not an integer 0..254, or missing while enabled
  PinNotAllowed,   // the pin may not be a 1-Wire bus (see ConfigResult::pin)
  TooManyBuses,    // schema 2 with more buses than the board allows, or "buses" not an array of objects
  BusId,           // a bus id missing, longer than kBusIdMax or repeated
  PinRepeated,     // two buses on one pin
};

struct ConfigResult
{
  ConfigError error = ConfigError::Ok;
  uint8_t bus = 0; // index of the bus entry the error is about (bus fields and pin errors)
  plugins::InstanceFileError file = plugins::InstanceFileError::Ok;
  board_model::PinAllocError pin = board_model::PinAllocError::Ok;
};

// Board data the pin check needs (the tables of src/bsp/board.h and the active function modes).
struct BoardView
{
  const char *board_id = "";
  const board_model::BoardPin *pins = nullptr;
  uint8_t pin_count = 0;
  const board_model::BoardFunction *fns = nullptr;
  uint8_t fn_count = 0;
  const uint8_t *fn_modes = nullptr;
  uint8_t bus_max = 1; // bus_max.onewire of the board (capped at kBusMax)
};

// Default name, no bus.
void config_defaults(Config &out);

// Factory configuration of the board: every 1-Wire bus of `spec.default_buses` (id, switch, pin), at most kBusMax;
// without one the same as config_defaults().
void config_from_spec(const board_model::BoardSpec &spec, Config &out);

// Parses and validates a file or a PUT body (with the common fields), schema 1 or 2.  A pin is checked even while the
// plugin is off (the page shows the choice).  On error `out` is unspecified.
ConfigResult parse_config(JsonVariantConst root, const BoardView &board, Config &out);

// Writes the file text (schema 2) into `out` (at most `cap` bytes with the NUL) using `scratch`.  The length, 0 when
// it does not fit.
std::size_t write_config(const Config &cfg, const char *board_id, JsonDocument &scratch, char *out, std::size_t cap);
// Fills `scratch` with the file document write_config() serialises (the settings backup writes it straight into its
// reply, Z-743); false when the document ran out of memory.
bool fill_config(const Config &cfg, const char *board_id, JsonDocument &scratch);

// The buses of `cfg` as the 1-Wire list of `out` (a bus off without a pin is left out); the other lists unchanged.
void config_to_buses(const Config &cfg, board_model::BusesConfig &out);

// The 1-Wire list of `buses` into `cfg` (ids, switches, pins; the name is kept; a bus off without a pin is left out).
void config_from_buses(const board_model::BusesConfig &buses, Config &cfg);

// Field by field.
bool config_equal(const Config &a, const Config &b);

// Field by field (id, switch, pin).
bool bus_equal(const BusConfig &a, const BusConfig &b);

// Pin bus `b` takes: `gpio` while enabled, kNoPin otherwise.
uint8_t active_pin(const BusConfig &b);


// Flat (schema 1) edit of the first bus: `next` holds the parsed body (no bus or bus "ow1"); afterwards it is
// `saved` with its first bus replaced by that bus (keeping the saved id), or removed when the body has none.  The
// name of `next` is kept.
void merge_first_bus(const Config &saved, Config &next);

// Index of the first bus whose pin an earlier bus has too, -1 when none.
int repeated_pin(const Config &cfg);

// Index of the bus with id `id` in `cfg`, -1 when none.
int find_bus(const Config &cfg, const char *id);

// True when an ESP32 channel on `gpio` is not "off" (both plugins would use the pin).  kNoPin: false.
bool pin_conflict(const plugins::Esp32Config &esp, uint8_t gpio);

// Index of the LAST channel of `esp` that sits on a pin a 1-Wire bus owns (`pin_in_use`) and is not "off" (the web
// answer names that channel); -1 when none.
int last_bus_pin_conflict(const plugins::Esp32Config &esp, bool (*pin_in_use)(uint8_t gpio));

// Index of the first enabled bus of `cfg` whose pin is an ESP32 channel that is not "off"; -1 when none.
int conflict_bus(const plugins::Esp32Config &esp, const Config &cfg);

// Polish text of an error for the web page (the API answer).
const char *config_error_text(ConfigError error);

} // namespace onewire_model

#pragma once

// Channel file of the Modbus plugin, /plugins/modbus.json (docs/clu-plugins.md 16): the common plugin file fields
// (type "modbus", name, schema, board; lib/plugins/plugins_model instance_file) and the register channels the
// operator adds.  An openClu plugin format, not a Grenton object (the CLU ModbusRTU object is a later stage).
//
// A channel reads or writes one register value of one device on one RS485 bus ("rs485-<n>", the bus files of
// docs/api.md): register type, protocol address (0-based), value format of the OM ModbusRTU features (data type,
// width, endianness, bit field, decimal divisor; lib/proto/modbus_rtu modbus_codec.h), read / rewrite period and a
// pause flag.  A module port binds it with `target` "modbus/<id>" in devices.json; the direction comes from the bound
// port (modbus_runtime.h).  The id is the binding key: a channel saved without one gets one made from its name like
// an MQTT channel (mqtt_model::make_unique_id); a rename never changes it.
//
// Every field is written by write_config(); on read the optional ones take their default (name "", data
// "unsigned", width 16, endian "le_be" = OM default 1, bit_width 0, bit_pos 0, divisor "1", period_ms 1000, paused
// false).  The bus is checked against the bus list only on a save from the web page (check_buses): a file whose
// bus was switched off later still loads, the channel then reports bus_off.
//
// The channel bound kChannelCap is the largest board limit (32) unless the build of a board with less RAM passes its
// own board limit as MODBUS_MODEL_CHANNEL_CAP (board.ini of that board, rule G8; the firmware checks it against the
// board limit), so a configuration copy holds only that many channels (Z-515).
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

#include "bus_config.h"
#include "instance_file.h"
#include "modbus_codec.h"

namespace modbus_model
{

// Plugin id, type and the first part of a binding target ("modbus/<channel>").
inline constexpr char kPluginId[] = "modbus";
// Schema version of /plugins/modbus.json.
constexpr uint16_t kSchema = 1;
// Default plugin name shown in the web page.
inline constexpr char kDefaultName[] = "Modbus";

// Structure bounds.
constexpr std::size_t kIdMax = 16;      // channel id: one part of a binding target (target_parse.h)
constexpr std::size_t kNameMax = 32;    // display name of a channel, in bytes
#ifndef MODBUS_MODEL_CHANNEL_CAP
#define MODBUS_MODEL_CHANNEL_CAP 32
#endif
constexpr std::size_t kChannelCap = MODBUS_MODEL_CHANNEL_CAP; // most channels of the board (limit modbus_channels)
static_assert(kChannelCap > 0 && kChannelCap <= 32, "MODBUS_MODEL_CHANNEL_CAP out of range");
constexpr std::size_t kBusIdMax = board_model::kBusIdMax;

// Ranges of the channel fields.
constexpr uint8_t kDevMin = 1;
constexpr uint8_t kDevMax = 247;
constexpr uint32_t kPeriodMinMs = 100;     // a period other than 0 is at least this
constexpr uint32_t kPeriodMaxMs = 3600000; // and at most one hour
constexpr uint32_t kPeriodDefaultMs = 1000;

// One channel.
struct Channel
{
  char id[kIdMax + 1] = {};
  char name[kNameMax + 1] = {};  // display name; empty = the page shows the id
  char bus[kBusIdMax + 1] = {};  // "rs485-<n>"
  uint8_t dev = kDevMin;         // unit address 1-247
  modbus_rtu::RegisterType reg_type = modbus_rtu::RegisterType::HoldingRegisters;
  uint16_t reg = 0;              // protocol address, 0-based
  modbus_rtu::ValueFormat format; // data, width, endian, bit field, divisor (parsed from `divisor`)
  char divisor[modbus_rtu::kDivisorTextMax + 1] = "1";
  uint32_t period_ms = kPeriodDefaultMs; // input: read period; output: 0 = on change only, else also rewritten
  bool paused = false;
};

// Whole file.  About 4 KB: kept in PSRAM by the firmware, never on a task stack.
struct Config
{
  char name[plugins::kInstanceNameMax + 1] = {};
  Channel ch[kChannelCap] = {};
  uint8_t count = 0;
};

// Operating limit passed by the firmware (board limit modbus_channels, at most kChannelCap).
struct Limits
{
  std::size_t max_channels = 0;
};

enum class ConfigError : uint8_t
{
  Ok = 0,
  NotObject,        // the root is not a JSON object
  File,             // a common field (type, name, schema, board): see ConfigResult::file
  WrongType,        // "type" is not "modbus"
  ChannelsNotArray, // "channels" missing or not an array
  TooMany,          // more channels than Limits::max_channels
  ChannelNotObject, // an element of "channels" is not an object
  IdInvalid,        // id not text, empty, too long or with a character outside [a-z0-9-]
  IdDuplicate,      // two channels with one id
  NameInvalid,      // display name not text, longer than kNameMax or with a control character
  BusInvalid,       // bus missing or not "rs485-<n>" text
  BusUnknown,       // check_buses: no such bus in the bus list
  BusOff,           // check_buses: the bus is switched off
  DevInvalid,       // dev not an integer 1-247
  RegTypeInvalid,   // reg_type not "coil", "discrete", "holding" or "input"
  RegInvalid,       // reg not an integer 0-65535, or the value's registers run past 65535
  DataInvalid,      // data not "unsigned", "signed" or "float"
  WidthInvalid,     // width not 16, 32, 48 or 64
  EndianInvalid,    // endian not "be_be", "be_le", "le_be" or "le_le"
  BitWidthInvalid,  // bit_width not an integer 0-64
  BitPosInvalid,    // bit_pos not an integer 0-63
  DivisorInvalid,   // divisor not a decimal text other than zero (modbus_rtu::parse_divisor)
  FormatInvalid,    // a combination the codec refuses (float 16/48 or with a bit field, field past the width)
  PeriodInvalid,    // period_ms not 0 or kPeriodMinMs..kPeriodMaxMs
  PausedInvalid,    // paused not a JSON bool
};

struct ConfigResult
{
  ConfigError error = ConfigError::Ok;
  plugins::InstanceFileError file = plugins::InstanceFileError::Ok; // with ConfigError::File
  uint8_t channel = 0xFF; // index of the channel with the error; 0xFF for a file-level error
};

// Upper bound of the file text write_config() produces for `limits` and a board id of `board_len` characters,
// without the NUL: every channel with every field at its longest, the display name made only of characters JSON
// escapes to two ('"', '\\').  No "\u00XX" escape occurs: the name refuses control characters (read_name, as
// mqtt_text display_name_valid) and the other texts are ids, bus names and numbers.
constexpr std::size_t config_text_max(const Limits &limits, std::size_t board_len)
{
  // {"id":"","name":"","bus":"","dev":247,"reg_type":"discrete","reg":65535,"data":"unsigned","width":64,
  // "endian":"be_be","bit_width":64,"bit_pos":63,"divisor":"","period_ms":3600000,"paused":false} and a comma.
  const std::size_t channel_fixed = 9 + 10 + 9 + 10 + 22 + 12 + 18 + 11 + 17 + 15 + 13 + 13 + 20 + 15 + 1;
  const std::size_t channel = channel_fixed + kIdMax + 2 * kNameMax + kBusIdMax + modbus_rtu::kDivisorTextMax;
  // {"type":"modbus","name":"","schema":65535,"board":"","channels":[]}
  const std::size_t head = 67 + 2 * plugins::kInstanceNameMax + board_len;
  return head + limits.max_channels * channel;
}

// Fills `out` with an empty configuration (default name, no channels).
void config_defaults(Config &out);

// Parses and validates the whole file (not the bus list: check_buses).  `board_id` is the board of this firmware.
// On error the content of `out` is unspecified: the caller parses into a work copy.
ConfigResult parse_config(JsonVariantConst root, const char *board_id, const Limits &limits, Config &out);

// Checks every channel's bus against the saved RS485 bus list (`count` entries): BusUnknown when no entry has its
// id, BusOff when that entry is switched off.  Called on a save from the web page.
ConfigResult check_buses(const Config &cfg, const board_model::Rs485Bus *buses, uint8_t count);

// Restore decision of the settings backup (web/plugin_backup.cpp): parse_config() of the backup part `root`, then
// check_buses() against the RS485 list in effect after the restore (`buses`, `count` entries: the backup's own list
// or the saved one).  The same rules as a save from the web page.
ConfigResult restore_check(JsonVariantConst root, const char *board_id, const Limits &limits,
                           const board_model::Rs485Bus *buses, uint8_t count, Config &out);

// Writes the file text of `cfg` into `out` (at most `cap` bytes with the NUL), using `scratch` as the JSON document.
// Returns the length, 0 when it does not fit.
std::size_t write_config(const Config &cfg, const char *board_id, JsonDocument &scratch, char *out, std::size_t cap);
// Fills `scratch` with the file document write_config() serialises (the settings backup writes it straight into its
// reply, Z-743); false when the document ran out of memory.
bool fill_config(const Config &cfg, const char *board_id, JsonDocument &scratch);

// Writes the channels of `cfg` as a JSON array (the "channels" of the file and of the API).
void write_channels(const Config &cfg, JsonArray out);

// True when both configurations are the same (name and every channel field).
bool config_equal(const Config &a, const Config &b);

// True when the fields that change the transactions of a channel are equal (all but the name and the pause).
bool work_equal(const Channel &a, const Channel &b);

// Index of the channel `id`, or -1.
int find_channel(const Config &cfg, const char *id);

// Writes into `out` (kIdMax + 1 bytes) an id for a channel named `name` that no channel of `cfg` has (the MQTT rule,
// mqtt_model::make_unique_id).
void make_channel_id(const char *name, const Config &cfg, char *out);

// API texts: register type ("coil", "discrete", "holding", "input"), data type ("unsigned", "signed", "float"),
// endianness ("be_be", "le_be", "be_le", "le_le").
const char *reg_type_name(modbus_rtu::RegisterType t);
const char *data_name(modbus_rtu::DataType t);
const char *endian_name(modbus_rtu::Endianness e);

// Polish text of an error for the web page (the API answer); the channel number is added by the caller.
const char *config_error_text(ConfigError error);

// Polish text of the result `r`: for TooMany „za dużo kanałów Modbus: najwyżej {n} na tej płytce” with
// `max_channels`, formatted into `buf` (`cap` bytes); config_error_text() otherwise.  The pointer is valid while `buf`
// is.
const char *config_result_text(const ConfigResult &r, std::size_t max_channels, char *buf, std::size_t cap);

} // namespace modbus_model

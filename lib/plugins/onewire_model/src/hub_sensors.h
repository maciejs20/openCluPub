#pragma once

// The "Czujniki 1-Wire" table of a hub module on the "Moduły" page (docs/clu-plugins.md 13.6): which
// thermometers can be bound to a ONE_WIRE sensor object, under which identity, and from which source.
//   - candidates: the thermometers of the bus table and the MQTT input channels of type "temperature";
//     the same ROM from the bus and from an MQTT channel is one candidate with two sources,
//   - the ROM an MQTT channel names in its topic or field path,
//   - the check of a thermometer id typed by hand (ROM with its CRC, or the SN),
//   - the name of the generated ONE_WIRE device in devices.json.
// The sensor identity is the thermometer id (ROM and the SN the CLU derives from it, F-82); the panel
// keeps no name of its own (the object's name comes from Object Manager).
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <cstddef>
#include <cstdint>

#include "onewire_proto.h"

namespace onewire_model
{

// "No source of this kind" in Candidate::bus / Candidate::mqtt.
constexpr uint8_t kNoSource = 0xFF;

// Prefix of the generated device name ("1W 28b4c73bb222074a", "1W 12345").
inline constexpr char kSensorNamePrefix[] = "1W ";
// Longest generated name: the prefix and the 16 ROM digits (an SN has at most 10 digits).
constexpr std::size_t kSensorNameLen = sizeof kSensorNamePrefix - 1 + kRomTextLen;

// True when `rom` is a valid code (rom_valid) of a supported thermometer family (0x28, 0x10, 0x22).
bool thermometer_rom(const Rom &rom);

// Thermometer ROM named by an MQTT channel: the last level of `topic` ("/kc868/temps/28b4c73bb222074a"),
// else the last name of the JSON field path `field` ("temps.28b4c73bb222074a"); it must be 16 hex digits
// (either case) with a valid CRC and a thermometer family.  Either text may be nullptr or empty.
bool rom_in_channel(const char *topic, const char *field, Rom &out);

// Result of a thermometer id typed by hand (parse_sensor_id).
enum class IdResult : uint8_t
{
  Rom = 0,  // a ROM: `rom` set, `sn` = its low 32 bits (clu_sensor_sn)
  Sn,       // a serial number: `sn` set
  Empty,    // nothing typed
  Format,   // neither 16 hex digits nor a decimal number
  Crc,      // 16 hex digits with a wrong CRC (or all zero)
  Family,   // a valid ROM of a device that is not a supported thermometer
  SnZero,   // the number 0
  SnRange,  // a number above 4294967295
  SnPanel,  // the SN of the panel's own CLU
};

struct SensorId
{
  bool has_rom = false;
  Rom rom;
  uint32_t sn = 0;
};

// Parses `text` (spaces at either end ignored): 16 hex digits = a ROM (CRC and family checked), digits
// only = an SN (1..4294967295, not `panel_sn`).  Whether the SN is taken by another device is checked
// by the caller against the list it edits (the web page) and again when the list is saved.
IdResult parse_sensor_id(const char *text, uint32_t panel_sn, SensorId &out);

// True for IdResult::Rom and IdResult::Sn.
bool id_ok(IdResult r);

// API text of a result ("rom", "sn", "empty", "format", "crc", "family", "sn_zero", "sn_range", "sn_panel").
const char *id_result_name(IdResult r);

// Polish text of a refused id for the web page (nullptr for Rom / Sn).
const char *id_result_text(IdResult r);

// Name of the ONE_WIRE device in devices.json: "1W <rom>" with a ROM, else "1W <sn>".  `out` holds
// kSensorNameLen + 1 bytes.
void sensor_name(const Rom *rom, uint32_t sn, char *out, std::size_t cap);

// One MQTT input channel of type "temperature" offered as a source.
struct MqttSource
{
  bool has_rom = false; // rom_in_channel found a thermometer ROM
  Rom rom;
};

// One row of the table.
struct Candidate
{
  bool has_rom = false;
  Rom rom;
  uint32_t sn = 0;           // clu_sensor_sn(rom) with a ROM; 0 = the SN is typed when binding
  uint8_t bus = kNoSource;   // index in the bus list
  uint8_t mqtt = kNoSource;  // index in the MQTT list
  bool duplicate = false;    // an MQTT channel naming the ROM of an earlier candidate that already has an
                             // MQTT source (two channels for one thermometer)
};

// Builds the candidates into `out` (at most `cap`): first one per thermometer ROM of `bus` (`bus_n`
// entries; other families and invalid codes left out, a repeated ROM taken once), in bus order; then
// every MQTT channel in its order: joined as the MQTT source of the candidate with its ROM when that
// candidate has none yet, otherwise a candidate of its own (marked `duplicate` when its ROM is already
// listed).  Returns the number written.
std::size_t build_candidates(const Rom *bus, std::size_t bus_n, const MqttSource *mqtt, std::size_t mqtt_n,
                             Candidate *out, std::size_t cap);

} // namespace onewire_model

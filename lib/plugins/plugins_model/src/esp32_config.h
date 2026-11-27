#pragma once

// Configuration of the built-in ESP32 plugin, file `/plugins/esp32.json` (docs/clu-plugins.md 4.1-4.3,
// 4.6, 4.7).  The channels are the pins of the board table a plugin may use: pins without a role with
// capabilities, and the pins of board functions (free only in mode "gpio").  The channel options are
// described once by kEsp32ChannelFields (FieldSpec); the same description validates the file and
// builds the web form.
//
// File format:
//   {"type":"esp32","name":"ESP32","schema":1,"board":"<board id>","debounce_default_ms":0,
//    "channels":{"gpio6":{"mode":"din","pullup":true,"invert":false,"debounce_ms":0}, ...}}
// Mode "ain" is a threshold input ({"mode":"ain","low":1000,"high":3000,"value":false}) or, with "value": true, a
// voltage source of an ANALOG_DIN AnalogIN ({"mode":"ain","value":true,"scale_mv":5000}, adc_value.h); the options
// of the other variant are hidden (FieldSpec chain mode -> value -> low/high, scale_mv).
// A channel missing from the file has the defaults (mode "off").  Without a file every channel is off.
// "debounce_default_ms" marks a file written with the debounce default 0 (since 0.2.22); a file without it was
// written when the default was 20 ms and is migrated once (esp32_migrate_debounce, operator 2026-10-14, N-7).
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

#include "board_types.h"
#include "channel_binding.h"
#include "field_spec.h"
#include "instance_file.h"
#include "resource_alloc.h"

namespace plugins
{

// Plugin id, type and file of the built-in plugin.
inline constexpr char kEsp32PluginId[] = "esp32";
inline constexpr char kEsp32Path[] = "/plugins/esp32.json";

// Pin channels of the board (limit esp32_channels of the board spec): the first free pins of the board table, in table
// order; a board passes its own count as ESP32_MODEL_CHANNEL_CAP in its board.ini (rule G8; the firmware checks it
// against the spec at compile time), default 8.  At most 16: the deep-sleep hold masks of the plugin are 16 bits.
#ifndef ESP32_MODEL_CHANNEL_CAP
#define ESP32_MODEL_CHANNEL_CAP 8
#endif
constexpr std::size_t kEsp32MaxChannels = ESP32_MODEL_CHANNEL_CAP;
static_assert(kEsp32MaxChannels >= 1 && kEsp32MaxChannels <= 16, "ESP32_MODEL_CHANNEL_CAP out of range");

// Longest channel id ("gpio48").
constexpr std::size_t kEsp32ChannelIdMax = 7;

// Channel mode: index of the "mode" enum.
enum class Esp32Mode : uint8_t
{
  Off = 0,
  Din,  // digital input
  Dout, // digital output
  Ain,  // analog input: raw ADC 0-4095 with a threshold towards a module input, or ("value") a voltage
        // towards an ANALOG_DIN AnalogIN
};

// Index of each channel field in kEsp32ChannelFields and Esp32Channel::v.
enum Esp32Field : uint8_t
{
  kEspFieldMode = 0,
  kEspFieldInvert,
  kEspFieldPullup,
  kEspFieldDebounce,
  kEspFieldLow,
  kEspFieldHigh,
  kEspFieldValue, // mode ain: voltage source (true) instead of the threshold (false)
  kEspFieldScale, // value channel: terminal voltage in mV at 3300 mV on the pin; 0 = direct pin
  kEspFieldCount,
};

// Description of the channel options (order = Esp32Field).
extern const FieldSpec kEsp32ChannelFields[kEspFieldCount];

// Highest raw ADC value of the analog input (12-bit).
constexpr int32_t kEsp32AdcMax = 4095;

// Highest "scale_mv" of a value channel (30 V at the terminal; every port is narrower, the range check says so).
constexpr int32_t kEsp32ScaleMaxMv = 30000;

// One pin channel and its options.
struct Esp32Channel
{
  uint8_t gpio = 0;
  char id[kEsp32ChannelIdMax + 1] = {}; // "gpio6"
  int32_t v[kEspFieldCount] = {};
};

// The whole configuration.
struct Esp32Config
{
  char name[kInstanceNameMax + 1] = {};
  uint8_t count = 0;
  Esp32Channel ch[kEsp32MaxChannels] = {};
};

// Mode of a channel.
Esp32Mode esp32_mode(const Esp32Channel &ch);

// Index of the first channel of `cfg` in mode Ain on a board without analog inputs (`has_adc` false); -1 when none
// or when the board has them.
int first_analog_channel(const Esp32Config &cfg, bool has_adc);

// Channel kind of a mode (Off is reported as DigitalIn; the caller checks the mode first).  `value` is the option
// "value" of an Ain channel: AnalogValue instead of ValueIn.
ChannelKind esp32_channel_kind(Esp32Mode mode, bool value = false);

// True when channel `ch` is an analog input in the voltage variant ("mode":"ain","value":true).
bool esp32_value_channel(const Esp32Channel &ch);

// Pin channel mode of a plugin mode, for check_pin_alloc().
board_model::ChannelMode esp32_pin_mode(Esp32Mode mode);

// The channels of a board: every pin without a role with capabilities and every pin of a board
// function, in table order, at most kEsp32MaxChannels; each with the defaults of
// kEsp32ChannelFields, "scale_mv" from the pin's ain_full_scale_mv.  Name "ESP32".
void esp32_config_defaults(const board_model::BoardPin *pins, uint8_t pin_count, const board_model::BoardFunction *fns,
                           uint8_t fn_count, Esp32Config &out);

// Index of channel `id` in `cfg`, or -1.
int esp32_find_channel(const Esp32Config &cfg, const char *id);

// Whether port `port` of module type `type` is an input (the caller asks the module catalogue).
using FixedPortIsInput = bool (*)(const char *type, const char *port);

// Factory inputs of a fixed module set (Z-717, board spec field ModuleSet::factory_inputs): when the field is set,
// every channel of `cfg` that a binding "esp32/<channel>" of an input port of `set` names goes into mode "din"
// (the other options keep their defaults); bindings of other plugins, output ports and channels `cfg` does not
// have change nothing.  A channel whose pin in `pins` has kCapActiveLow (an optocoupler input that reads low when its
// contact is closed, Z-794) also starts with "invert" true, so the port reads 1 when closed.  Without the field, or
// with `is_input` nullptr, `cfg` stays as it is.  Returns the number of channels set.
uint8_t esp32_enable_fixed_inputs(Esp32Config &cfg, const board_model::ModuleSet &set, FixedPortIsInput is_input,
                                  const board_model::BoardPin *pins = nullptr, uint8_t pin_count = 0);

// Locked board bindings (board_model::FixedBinding::locked, operator 2026-10-23, Z-794): the wanted mode and invert of
// the ESP32 channel `channel` that a locked binding of `set` names ("esp32/<channel id>"): mode din with the factory
// invert (true on a kCapActiveLow pin of `pins`) for an input port (`is_input`), else dout without invert.  false when
// no locked binding names the channel (or `is_input` is nullptr).
bool esp32_locked_channel(const board_model::ModuleSet &set, FixedPortIsInput is_input,
                          const board_model::BoardPin *pins, uint8_t pin_count, const Esp32Channel &channel,
                          Esp32Mode &mode, bool &invert);

// Gives every channel of `cfg` that a locked binding names its locked mode and invert (esp32_locked_channel()): the
// factory configuration, and a loaded file that was edited by hand is brought back to the board wiring.  Pull-up and
// debounce of such a channel return to their factory defaults (whole configuration locked, op. 2026-11-10); the other
// options keep their values.  Returns the number of channels changed.
uint8_t esp32_apply_locked(Esp32Config &cfg, const board_model::ModuleSet &set, FixedPortIsInput is_input,
                           const board_model::BoardPin *pins, uint8_t pin_count);

enum class Esp32ConfigError : uint8_t
{
  Ok = 0,
  NotObject,       // the document is not a JSON object
  File,            // common fields (`file` says which problem)
  NotEsp32,        // "type" is not "esp32"
  ChannelsNotObject, // "channels" is present but not an object
  UnknownChannel,  // a channel the board does not have
  ChannelNotObject, // a channel entry that is not an object
  Field,           // a channel option (`field_error`, `field`)
  Pin,             // the mode is not allowed on the pin (`pin`)
  Threshold,       // analog input (threshold variant): low threshold not below the high one
  Locked,          // a channel of a locked board binding with another mode, invert, pull-up or debounce (Z-794)
};

struct Esp32ConfigResult
{
  Esp32ConfigError error = Esp32ConfigError::Ok;
  InstanceFileError file = InstanceFileError::Ok;
  uint8_t channel = kNoField; // channel index of a channel error
  uint8_t field = kNoField;   // field index of a Field / Threshold error
  FieldValidError field_error = FieldValidError::Ok;
  board_model::PinAllocError pin = board_model::PinAllocError::Ok;
  // The file has no "debounce_default_ms": written with the old debounce default 20 ms (needs the migration).
  bool legacy_debounce = false;
};

// Configuration a read of esp32.json leaves: `cfg` as parsed when `r` is Ok; on any other result (invalid content,
// another board, unknown schema) the factory configuration of the board (channels of `pins`/`fns`, fixed inputs of
// `set`, locked channels in their wired mode), so the locked board I/O keeps working while the irregularity is
// reported by the caller.  Returns true when the factory configuration was put into `cfg`.
bool esp32_load_result(const Esp32ConfigResult &r, const board_model::BoardPin *pins, uint8_t pin_count,
                       const board_model::BoardFunction *fns, uint8_t fn_count, const board_model::ModuleSet &set,
                       FixedPortIsInput is_input, Esp32Config &cfg);

// Client writes (PUT, settings backup restore): Locked on the first channel of `cfg` whose mode, invert, pull-up or
// debounce differs from its locked values (field kEspFieldMode, kEspFieldInvert, kEspFieldPullup or kEspFieldDebounce);
// Ok otherwise.
Esp32ConfigResult esp32_check_locked(const Esp32Config &cfg, const board_model::ModuleSet &set,
                                     FixedPortIsInput is_input, const board_model::BoardPin *pins, uint8_t pin_count);

// Debounce default of the files before 0.2.22 (the value the one-time migration turns into 0).
constexpr int32_t kEsp32LegacyDebounceMs = 20;

// One-time migration of a legacy file (operator 2026-10-14, N-7): every channel with debounce_ms exactly 20 (the
// old default) gets 0, the new default (a pass-through: the module filter stands in for the module, S4); other
// values stay.  Returns the number of channels changed.
uint8_t esp32_migrate_debounce(Esp32Config &cfg);

// Parses a file or a PUT body onto the defaults of the board.  Checks the common fields (type esp32,
// name, schema, `board_id`), every channel and option through kEsp32ChannelFields, the mode against
// the pin with check_pin_alloc() and the threshold order.  `fn_modes` are the board function modes
// to check the pins with; nullptr = every function in mode "gpio" (used at load, where a channel of a
// function in another mode is not an error but an unavailable channel).  On error `out` holds the
// defaults.
Esp32ConfigResult esp32_config_parse(JsonVariantConst root, const char *board_id, const board_model::BoardPin *pins,
                                     uint8_t pin_count, const board_model::BoardFunction *fns, uint8_t fn_count,
                                     const uint8_t *fn_modes, Esp32Config &out);

// Fills `scratch` with the file document of `cfg` (what esp32_config_write() serialises; the settings backup writes it
// straight into its reply, Z-743).
void esp32_config_fill(const Esp32Config &cfg, const char *board_id, JsonDocument &scratch);

// Writes the file text of `cfg` into `out` (NUL-terminated) using `scratch` as the document.  Returns
// the length, 0 when it does not fit in `cap`.
std::size_t esp32_config_write(const Esp32Config &cfg, const char *board_id, JsonDocument &scratch, char *out,
                               std::size_t cap);

// Writes the "channels" object of `cfg` (visible options of every channel) into `out`.
void esp32_channels_to_json(const Esp32Config &cfg, JsonObject out);

// Polish message of a rejected configuration for the API (docs/api.md) and the path of the field it
// is about, written into `field` (e.g. "channels.gpio6.debounce_ms", "board"); `field` is "" when
// the error is about the whole document.  `cfg` is the configuration the result came with (for the
// channel ids).
const char *esp32_config_error_text(const Esp32ConfigResult &r, const Esp32Config &cfg, char *field,
                                    std::size_t field_cap);

// Modes of kEsp32ChannelFields the pin `gpio` allows with the board function modes `fn_modes`, as a
// bit mask (bit n = Esp32Mode n); "off" is always allowed.
uint8_t esp32_allowed_modes(uint8_t gpio, const board_model::BoardPin *pins, uint8_t pin_count,
                            const board_model::BoardFunction *fns, uint8_t fn_count, const uint8_t *fn_modes);

// True when both configurations have the same name and the same channels and options.
bool esp32_config_equal(const Esp32Config &a, const Esp32Config &b);

} // namespace plugins

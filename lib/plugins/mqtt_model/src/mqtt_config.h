#pragma once

// Channel file of the MQTT plugin, /plugins/mqtt.json (docs/clu-plugins.md 12.3): the common plugin
// file fields (type "mqtt", name, schema, board; lib/plugins/plugins_model instance_file) and the channels
// the operator adds in the web page.  The broker itself (URL, user, password, prefix, client id,
// keepalive, TLS) is in openClu's settings (lib/core/settings_model, group "MQTT").
//
// A channel is bound to a module port through the port's `target` "mqtt/<channel id>" in
// devices.json, like every plugin channel (docs/clu-plugins.md 4.4).  The id is the binding key: a
// channel saved without an id gets one generated from its display name (make_channel_id), and a later
// rename never changes it.  Input channel: a message on its
// topic gives the port a value (binary for a DIN port, a number for a value port).  Output channel:
// the value of the bound module output is published on change.
//
// The operating limits (channel count, topic and field length, name length) come from the
// caller (cfg:: in app_config.h) through Limits; the k*Cap constants are only the bounds of the
// structure and are never smaller than those limits.  The channel bound is the largest board limit (32) unless the
// build of a board with less RAM passes its own board limit as MQTT_MODEL_CHANNEL_CAP (board.ini of that board,
// rule G8; the firmware checks it against the board limit): a configuration copy then holds only that many channels
// (Z-515).
//
// Schema 1 since 0.1.250; the fields name, type, paused and the output field path (0.1.255) are
// optional and written only when they differ from their default, so an older file loads unchanged and
// a file without them is still read by an older firmware.
//
// Since 0.1.262 (D-41, operator decision 2026-10-13) a channel has no QoS, retain flag or "no data" time of
// its own: every channel uses kQos, an output never sets retain, and the "no data" time is one value of the
// MQTT settings (lib/core/settings_model mqtt_timeout_s).  The fields "qos", "retain" and "timeout_s" of an older
// file are ignored whatever their value, so the file loads, and a later save leaves them out.
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

#include "instance_file.h"
#include "mqtt_text.h"

namespace mqtt_model
{

// Plugin id, type and the first part of a binding target ("mqtt/<channel>").
inline constexpr char kPluginId[] = "mqtt";
// Schema version of /plugins/mqtt.json.
constexpr uint16_t kSchema = 1;
// Default plugin name shown in the web page.
inline constexpr char kDefaultName[] = "MQTT";
// QoS of every subscription and every publish of a channel (D-41): 0, the default of a channel before 0.1.262.
constexpr int kQos = 0;

// Structure bounds (see the header comment).
constexpr std::size_t kIdMax = 16;      // channel id: one part of a binding target (target_parse.h)
#ifndef MQTT_MODEL_CHANNEL_CAP
#define MQTT_MODEL_CHANNEL_CAP 32
#endif
constexpr std::size_t kChannelCap = MQTT_MODEL_CHANNEL_CAP;
static_assert(kChannelCap > 0 && kChannelCap <= 32, "MQTT_MODEL_CHANNEL_CAP out of range");
constexpr std::size_t kTopicCap = 128;
constexpr std::size_t kFieldCap = 64;
constexpr std::size_t kNameMax = 32;
constexpr std::size_t kChannelNameCap = 48; // display name of a channel, in bytes

// Direction of a channel.
enum class Dir : uint8_t
{
  In = 0, // broker -> module input
  Out,    // module output -> broker
};

// Value type of a channel: how its payload is read or written and which port it may be bound to
// (type_fits in mqtt_runtime.h).  Auto = whatever the bound port is (the behaviour before 0.1.255 and
// the type of a channel saved without one).
enum class ChanType : uint8_t
{
  Auto = 0,
  Binary,      // input: DIN; output: DOUT
  Temperature, // input: a temperature port (ONEW_SENSOR, PANELSENSTEMP)
  Light,       // input: PANELSENSLIGHT
  Analog,      // input: AnalogIN
  Number,      // output: AnalogOUT
};

// Operating limits passed by the firmware (cfg::kMqtt* in app_config.h).
struct Limits
{
  std::size_t max_channels = 0;  // at most kChannelCap
  std::size_t topic_max = 0;     // at most kTopicCap
  std::size_t field_max = 0;     // at most kFieldCap
  std::size_t name_max = 0;      // longest display name of a channel in bytes, at most kChannelNameCap
};

// One channel.
struct Channel
{
  char id[kIdMax + 1] = {};
  char name[kChannelNameCap + 1] = {}; // display name; empty = the page shows the id
  Dir dir = Dir::In;
  ChanType type = ChanType::Auto;
  char topic[kTopicCap + 1] = {}; // own topic; empty = default topic of the bound port (mqtt_text.h)
  char field[kFieldCap + 1] = {}; // JSON field path; empty = the whole payload is the value.  Input: the
                                  // value is read from it; output: the value is written under it
  bool paused = false;            // input: messages ignored; output: nothing published
};

// Whole file.  About 9 KB: kept in PSRAM by the firmware, never on a task stack.
struct Config
{
  char name[kNameMax + 1] = {};
  Channel ch[kChannelCap] = {};
  uint8_t count = 0;
};

enum class ConfigError : uint8_t
{
  Ok = 0,
  NotObject,        // the root is not a JSON object
  File,             // a common field (type, name, schema, board): see ConfigResult::file
  WrongType,        // "type" is not "mqtt"
  ChannelsNotArray, // "channels" missing or not an array
  TooMany,          // more channels than Limits::max_channels
  ChannelNotObject, // an element of "channels" is not an object
  IdInvalid,        // id missing, empty, too long or with a character outside [a-z0-9-]
  IdDuplicate,      // two channels with one id
  DirInvalid,       // "dir" is not "in" or "out"
  TopicInvalid,     // own topic not a valid exact topic (reason in ConfigResult::topic; Ok = not a string)
  FieldInvalid,     // field path not valid or longer than Limits::field_max
  NameInvalid,      // display name not text, longer than Limits::name_max or with a control character
  TypeInvalid,      // type unknown or not one of its direction
  PausedInvalid,    // paused not a JSON bool
};

struct ConfigResult
{
  ConfigError error = ConfigError::Ok;
  plugins::InstanceFileError file = plugins::InstanceFileError::Ok; // with ConfigError::File
  uint8_t channel = 0xFF; // index of the channel with the error; 0xFF for a file-level error
  TopicError topic = TopicError::Ok; // with ConfigError::TopicInvalid: why the topic was refused
};

// Upper bound of the file text write_config() produces for a configuration within `limits` and a board id
// of `board_len` characters, without the NUL: every channel at its maximum lengths with every optional
// field, the display name and the topic made only of characters JSON escapes to two ('"', '\\'), the field path
// and the id without escapes.  No character needs the 6-byte "\u00XX" form: names and topics refuse C0, DEL and C1
// controls (mqtt_text chars_check), field paths are [A-Za-z0-9_-.] and ids [a-z0-9-] (test_config_escape_sets).
constexpr std::size_t config_text_max(const Limits &limits, std::size_t board_len)
{
  // {"id":"","name":"","dir":"out","type":"temperature","topic":"","field":"","paused":true} and a comma.
  const std::size_t channel_fixed = 2 + 8 + 10 + 12 + 21 + 11 + 11 + 13 + 1;
  const std::size_t channel = channel_fixed + kIdMax + 2 * limits.name_max + 2 * limits.topic_max + limits.field_max;
  // {"type":"mqtt","name":"","schema":65535,"board":"","channels":[]}
  const std::size_t head = 65 + 2 * kNameMax + board_len;
  return head + limits.max_channels * channel;
}

// Fills `out` with an empty configuration (default name, no channels).
void config_defaults(Config &out);

// Parses and validates the whole file.  `board_id` is the board of this firmware.  On error the content of
// `out` is unspecified: the caller parses into a work copy.
ConfigResult parse_config(JsonVariantConst root, const char *board_id, const Limits &limits, Config &out);

// Writes the file text of `cfg` into `out` (at most `cap` bytes with the NUL), using `scratch` as the
// JSON document.  The optional fields at their default are left out (empty name, type auto, not paused,
// empty output field path), which keeps the file short and readable by an older firmware.  Returns the
// length, 0 when it does not fit.
std::size_t write_config(const Config &cfg, const char *board_id, JsonDocument &scratch, char *out, std::size_t cap);
// Fills `scratch` with the file document write_config() serialises (the settings backup writes it straight into its
// reply, Z-743); false when the document ran out of memory.
bool fill_config(const Config &cfg, const char *board_id, JsonDocument &scratch);

// Writes the channels of `cfg` as a JSON array (the "channels" of the file and of the API).
void write_channels(const Config &cfg, JsonArray out);

// True when both configurations are the same (name and every channel field).
bool config_equal(const Config &a, const Config &b);

// Writes into `out` (kIdMax + 1 bytes) an id for a new channel named `name` that no channel of `cfg`
// has: the name in lower case with the Polish letters as their base letters (ą -> a, ł -> l), every
// other character outside [a-z0-9] as one '-', no '-' at either end, at most kIdMax characters; "kanal"
// for a name that leaves nothing.  A taken id gets the first free suffix "-2", "-3", ... (the base
// shortened to fit).
void make_channel_id(const char *name, const Config &cfg, char *out);

// The same id rule for any channel list (the Modbus plugin uses it too): writes into `out` (kIdMax + 1 bytes) the
// slug of `name` ("kanal" when nothing is left) with the first suffix "-2", "-3", ... up to "-<max_suffix>" for which
// `taken(ctx, id)` is false.  make_channel_id() is this function over the MQTT channels.
using IdTaken = bool (*)(const void *ctx, const char *id);
void make_unique_id(const char *name, IdTaken taken, const void *ctx, unsigned max_suffix, char *out);

// What happened to one channel of a new configuration against the one in effect (config_diff).
enum class ChannelChange : uint8_t
{
  Added = 0, // no channel with this id before: starts from scratch
  Changed,   // same id, a field that changes its work (direction, type, topic, field path) differs: starts
             // from scratch
  Same,      // every field equal: keeps its state
  Meta,      // only the display name or the pause differs: keeps its state
};

struct ChannelPlan
{
  ChannelChange change = ChannelChange::Added;
  uint8_t from = 0;     // Same / Meta: index of the channel in the old configuration
  bool resumed = false; // Meta: it was paused and is not any more
  bool paused = false;  // Meta: it was not paused and is now
};

// Plan of a configuration change, by channel id (lib/plugins/mqtt_model config_diff).
struct ConfigDiff
{
  ChannelPlan plan[kChannelCap] = {}; // by index in the new configuration
  bool kept[kChannelCap] = {};        // by index in the old one: its state moves to the new configuration
  uint8_t kept_count = 0;
  uint8_t removed = 0;                // old channels without a kept state (gone or changed)
};

// Compares the new configuration `next` with the one in effect `cur` by channel id and fills `out`.
// Unchanged channels keep their state (Same, Meta); changed and new ones start from scratch; old ones
// that are gone or changed are not kept (their subscriptions are dropped by the caller).
void config_diff(const Config &cur, const Config &next, ConfigDiff &out);

// Index of the channel `id`, or -1.
int find_channel(const Config &cfg, const char *id);

// API text of a direction ("in", "out").
const char *dir_name(Dir dir);

// API text of a type ("auto", "binary", "temperature", "light", "analog", "number").
const char *type_name(ChanType type);

// True when `type` may be the type of a channel of direction `dir`: input auto, binary, temperature,
// light, analog; output auto, binary, number.
bool type_allowed(Dir dir, ChanType type);

// Polish text of an error for the web page (the API answer); the channel number is added by the
// caller.
const char *config_error_text(ConfigError error);

// Polish text of the result `r` for the web page: the topic reason (topic_error_text, naming `topic_max`)
// for a refused topic, config_error_text() otherwise.  `buf` (`cap` bytes) holds a formatted text; the
// returned pointer is valid while `buf` is.
const char *config_result_text(const ConfigResult &r, std::size_t topic_max, char *buf, std::size_t cap);

} // namespace mqtt_model

#pragma once

// Texts of the MQTT plugin (docs/clu-plugins.md 12): the broker URL, topics, the topic prefix, the
// client id and the JSON field path of an input channel, and the default topics built from them.
//
// Default topics of the channels (operator decision 2026-10-12, docs/clu-plugins.md 10):
//   state of a module output   <prefix>/<module SN>/<port>/state   (published by an output channel)
//   command to a module input  <prefix>/<module SN>/<port>/set     (subscribed by an input channel)
//   availability               <prefix>/status  ("online" / "offline", the last will)
// The mirror and the temperatures use the same prefix with their own levels (mirror.h).
// The default prefix is "/cluBridge/<openClu host name>" (op. 2026-11-05; before 0.10.0 the vendor name was the first
// label).
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <cstddef>
#include <cstdint>

namespace mqtt_model
{

// Payloads of the availability topic.
inline constexpr char kOnline[] = "online";
inline constexpr char kOffline[] = "offline";

// Result of the check of a channel's own topic (topic_check).
enum class TopicError : uint8_t
{
  Ok = 0,
  Empty,    // no character
  TooLong,  // more than the maximum number of bytes
  Wildcard, // '+' or '#'
  Control,  // U+0000, a C0 control (< 0x20), 0x7F or a C1 control (U+0080..U+009F)
  BadUtf8,  // malformed UTF-8: overlong, surrogate, truncated sequence or above U+10FFFF
};

// Checks `topic` as one exact topic a channel publishes to or subscribes to, by MQTT 3.1.1 (1.5.3,
// 4.7): 1..`max_len` bytes of well-formed UTF-8 without wildcards and control characters.  Leading,
// trailing and repeated '/' (empty levels), a lone "/" and spaces are allowed.  The first problem
// found is returned (length before the characters).
TopicError topic_check(const char *topic, std::size_t max_len);

// True when topic_check() returns TopicError::Ok.
bool topic_valid(const char *topic, std::size_t max_len);

// True when `name` is a display name of a channel: 0..`max_len` bytes of well-formed UTF-8 without control
// characters (as a topic, but '+' and '#' are allowed and it may be empty).
bool display_name_valid(const char *name, std::size_t max_len);

// Writes the Polish text of `error` for the operator into `out` (`cap` bytes with the NUL); TooLong names
// `max_len`.  Returns `out`.
const char *topic_error_text(TopicError error, std::size_t max_len, char *out, std::size_t cap);

// True when `prefix` is a valid topic prefix of the settings (stricter than a channel topic, since
// openClu appends levels to it): 1..`max_len` characters, printable ASCII without space, no wildcard
// ('+', '#'), not ending with '/', no empty level inside ("a//b", "//a").  A leading '/' is allowed (an empty
// first level, kc868-v3 "/kc868"; operator 2026-10-19); "/" alone is refused.
bool prefix_valid(const char *prefix, std::size_t max_len);

// Collapses one trailing '/' of a prefix typed by the operator ("/kc868/" -> "/kc868"), so prefix_valid() then
// judges the rest; "/" alone and "a//" stay as they are (refused).  Returns true when `prefix` changed.
bool prefix_normalize(char *prefix);

// True when `id` is a client id openClu accepts: empty (the host name is used) or 1..`max_len`
// characters of letters, digits, '-' and '_'.
bool client_id_valid(const char *id, std::size_t max_len);

// True when `path` is a JSON field path of an input channel: empty (the payload is the value) or
// 1..`max_len` characters of names separated by '.', each name of letters, digits, '-' and '_'
// ("temperature", "sensor.temp").
bool field_path_valid(const char *path, std::size_t max_len);

// True when the topic trees of prefixes `a` and `b` overlap (docs/gate-alarm/alarm.md 6.4): they are equal, or one
// is a topic-level prefix of the other ("a/b" and "a/b/c"; "a/b" and "a/bc" do not overlap).  An empty prefix (not
// configured) overlaps nothing.
bool prefixes_overlap(const char *a, const char *b);

// Topic filters the MQTT alarm gateway subscribes under the hub publish prefix <P> (docs/gate-alarm/alarm.md 6.3).
enum class GateFilter : uint8_t
{
  System = 0, // "<P>/system/tx"
  Devices,    // "<P>/devices/+/tx"
  Alarms,     // "<P>/alarms/#"
  Scenes,     // "<P>/scenes/#" (only with scenes on)
};

// Number of filters in effect: System, Devices and Alarms, plus Scenes when `scenes` is on (the order of GateFilter).
std::size_t gate_filter_count(bool scenes);

// Writes filter `f` under `prefix` to `out`; false (and `out` empty) when `prefix` is empty or it does not fit `cap`.
bool gate_filter(char *out, std::size_t cap, const char *prefix, GateFilter f);

// True when the gateway must subscribe anew: the subscribed prefix `cur` (with scenes `cur_scenes`) differs from the
// configured `next` (with `next_scenes`); null texts count as empty.
bool gate_subscription_changed(const char *cur, bool cur_scenes, const char *next, bool next_scenes);

// Writes the prefix in effect to `out`: `prefix` when not empty, otherwise "/cluBridge/<host>".
// Returns false (and `out` empty) when it does not fit in `cap` or is not a valid prefix (prefix_valid).
bool effective_prefix(char *out, std::size_t cap, const char *prefix, const char *host);

// Writes "<prefix>/<sn>/<port>/state" (output) or "<prefix>/<sn>/<port>/set" (input).  Returns false
// (and `out` empty) when it does not fit in `cap`.
bool port_topic(char *out, std::size_t cap, const char *prefix, uint32_t sn, const char *port, bool output);

// Writes "<prefix>/status".  Returns false (and `out` empty) when it does not fit in `cap`.
bool status_topic(char *out, std::size_t cap, const char *prefix);

// True when `len` bytes of `data` look like a PEM CA file: ASCII text (printable, CR, LF, tab) that
// starts with "-----BEGIN CERTIFICATE-----" and contains "-----END CERTIFICATE-----" after it.  The
// certificate itself is checked by mbedTLS when the client connects.
bool ca_pem_valid(const char *data, std::size_t len);

} // namespace mqtt_model

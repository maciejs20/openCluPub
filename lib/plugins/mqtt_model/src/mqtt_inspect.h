#pragma once

// Helpers of the MQTT plugin for sending without delay and for choosing a channel's topic and JSON field
// (docs/clu-plugins.md 12.5, 12.9), kept free of the client library so they run in a native test:
//   - the send budget of one cluio loop (SendBudget): how many messages the plugin may publish at once and for
//     how long, so a burst leaves within a few loops and a slow socket cannot hold the task,
//   - the copy of a received message kept for the web page (copy_message: cut to a UTF-8 boundary, bytes that
//     are not UTF-8 replaced),
//   - the JSON field paths of a message (json_key_paths) and the text of a missing field (field_missing_text),
//   - the topic filter of a listen session (listen_filter_check, topic_matches) and its store of topics with
//     their last payload (ListenStore), with the decisions of the session (subscribe, expiry).
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

#include "mqtt_config.h"

namespace mqtt_model
{

// --- Send budget of one loop ---

// Messages and time one loop may still spend on publishing.  The plugin publishes QoS 0 messages itself
// (esp_mqtt_client_publish writes them to the socket at once instead of queueing them in the client outbox); the
// budget bounds that work per loop.
struct SendBudget
{
  uint16_t left = 0;     // messages still allowed
  uint32_t start_ms = 0; // start of the loop's publishing
  uint32_t max_ms = 0;   // time allowed from start_ms
};

// Budget of a loop starting at `now_ms`: at most `messages` messages within `max_ms`.
SendBudget send_budget(uint32_t now_ms, uint16_t messages, uint32_t max_ms);

// True when one more message may be sent at `now_ms`: messages left and less than max_ms since the start.
bool send_allowed(const SendBudget &b, uint32_t now_ms);

// One message was handed to the client (sent or refused: both used the socket).
void send_used(SendBudget &b);

// Loops a burst of `messages` takes when each loop sends `per_loop` of them (the first loop sends the first
// ones); 0 when `per_loop` is 0.  The firmware checks its loop period and budget against the delivery goal with it
// at compile time.
constexpr uint32_t burst_loops(uint32_t messages, uint32_t per_loop)
{
  return per_loop == 0 ? 0 : (messages + per_loop - 1) / per_loop;
}

// --- Last message of a channel ---

// Result of copy_message.
struct MessageCopy
{
  uint16_t len = 0;       // bytes copied (without the NUL)
  bool truncated = false; // the message was longer than the buffer
};

// Copies `len` bytes of `data` into `out` (`cap` bytes with the NUL, cap >= 1), NUL-terminated.  A message that
// does not fit is cut at the last whole UTF-8 character; a byte that is not part of valid UTF-8 and a NUL byte
// become '?', so the text is valid UTF-8 for the JSON answer.
MessageCopy copy_message(const char *data, std::size_t len, char *out, std::size_t cap);

// --- JSON field paths ---

// Most paths json_key_paths lists (the alternatives shown on the page).
constexpr std::size_t kKeyPathsMax = 16;

// Field paths of a message: each a dot path to a value (number, bool, text) the channel's field can name.
struct KeyPaths
{
  uint8_t count = 0;
  bool more = false; // more paths than kKeyPathsMax, or a path longer than the field limit was left out
  char path[kKeyPathsMax][kFieldCap + 1] = {};
};

// Lists the field paths of a JSON object message (`len` bytes of `data`) in document order: every value that is
// not an object or an array, reached through object names only (arrays are skipped: a field path has no index;
// so are names that are empty or contain '.', which a path cannot name).  A path longer than `field_max`
// characters is left out (more = true).  `alloc` is the JSON allocator (nullptr = default heap).  Returns false
// (and `out` empty) when the message is not a JSON object.
bool json_key_paths(const char *data, std::size_t len, std::size_t field_max, ArduinoJson::Allocator *alloc,
                    KeyPaths &out);

// Text of a message without the channel's field `field` (Polish, shown on the page):
// "W ostatniej wiadomości nie ma pola „temp” – dostępne: temperature, humidity" or, without any path,
// "W ostatniej wiadomości nie ma pola „temp” – wiadomość nie ma pól z wartością".  A list that does not fit
// `cap` (or paths.more) ends with ", …" after the last whole name.  Returns the length (0 when `cap` cannot hold
// even the text without the list; `out` is then empty).
std::size_t field_missing_text(const char *field, const KeyPaths &paths, char *out, std::size_t cap);

// --- Listen session: topic filter ---

enum class FilterError : uint8_t
{
  Ok = 0,
  Empty,       // no filter
  TooLong,     // longer than the topic limit
  BadWildcard, // '+' or '#' not a whole level, or '#' not the last level
  NoRoot,      // the first level is a wildcard or empty: the session stays inside one subtree
};

// Checks a listen filter of at most `max_len` bytes: MQTT wildcards '+' (one level) and '#' (the rest, last
// level only), each a whole level; the first level is a name.
FilterError listen_filter_check(const char *filter, std::size_t max_len);

// API text of a filter error ("ok", "empty", "too_long", "bad_wildcard", "no_root").
const char *filter_error_name(FilterError e);

// True when `topic` matches the MQTT filter `filter` ('+' one level, '#' the rest, including the parent level:
// "a/#" matches "a").
bool topic_matches(const char *filter, const char *topic);

// --- Listen session: store ---

// One topic seen by the session.  `payload` points into the caller's pool (payload_cap + 1 bytes each).
struct ListenEntry
{
  char topic[kTopicCap + 1] = {};
  char *payload = nullptr;
  uint16_t len = 0;
  bool truncated = false;
  uint32_t at_ms = 0;    // time of the last message
  uint32_t count = 0;    // messages on this topic
};

// Topics of the session with their last payload, in the order they were first seen.
struct ListenStore
{
  ListenEntry *entries = nullptr; // `cap` entries, payload pointers set by listen_store_init
  uint8_t cap = 0;
  uint8_t count = 0;
  uint16_t payload_cap = 0;       // bytes kept of each payload (without the NUL)
  uint32_t dropped = 0;           // messages on new topics after the store was full
};

// Prepares `s` over `entries` (`cap` of them) and `pool` (cap * (payload_cap + 1) bytes): empty, each entry's
// payload pointing to its part of the pool.
void listen_store_init(ListenStore &s, ListenEntry *entries, uint8_t cap, char *pool, uint16_t payload_cap);

// What listen_put did.
enum class ListenPut : uint8_t
{
  Updated = 0, // a known topic: its payload replaced
  Added,       // a new topic
  Full,        // a new topic, but the store is full: counted in `dropped`
  TooLong,     // the topic does not fit an entry: counted in `dropped`
};

// Records a message on `topic` (`len` bytes of `data`, copied with copy_message) at `now_ms`.
ListenPut listen_put(ListenStore &s, const char *topic, const char *data, std::size_t len, uint32_t now_ms);

// --- Listen session: decisions ---

// True when `duration_s` is an allowed session length (`min_s`..`max_s`, both included).
bool listen_duration_ok(uint32_t duration_s, uint32_t min_s, uint32_t max_s);

// True when the session needs a subscription of its own: no input channel is subscribed to exactly the same
// filter (`subscribed`, `n` topics, "" = none).  Otherwise the channel's subscription brings the messages, and the
// session must not unsubscribe it when it ends.
bool listen_needs_subscription(const char *filter, const char *const *subscribed, std::size_t n);

// True when channel `self` dropping its subscription to `topic` must unsubscribe it at the broker: false for an
// empty topic, when another channel (`subscribed[k]`, `k != self`, `n` topics) is subscribed to the same topic,
// or when the listen session's own subscription (`listen_filter`, nullptr = none) is that topic.
bool unsubscribe_needed(const char *topic, const char *const *subscribed, std::size_t n, std::size_t self,
                        const char *listen_filter);

// True when one loop pass may make another subscribe or unsubscribe call after `sent` calls in that pass
// (`per_step` calls per pass); the channels left over wait for the next pass in their list order.
bool subscribe_call_allowed(uint8_t sent, uint8_t per_step);

// Seconds left of a session started at `start_ms` for `duration_ms` at `now_ms` (rounded up; 0 when over).
uint32_t listen_remaining_s(uint32_t start_ms, uint32_t duration_ms, uint32_t now_ms);

} // namespace mqtt_model

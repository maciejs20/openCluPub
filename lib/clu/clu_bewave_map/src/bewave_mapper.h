// GATE ALARM mapper (docs/gate-alarm/alarm.md 2, 4, 5): ties the object table, the hub connection state, the value
// reads seen by the Satel objects and the command queue. The firmware only moves bytes: it feeds received messages
// and session events, reads values, State and LastError, and publishes what next_publish returns. Not thread-safe;
// one owning task (the GATE ALARM MQTT task).
#pragma once

#include "bewave_command.h"
#include "bewave_link.h"
#include "bewave_queue.h"
#include "bewave_store.h"
#include "bewave_table.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace bewave_map
{

// Times and sizes; the firmware takes them from cfg and the board spec.
struct MapperConfig
{
  std::uint32_t live_timeout_ms = 0; // State 1 → 0 without a live system message
  std::uint32_t quiet_ms = 0;        // snapshot complete after this quiet time
  std::uint32_t unconfirmed_ms = 0;  // command unconfirmed after this time
  std::uint16_t queue_depth = 0;     // command queue depth
  std::uint8_t per_target_per_s = 0; // commands per target per second
  std::size_t topic_cap = 0;         // command topic bytes with the NUL the transport takes (0 = kPublishTopicMax)
  Limits limits;
};

// Settings the mapper uses (alarm.md 7.2).
struct MapperSettings
{
  std::string pub_prefix; // <P>
  std::string sub_prefix; // <S>
  Switches switches;
  std::string local_code; // gate_alarm_code; empty = none
};

// Message counters (oversize is set by the caller that drops such messages before parsing).
struct MessageCounters
{
  std::uint32_t messages = 0;
  std::uint32_t unknown = 0; // topic outside the known kinds, invalid device id or payload not a JSON object
  std::uint32_t oversize = 0;
};

// Command topic buffer: prefix 64 + "/alarms/" 8 + a full name up to 180 bytes + "/rx" 3 + NUL (alarm.md 6.2
// topic sizes); a longer topic is refused as "target without source".
inline constexpr std::size_t kPublishTopicMax = 256;

// Answer of the transport to one post (I2).
enum class PostResult : std::uint8_t
{
  Accepted, // queued for the broker
  Retry,    // not now (outbox full, broker not connected): the command goes back to the head of the queue
  Refused,  // never (topic or payload too long for the transport): refused as a target without source
};

// One command ready to publish (QoS 1, no retain).
struct Publish
{
  char topic[kPublishTopicMax] = {};
  const char *payload = nullptr;
};

class Mapper
{
public:
  Mapper(const MapperConfig &cfg, MapperSettings settings);

  // Loads the persisted mapping (bewave_store v1) and its stored hub; Damaged leaves an empty table and no hub.
  LoadResult load(std::string_view text);

  // Applies changed settings (switches, code, prefixes); the scenes switch goes to the table.
  void set_settings(MapperSettings settings);
  const MapperSettings &settings() const { return settings_; }

  // Feeds one received message; returns true when the persisted mapping changed.
  bool on_message(std::string_view topic, std::string_view payload, bool retained, std::uint32_t now_ms);

  // Broker session events (alarm.md 5.1, 5.3).
  void session_up() { link_.session_up(); }
  void session_down() { link_.session_down(); }
  void session_error() { link_.session_error(); }

  // User confirmation of a new hub; on Ok the stored mapping changed.
  ConfirmResult confirm_hub(std::string_view mac);

  // Values seen by the Satel objects: -1 while State 0, while the hub is not confirmed or without a source.
  std::int8_t zone_value(std::uint16_t nr) const;
  std::int8_t input_value(std::uint16_t nr) const;
  // Device output, or scene output (always 0) for Nr 201-256 while scenes are on.
  std::int8_t output_value(std::uint16_t nr) const;

  // Lua command (`nr`: zone Nr, or output Nr = device id or scene Nr). Sets LastError as alarm.md 5.3; the
  // passwords are compared as text and never kept.
  CommandResult command(Action a, std::uint16_t nr, std::string_view user_password, std::string_view admin_password);

  // Timers: live timeout, snapshot end, confirmation watch, return of a missing source.
  void tick(std::uint32_t now_ms);

  // Hands the next command allowed to leave at `now_ms` to `post`; clears LastError 4 and 5 when one is sent. Retry
  // puts the command back at the head of the queue unchanged (not counted sent, LastError untouched); Refused drops
  // it as a target without source (LastError 6). Returns true when `post` accepted one.
  bool publish_next(std::uint32_t now_ms, const std::function<PostResult(const Publish &)> &post);
  // Command topic bytes with the NUL this mapper builds (MapperConfig::topic_cap, at most kPublishTopicMax).
  std::size_t topic_cap() const { return topic_cap_; }

  Table &table() { return table_; }
  const Table &table() const { return table_; }
  const Link &link() const { return link_; }
  // Name and firmware of the hub of the last system message that carried them (page, alarm.md 3.6).
  const std::string &hub_name() const { return hub_name_; }
  const std::string &hub_fw() const { return hub_fw_; }
  const Queue &queue() const { return queue_; }
  MessageCounters &counters() { return counters_; }
  const MessageCounters &counters() const { return counters_; }

private:
  bool connected() const { return link_.state() == 1 && link_.hub_ok(); }
  TargetKind kind_of(Action a, std::uint16_t nr) const;
  bool has_source(TargetKind k, std::uint16_t nr) const;
  std::int8_t raw_value(TargetKind k, std::uint16_t nr) const;
  bool on_system(std::string_view payload, bool retained, std::uint32_t now_ms);
  void check_source_back();
  void note_refusal(CommandResult r);
  void refuse_no_source(const Command &c);

  Table table_;
  std::size_t topic_cap_;
  Link link_;
  Queue queue_;
  MapperSettings settings_;
  MessageCounters counters_;
  std::string hub_name_;
  std::string hub_fw_;
  bool no_source_set_ = false; // LastError 6 belongs to `no_source_`
  Command no_source_;
};

} // namespace bewave_map

// GATE ALARM runtime decisions of the firmware glue (docs/gate-alarm/alarm.md 3.3, 5.1, 5.3, D12): the broker
// session snapshot mapped to a Link input, the map file recovery step at start, the save state of the map (R-2), and
// the check of a map from a settings backup (the web view is bewave_view.h). Pure functions, no module state; the
// session event and the save state from the task that owns the Mapper, the others from any task.
#pragma once

#include "bewave_mapper.h"
#include "bewave_store.h"

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

namespace bewave_map
{

// Broker session as the firmware sees it (plugins::GateSession and the settings copy).
struct SessionInput
{
  bool enabled = false;        // MQTT switched on
  bool pub_prefix_set = false; // gate_alarm_pub_prefix not empty
  bool sub_prefix_set = false; // gate_alarm_sub_prefix not empty
  bool connected = false;      // broker connected
  bool broker_error = false;   // last broker session error not None
};

// Link input of one session snapshot.
enum class SessionEvent : std::uint8_t
{
  Error, // MQTT off, a prefix empty or a broker error while not connected: LastError 2
  Up,    // connected: clears LastError 2
  Down,  // not connected yet, no error (connecting): no change
};

// Maps a session snapshot to its Link input (alarm.md 5.3 code 2).
SessionEvent session_event(const SessionInput &in);

// Why State is 0, for the dashboard (alarm.md 5.1, 5.3); None while State is 1.
enum class StateReason : std::uint8_t
{
  None = 0,
  MqttOff,       // MQTT switched off
  NoPrefix,      // gate_alarm_pub_prefix or gate_alarm_sub_prefix empty
  OtherHub,      // another hub than the stored one is seen (D11)
  Broker,        // the broker is not connected (refused, unreachable or still connecting)
  NoLiveMessage, // connected, but no live system message of the stored hub within the timeout
};

// Reason of State `state` from the session snapshot and the other-hub flag; the configuration first, then the hub,
// then the broker.
StateReason state_reason(const SessionInput &in, std::uint8_t state, bool other_hub);

// JSON text of a reason ("mqtt_off", "no_prefix", "other_hub", "broker", "no_live_message"); nullptr for None.
const char *state_reason_text(StateReason r);

// Applies `e` to the mapper (session_error / session_up / session_down).
void apply_session(Mapper &m, SessionEvent e);

// Next step of the web request slot of the grenton task (I1): an answer that could not be posted (lock wait ran
// out) is posted again before anything else, so a taken request is never performed twice.
enum class RequestStep : std::uint8_t
{
  Idle,       // nothing to do
  PostAnswer, // retry posting the answer of the request already performed
  Take,       // take the pending request and perform it
};

// Step from the local "answer not yet posted" flag and the slot's pending flag.
RequestStep request_step(bool answer_unposted, bool request_pending);

// What the start does with the map file and its temp file (alarm.md 3.3, esp32-cpp.md §Memory).
struct MapFileStep
{
  bool rename_temp = false; // only the temp file exists: rename it to the target first (an interrupted save)
  bool remove_temp = false; // both exist: the target is the last complete save, the temp file is dropped
  bool load = false;        // a target exists (after the rename): load it; else start with an empty table
};

// Recovery step from the presence of the target and the temp file.
MapFileStep map_file_step(bool target_present, bool temp_present);

// Outcome of one save of the map file (alarm.md 3.3).
enum class SaveOutcome : std::uint8_t
{
  Unchanged,   // the table text equals the saved map: nothing written
  Written,     // file written and the saved copy updated
  CopyBusy,    // file written, the saved copy not updated (its lock wait ran out)
  TooBig,      // the table text exceeds the map file limit: not written
  WriteFailed, // the file write failed
};

// Save state of the map (grenton task only): a table change waits for a save; a failed save is the dashboard fault
// gate.alarmMapSaveFailed.
struct MapSaveState
{
  bool dirty = false;  // the table changed since the last save that reached the saved copy
  bool failed = false; // the last save attempt did not write the file
};

// What the caller does after record_save.
struct SaveVerdict
{
  bool retry = false;       // keep trying: the next save waits the retry interval
  bool log_failure = false; // a new failure episode: log it once
};

// Applies the outcome `o` of a save to `s` (R-2): Unchanged and Written clear both flags (a table back at the saved
// content clears the fault too); CopyBusy keeps `dirty` and clears `failed` (the file is right); TooBig and
// WriteFailed keep `dirty`, set `failed` and ask to log only when `failed` was clear.
SaveVerdict record_save(MapSaveState &s, SaveOutcome o);

// Result of restore_map.
enum class RestoreCheck : std::uint8_t
{
  Ok,
  Damaged, // not a valid v1 map for these limits (load_json Damaged)
  TooBig,  // the normalised text does not fit the buffer
};

// Checks the "gate_alarm_map" object of a backup with load_json against `limits` and writes its normalised text
// (write_json of the loaded table) into `out` (`cap` bytes with the NUL); `len` = bytes without the NUL.
RestoreCheck restore_map(JsonVariantConst map, const Limits &limits, char *out, std::size_t cap, std::size_t &len);

} // namespace bewave_map

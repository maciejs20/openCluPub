// Implementation of the GATE ALARM runtime decisions (bewave_runtime.h).
#include "bewave_runtime.h"

#include <string>

namespace bewave_map
{

// Off, unconfigured or failed sessions report code 2; a live connection clears it.
SessionEvent session_event(const SessionInput &in)
{
  if (!in.enabled || !in.pub_prefix_set || !in.sub_prefix_set)
  {
    return SessionEvent::Error;
  }
  if (in.connected)
  {
    return SessionEvent::Up;
  }
  return in.broker_error ? SessionEvent::Error : SessionEvent::Down;
}

// State 1 needs no reason; otherwise the first unmet condition in the order of the setup.
StateReason state_reason(const SessionInput &in, std::uint8_t state, bool other_hub)
{
  if (state != 0)
  {
    return StateReason::None;
  }
  if (!in.enabled)
  {
    return StateReason::MqttOff;
  }
  if (!in.pub_prefix_set || !in.sub_prefix_set)
  {
    return StateReason::NoPrefix;
  }
  if (other_hub)
  {
    return StateReason::OtherHub;
  }
  return in.connected ? StateReason::NoLiveMessage : StateReason::Broker;
}

// Fixed texts of /api/status gate_alarm.reason.
const char *state_reason_text(StateReason r)
{
  switch (r)
  {
  case StateReason::MqttOff:
    return "mqtt_off";
  case StateReason::NoPrefix:
    return "no_prefix";
  case StateReason::OtherHub:
    return "other_hub";
  case StateReason::Broker:
    return "broker";
  case StateReason::NoLiveMessage:
    return "no_live_message";
  case StateReason::None:
    break;
  }
  return nullptr;
}

// One Link call per event; each call is idempotent, so it may run every loop pass.
void apply_session(Mapper &m, SessionEvent e)
{
  switch (e)
  {
  case SessionEvent::Error:
    m.session_error();
    break;
  case SessionEvent::Up:
    m.session_up();
    break;
  case SessionEvent::Down:
    m.session_down();
    break;
  }
}

// An unposted answer blocks taking: the slot still reads pending until the answer lands.
RequestStep request_step(bool answer_unposted, bool request_pending)
{
  if (answer_unposted)
  {
    return RequestStep::PostAnswer;
  }
  return request_pending ? RequestStep::Take : RequestStep::Idle;
}

// Target wins over a leftover temp file; a lone temp file is the last save interrupted before its rename.
MapFileStep map_file_step(bool target_present, bool temp_present)
{
  MapFileStep s;
  s.rename_temp = !target_present && temp_present;
  s.remove_temp = target_present && temp_present;
  s.load = target_present || temp_present;
  return s;
}

// A failure keeps the change waiting; success or an unchanged table ends the episode.
SaveVerdict record_save(MapSaveState &s, SaveOutcome o)
{
  SaveVerdict v;
  switch (o)
  {
  case SaveOutcome::Unchanged:
  case SaveOutcome::Written:
    s.dirty = false;
    s.failed = false;
    return v;
  case SaveOutcome::CopyBusy:
    s.failed = false;
    break;
  case SaveOutcome::TooBig:
  case SaveOutcome::WriteFailed:
    v.log_failure = !s.failed;
    s.failed = true;
    break;
  }
  s.dirty = true;
  v.retry = true;
  return v;
}

// Loads into a scratch table, then writes it back: the stored text is the firmware's own format.
RestoreCheck restore_map(JsonVariantConst map, const Limits &limits, char *out, std::size_t cap, std::size_t &len)
{
  len = 0;
  if (!map.is<JsonObjectConst>())
  {
    return RestoreCheck::Damaged;
  }
  std::string text;
  serializeJson(map, text);
  Table t(limits, 0, false);
  if (load_json(text, t) != LoadResult::Ok)
  {
    return RestoreCheck::Damaged;
  }
  return write_json(t, out, cap, len) ? RestoreCheck::Ok : RestoreCheck::TooBig;
}

} // namespace bewave_map

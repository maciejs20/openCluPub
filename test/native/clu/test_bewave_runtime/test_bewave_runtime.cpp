// Unit tests for the GATE ALARM runtime decisions (lib/clu/clu_bewave_map/src/bewave_runtime.h): session →
// Link input, map file recovery step, map save state (R-2) and restore check of a backup map.
// Run: bash .claude/skills/openclu-coding/test.sh test_bewave_runtime

#include "bewave_runtime.h"

#include <unity.h>

#include <cstring>
#include <memory>
#include <string>

using namespace bewave_map;

namespace
{

constexpr Limits kLimits{8, 4, 4, 2, 8};

// The example of docs/gate-alarm/alarm.md 3.3.
constexpr const char *kSpecExample =
    "{\"v\":1, \"hub\":\"00:11:22:33:44:55\","
    " \"zones\":[{\"nr\":1,\"sn\":\"1000000000000000000\",\"name\":\"Night\"},"
    "{\"nr\":2,\"sn\":\"1000000000000000256\",\"name\":\"Full\"}],"
    " \"scenes\":[{\"nr\":201,\"sn\":\"1000000000000000512\",\"name\":\"All off\"}],"
    " \"devices\":[{\"id\":12,\"name\":\"Hall detector\",\"type\":\"APD_200\",\"in\":\"violation\",\"out\":false},"
    "{\"id\":30,\"name\":\"Garden light\",\"type\":\"ASW_220\",\"in\":\"input_state\",\"out\":true}]}";

// Session input from five flags.
SessionInput in(bool enabled, bool pub, bool sub, bool connected, bool error)
{
  SessionInput s;
  s.enabled = enabled;
  s.pub_prefix_set = pub;
  s.sub_prefix_set = sub;
  s.connected = connected;
  s.broker_error = error;
  return s;
}

// Small mapper, prefixes "p"/"s", every switch on.
std::unique_ptr<Mapper> mapper()
{
  MapperConfig cfg;
  cfg.live_timeout_ms = 1000;
  cfg.quiet_ms = 10;
  cfg.unconfirmed_ms = 100;
  cfg.queue_depth = 2;
  cfg.per_target_per_s = 2;
  cfg.limits = kLimits;
  MapperSettings s;
  s.pub_prefix = "p";
  s.sub_prefix = "s";
  s.switches = {true, true, true, true};
  s.local_code = "1";
  return std::make_unique<Mapper>(cfg, s);
}

// restore_map on `text` parsed as JSON.
RestoreCheck restore(const char *text, char *out, std::size_t cap, std::size_t &len)
{
  JsonDocument doc;
  deserializeJson(doc, text);
  return restore_map(doc.as<JsonVariantConst>(), kLimits, out, cap, len);
}

} // namespace

// Nothing to reset: pure functions.
void setUp() {}

// Nothing to release.
void tearDown() {}

// MQTT off, either prefix empty: Error whatever the connection.
void test_session_off_or_unconfigured_is_error()
{
  TEST_ASSERT_EQUAL(SessionEvent::Error, session_event(in(false, true, true, true, false)));
  TEST_ASSERT_EQUAL(SessionEvent::Error, session_event(in(true, false, true, true, false)));
  TEST_ASSERT_EQUAL(SessionEvent::Error, session_event(in(true, true, false, true, false)));
  TEST_ASSERT_EQUAL(SessionEvent::Error, session_event(SessionInput{}));
}

// Configured: connected → Up (also with a stale error), error → Error, connecting → Down.
void test_session_configured_states()
{
  TEST_ASSERT_EQUAL(SessionEvent::Up, session_event(in(true, true, true, true, false)));
  TEST_ASSERT_EQUAL(SessionEvent::Up, session_event(in(true, true, true, true, true)));
  TEST_ASSERT_EQUAL(SessionEvent::Error, session_event(in(true, true, true, false, true)));
  TEST_ASSERT_EQUAL(SessionEvent::Down, session_event(in(true, true, true, false, false)));
}

// apply_session: Error sets LastError 2, Down keeps it, Up clears it.
void test_apply_session_transitions()
{
  std::unique_ptr<Mapper> m = mapper();
  apply_session(*m, SessionEvent::Error);
  TEST_ASSERT_EQUAL(LinkError::Broker, m->link().last_error());
  const std::uint32_t seq = m->link().error_seq();
  apply_session(*m, SessionEvent::Error);
  TEST_ASSERT_EQUAL(seq, m->link().error_seq());
  apply_session(*m, SessionEvent::Down);
  TEST_ASSERT_EQUAL(LinkError::Broker, m->link().last_error());
  apply_session(*m, SessionEvent::Up);
  TEST_ASSERT_EQUAL(LinkError::None, m->link().last_error());
}

// R-2: a failed write keeps the change waiting, asks for a retry, sets the fault and logs once.
void test_save_write_failed_keeps_dirty()
{
  MapSaveState st;
  st.dirty = true;
  const SaveVerdict v = record_save(st, SaveOutcome::WriteFailed);
  TEST_ASSERT_TRUE(st.dirty);
  TEST_ASSERT_TRUE(st.failed);
  TEST_ASSERT_TRUE(v.retry);
  TEST_ASSERT_TRUE(v.log_failure);
}

// A second failure of the same episode retries again without a second log.
void test_save_second_failure_not_logged()
{
  MapSaveState st;
  st.dirty = true;
  record_save(st, SaveOutcome::WriteFailed);
  const SaveVerdict v = record_save(st, SaveOutcome::TooBig);
  TEST_ASSERT_TRUE(st.dirty);
  TEST_ASSERT_TRUE(st.failed);
  TEST_ASSERT_TRUE(v.retry);
  TEST_ASSERT_FALSE(v.log_failure);
}

// A too big table is a failure like a refused write (new episode logged).
void test_save_too_big_is_failure()
{
  MapSaveState st;
  st.dirty = true;
  const SaveVerdict v = record_save(st, SaveOutcome::TooBig);
  TEST_ASSERT_TRUE(st.dirty);
  TEST_ASSERT_TRUE(st.failed);
  TEST_ASSERT_TRUE(v.retry);
  TEST_ASSERT_TRUE(v.log_failure);
}

// A successful retry ends the episode: change saved, fault cleared, no retry; the next failure logs again.
void test_save_written_after_failure_clears()
{
  MapSaveState st;
  st.dirty = true;
  record_save(st, SaveOutcome::WriteFailed);
  const SaveVerdict v = record_save(st, SaveOutcome::Written);
  TEST_ASSERT_FALSE(st.dirty);
  TEST_ASSERT_FALSE(st.failed);
  TEST_ASSERT_FALSE(v.retry);
  TEST_ASSERT_FALSE(v.log_failure);
  st.dirty = true;
  TEST_ASSERT_TRUE(record_save(st, SaveOutcome::WriteFailed).log_failure);
}

// R-2: the table back at the saved content (nothing to write) clears the fault of a failed save.
void test_save_unchanged_after_failure_clears_fault()
{
  MapSaveState st;
  st.dirty = true;
  record_save(st, SaveOutcome::WriteFailed);
  const SaveVerdict v = record_save(st, SaveOutcome::Unchanged);
  TEST_ASSERT_FALSE(st.dirty);
  TEST_ASSERT_FALSE(st.failed);
  TEST_ASSERT_FALSE(v.retry);
}

// File written but the saved copy busy: no fault, the save is tried again to update the copy.
void test_save_copy_busy_retries_without_fault()
{
  MapSaveState st;
  st.dirty = true;
  record_save(st, SaveOutcome::WriteFailed);
  const SaveVerdict v = record_save(st, SaveOutcome::CopyBusy);
  TEST_ASSERT_TRUE(st.dirty);
  TEST_ASSERT_FALSE(st.failed);
  TEST_ASSERT_TRUE(v.retry);
  TEST_ASSERT_FALSE(v.log_failure);
}

// Neither file: empty table, nothing to do.
void test_map_file_none()
{
  const MapFileStep s = map_file_step(false, false);
  TEST_ASSERT_FALSE(s.rename_temp);
  TEST_ASSERT_FALSE(s.remove_temp);
  TEST_ASSERT_FALSE(s.load);
}

// Target only: load it.
void test_map_file_target_only()
{
  const MapFileStep s = map_file_step(true, false);
  TEST_ASSERT_FALSE(s.rename_temp);
  TEST_ASSERT_FALSE(s.remove_temp);
  TEST_ASSERT_TRUE(s.load);
}

// Temp only (save interrupted before the rename): rename it, then load.
void test_map_file_temp_only_recovered()
{
  const MapFileStep s = map_file_step(false, true);
  TEST_ASSERT_TRUE(s.rename_temp);
  TEST_ASSERT_FALSE(s.remove_temp);
  TEST_ASSERT_TRUE(s.load);
}

// Both: the target wins, the temp file goes.
void test_map_file_both_target_wins()
{
  const MapFileStep s = map_file_step(true, true);
  TEST_ASSERT_FALSE(s.rename_temp);
  TEST_ASSERT_TRUE(s.remove_temp);
  TEST_ASSERT_TRUE(s.load);
}

// The spec example is accepted and normalised to the store format.
void test_restore_accepts_spec_example()
{
  char out[1024];
  std::size_t len = 0;
  TEST_ASSERT_EQUAL(RestoreCheck::Ok, restore(kSpecExample, out, sizeof out, len));
  TEST_ASSERT_EQUAL_STRING(
      "{\"v\":1,\"hub\":\"00:11:22:33:44:55\","
      "\"zones\":[{\"nr\":1,\"sn\":\"1000000000000000000\",\"name\":\"Night\"},"
      "{\"nr\":2,\"sn\":\"1000000000000000256\",\"name\":\"Full\"}],"
      "\"scenes\":[{\"nr\":201,\"sn\":\"1000000000000000512\",\"name\":\"All off\"}],"
      "\"devices\":[{\"id\":12,\"name\":\"Hall detector\",\"type\":\"APD_200\",\"in\":\"violation\",\"out\":false},"
      "{\"id\":30,\"name\":\"Garden light\",\"type\":\"ASW_220\",\"in\":\"input_state\",\"out\":true}]}",
      out);
  TEST_ASSERT_EQUAL(std::strlen(out), len);
}

// A damaged map (zone Nr 33 out of range, wrong version, not an object) is refused.
void test_restore_refuses_damaged()
{
  char out[1024];
  std::size_t len = 7;
  TEST_ASSERT_EQUAL(RestoreCheck::Damaged,
                    restore("{\"v\":1,\"hub\":\"\",\"zones\":[{\"nr\":33,\"sn\":\"1\",\"name\":\"X\"}],\"scenes\":[],"
                            "\"devices\":[]}",
                            out, sizeof out, len));
  TEST_ASSERT_EQUAL(0, len);
  TEST_ASSERT_EQUAL(RestoreCheck::Damaged,
                    restore("{\"v\":2,\"hub\":\"\",\"zones\":[],\"scenes\":[],\"devices\":[]}", out, sizeof out, len));
  TEST_ASSERT_EQUAL(RestoreCheck::Damaged, restore("[1]", out, sizeof out, len));
  TEST_ASSERT_EQUAL(RestoreCheck::Damaged, restore("null", out, sizeof out, len));
}

// A valid map larger than the buffer is TooBig: the exact length is refused, one byte more fits.
void test_restore_too_big_boundary()
{
  const char *empty = "{\"v\":1,\"hub\":\"\",\"zones\":[],\"scenes\":[],\"devices\":[]}";
  const std::size_t n = std::strlen(empty);
  char out[128];
  std::size_t len = 0;
  TEST_ASSERT_EQUAL(RestoreCheck::TooBig, restore(empty, out, n, len));
  TEST_ASSERT_EQUAL(RestoreCheck::Ok, restore(empty, out, n + 1, len));
  TEST_ASSERT_EQUAL(n, len);
}

// The device's own backup round trip (B1): the saved map written into a backup beside "plugins" restores to the
// same text.
void test_restore_own_backup_round_trip()
{
  std::unique_ptr<Mapper> m = mapper();
  m->on_message("p/system/tx", "{\"mac\":\"AA\"}", true, 0);
  m->on_message("p/alarms/Night/tx", "{\"name\":\"Night\",\"sn\":5}", true, 0);
  m->on_message("p/devices/3/tx", "{\"name\":\"Door\",\"type\":\"INT_E\",\"violation\":1}", true, 0);
  char saved[1024];
  std::size_t saved_len = 0;
  TEST_ASSERT_TRUE(write_json(m->table(), saved, sizeof saved, saved_len));
  JsonDocument backup;
  backup["wifi_ssid"] = "x";
  backup["plugins"]["esp32"] = "{}";
  JsonDocument map;
  deserializeJson(map, saved, saved_len);
  backup["gate_alarm_map"] = map;
  std::string text;
  serializeJson(backup, text);
  JsonDocument back;
  TEST_ASSERT_FALSE(deserializeJson(back, text));
  char out[1024];
  std::size_t len = 0;
  TEST_ASSERT_EQUAL(RestoreCheck::Ok, restore_map(back["gate_alarm_map"], kLimits, out, sizeof out, len));
  TEST_ASSERT_EQUAL(saved_len, len);
  TEST_ASSERT_EQUAL_STRING(saved, out);
}

// Request slot steps (I1): an unposted answer is retried and the still-pending request is never taken again.
void test_request_step_table()
{
  TEST_ASSERT_EQUAL(RequestStep::Idle, request_step(false, false));
  TEST_ASSERT_EQUAL(RequestStep::Take, request_step(false, true));
  TEST_ASSERT_EQUAL(RequestStep::PostAnswer, request_step(true, true));
  TEST_ASSERT_EQUAL(RequestStep::PostAnswer, request_step(true, false));
}

// Reason of State 0 in setup order; State 1 has none.
void test_state_reason_order()
{
  TEST_ASSERT_EQUAL(StateReason::None, state_reason(in(false, false, false, false, false), 1, true));
  TEST_ASSERT_EQUAL(StateReason::MqttOff, state_reason(in(false, true, true, true, false), 0, true));
  TEST_ASSERT_EQUAL(StateReason::NoPrefix, state_reason(in(true, false, true, true, false), 0, true));
  TEST_ASSERT_EQUAL(StateReason::NoPrefix, state_reason(in(true, true, false, true, false), 0, true));
  TEST_ASSERT_EQUAL(StateReason::OtherHub, state_reason(in(true, true, true, false, true), 0, true));
  TEST_ASSERT_EQUAL(StateReason::Broker, state_reason(in(true, true, true, false, true), 0, false));
  TEST_ASSERT_EQUAL(StateReason::Broker, state_reason(in(true, true, true, false, false), 0, false));
  TEST_ASSERT_EQUAL(StateReason::NoLiveMessage, state_reason(in(true, true, true, true, false), 0, false));
}

// Every reason has its fixed text; None has none.
void test_state_reason_texts()
{
  TEST_ASSERT_NULL(state_reason_text(StateReason::None));
  TEST_ASSERT_EQUAL_STRING("mqtt_off", state_reason_text(StateReason::MqttOff));
  TEST_ASSERT_EQUAL_STRING("no_prefix", state_reason_text(StateReason::NoPrefix));
  TEST_ASSERT_EQUAL_STRING("other_hub", state_reason_text(StateReason::OtherHub));
  TEST_ASSERT_EQUAL_STRING("broker", state_reason_text(StateReason::Broker));
  TEST_ASSERT_EQUAL_STRING("no_live_message", state_reason_text(StateReason::NoLiveMessage));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_session_off_or_unconfigured_is_error);
  RUN_TEST(test_session_configured_states);
  RUN_TEST(test_apply_session_transitions);
  RUN_TEST(test_map_file_none);
  RUN_TEST(test_map_file_target_only);
  RUN_TEST(test_map_file_temp_only_recovered);
  RUN_TEST(test_map_file_both_target_wins);
  RUN_TEST(test_restore_accepts_spec_example);
  RUN_TEST(test_restore_refuses_damaged);
  RUN_TEST(test_restore_too_big_boundary);
  RUN_TEST(test_restore_own_backup_round_trip);
  RUN_TEST(test_request_step_table);
  RUN_TEST(test_state_reason_order);
  RUN_TEST(test_state_reason_texts);
  RUN_TEST(test_save_write_failed_keeps_dirty);
  RUN_TEST(test_save_second_failure_not_logged);
  RUN_TEST(test_save_too_big_is_failure);
  RUN_TEST(test_save_written_after_failure_clears);
  RUN_TEST(test_save_unchanged_after_failure_clears_fault);
  RUN_TEST(test_save_copy_busy_retries_without_fault);
  return UNITY_END();
}

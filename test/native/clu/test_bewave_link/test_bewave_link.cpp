// Unit tests for the beWave hub connection state (lib/clu/clu_bewave_map/src/bewave_link.h); one test per row of the
// transition table of alarm.md 5.1/5.3. Run: bash .claude/skills/openclu-coding/test.sh test_bewave_link

#include "bewave_link.h"

#include <unity.h>

#include <memory>

using namespace bewave_map;

namespace
{

constexpr std::uint32_t kTimeout = 93000;
constexpr const char *kHub = "001122334455";
constexpr const char *kOther = "AABBCCDDEEFF";

std::unique_ptr<Link> g_l;

// Link with the stored hub kHub, State 1 after a live message at t = 0.
void connect()
{
  g_l->set_hub(kHub);
  g_l->system_message(kHub, false, 0);
}

} // namespace

// Fresh link before every test.
void setUp()
{
  g_l = std::make_unique<Link>(kTimeout);
}

// Releases the link.
void tearDown()
{
  g_l.reset();
}

// Start: State 0, LastError 0, no hub, sequences 0.
void test_start()
{
  TEST_ASSERT_EQUAL(0, g_l->state());
  TEST_ASSERT_EQUAL(LinkError::None, g_l->last_error());
  TEST_ASSERT_FALSE(g_l->hub_ok());
  TEST_ASSERT_EQUAL(0, g_l->state_seq());
  TEST_ASSERT_EQUAL(0, g_l->error_seq());
}

// Retained system messages alone keep State 0.
void test_retained_only_keeps_0()
{
  g_l->set_hub(kHub);
  const SystemResult r = g_l->system_message(kHub, true, 10);
  TEST_ASSERT_TRUE(r.take_state);
  TEST_ASSERT_EQUAL(0, g_l->state());
  TEST_ASSERT_EQUAL(0, g_l->state_seq());
}

// A live message of the stored hub: State 1, one state change.
void test_live_sets_1()
{
  connect();
  TEST_ASSERT_EQUAL(1, g_l->state());
  TEST_ASSERT_EQUAL(1, g_l->state_seq());
  TEST_ASSERT_TRUE(g_l->hub_ok());
}

// Timeout - 1 ms keeps State 1.
void test_timeout_minus_1_keeps_1()
{
  connect();
  g_l->tick(kTimeout - 1);
  TEST_ASSERT_EQUAL(1, g_l->state());
}

// Exactly the timeout: State 0, LastError 3.
void test_timeout_equal_drops()
{
  connect();
  g_l->tick(kTimeout);
  TEST_ASSERT_EQUAL(0, g_l->state());
  TEST_ASSERT_EQUAL(LinkError::NoLive, g_l->last_error());
  TEST_ASSERT_EQUAL(2, g_l->state_seq());
  TEST_ASSERT_EQUAL(1, g_l->error_seq());
}

// Timeout + 1 ms: State 0.
void test_timeout_plus_1_drops()
{
  connect();
  g_l->tick(kTimeout + 1);
  TEST_ASSERT_EQUAL(0, g_l->state());
}

// Broker lost and back within the timeout: State 1, no sequence change.
void test_reconnect_within_timeout_keeps_1()
{
  connect();
  g_l->session_down();
  g_l->tick(kTimeout / 2);
  g_l->session_up();
  g_l->system_message(kHub, true, kTimeout / 2 + 1);
  g_l->tick(kTimeout - 1);
  TEST_ASSERT_EQUAL(1, g_l->state());
  TEST_ASSERT_EQUAL(1, g_l->state_seq());
  TEST_ASSERT_EQUAL(0, g_l->error_seq());
}

// Session error sets 2; session up clears it.
void test_session_error_and_up()
{
  g_l->session_error();
  TEST_ASSERT_EQUAL(LinkError::Broker, g_l->last_error());
  TEST_ASSERT_EQUAL(1, g_l->error_seq());
  g_l->session_up();
  TEST_ASSERT_EQUAL(LinkError::None, g_l->last_error());
}

// R-10: a command error set while the session error lasts stays; the repeated session error of the next passes
// neither writes 2 again nor fires OnError.
void test_session_error_repeated_keeps_command_error()
{
  g_l->session_error();
  g_l->set_error(LinkError::Refused);
  TEST_ASSERT_EQUAL(2, g_l->error_seq());
  g_l->session_error();
  g_l->session_error();
  TEST_ASSERT_EQUAL(LinkError::Refused, g_l->last_error());
  TEST_ASSERT_EQUAL(2, g_l->error_seq());
}

// A new session error episode (after up or a plain down) sets 2 again and fires OnError once.
void test_session_error_new_episode_sets_again()
{
  g_l->session_error();
  g_l->set_error(LinkError::Code);
  g_l->session_up();
  g_l->session_error();
  TEST_ASSERT_EQUAL(LinkError::Broker, g_l->last_error());
  TEST_ASSERT_EQUAL(3, g_l->error_seq());
  g_l->set_error(LinkError::NoSource);
  g_l->session_down();
  g_l->session_error();
  TEST_ASSERT_EQUAL(LinkError::Broker, g_l->last_error());
  TEST_ASSERT_EQUAL(5, g_l->error_seq());
}

// Another MAC: State 0, LastError 3, no state taken.
void test_other_mac_stops()
{
  connect();
  const SystemResult r = g_l->system_message(kOther, false, 5);
  TEST_ASSERT_FALSE(r.take_state);
  TEST_ASSERT_FALSE(r.hub_stored);
  TEST_ASSERT_EQUAL(0, g_l->state());
  TEST_ASSERT_EQUAL(LinkError::NoLive, g_l->last_error());
  TEST_ASSERT_FALSE(g_l->hub_ok());
  TEST_ASSERT_TRUE(g_l->other_hub());
}

// A retained message of another hub stops mapping as well.
void test_other_mac_retained_stops()
{
  g_l->set_hub(kHub);
  g_l->system_message(kOther, true, 5);
  TEST_ASSERT_FALSE(g_l->hub_ok());
}

// Confirming a MAC that is not the one seen: NotSeen, nothing changes.
void test_confirm_wrong_mac()
{
  connect();
  g_l->system_message(kOther, false, 5);
  TEST_ASSERT_EQUAL(ConfirmResult::NotSeen, g_l->confirm_hub("010203040506"));
  TEST_ASSERT_EQUAL_STRING(kHub, g_l->hub().c_str());
  TEST_ASSERT_FALSE(g_l->hub_ok());
}

// Confirming with nothing seen: NotSeen.
void test_confirm_nothing_seen()
{
  TEST_ASSERT_EQUAL(ConfirmResult::NotSeen, g_l->confirm_hub(""));
}

// Confirming the seen MAC stores it; the next live message sets State 1 and clears 3.
void test_confirm_resumes()
{
  connect();
  g_l->system_message(kOther, false, 5);
  TEST_ASSERT_EQUAL(ConfirmResult::Ok, g_l->confirm_hub(kOther));
  TEST_ASSERT_EQUAL_STRING(kOther, g_l->hub().c_str());
  TEST_ASSERT_TRUE(g_l->hub_ok());
  TEST_ASSERT_EQUAL(0, g_l->state());
  g_l->system_message(kOther, false, 6);
  TEST_ASSERT_EQUAL(1, g_l->state());
  TEST_ASSERT_EQUAL(LinkError::None, g_l->last_error());
}

// The first hub seen with no stored hub is stored without asking (store changed once).
void test_first_hub_stored()
{
  SystemResult r = g_l->system_message(kHub, true, 0);
  TEST_ASSERT_TRUE(r.hub_stored);
  TEST_ASSERT_TRUE(r.take_state);
  TEST_ASSERT_EQUAL_STRING(kHub, g_l->hub().c_str());
  r = g_l->system_message(kHub, true, 1);
  TEST_ASSERT_FALSE(r.hub_stored);
}

// A system message without mac changes nothing.
void test_no_mac_ignored()
{
  const SystemResult r = g_l->system_message("", false, 0);
  TEST_ASSERT_FALSE(r.take_state);
  TEST_ASSERT_FALSE(r.hub_stored);
  TEST_ASSERT_EQUAL(0, g_l->state());
}

// error_seq grows only on a change to a non-zero value (same code again and clearing do not count).
void test_error_seq_only_on_change_to_nonzero()
{
  g_l->set_error(LinkError::Refused);
  g_l->set_error(LinkError::Refused);
  TEST_ASSERT_EQUAL(1, g_l->error_seq());
  g_l->clear(LinkError::Refused);
  TEST_ASSERT_EQUAL(1, g_l->error_seq());
  g_l->set_error(LinkError::Code);
  g_l->set_error(LinkError::Dropped);
  TEST_ASSERT_EQUAL(3, g_l->error_seq());
}

// Clearing a code that is not the current one leaves the current code.
void test_clear_does_not_touch_other_code()
{
  g_l->set_error(LinkError::Dropped);
  g_l->clear(LinkError::Refused);
  g_l->session_up();
  connect();
  TEST_ASSERT_EQUAL(LinkError::Dropped, g_l->last_error());
}

// Code 3 clears on a live message of the hub.
void test_live_clears_3()
{
  connect();
  g_l->tick(kTimeout);
  g_l->system_message(kHub, false, kTimeout + 10);
  TEST_ASSERT_EQUAL(LinkError::None, g_l->last_error());
  TEST_ASSERT_EQUAL(1, g_l->state());
}

// Code 3 is not cleared by a retained message.
void test_retained_does_not_clear_3()
{
  connect();
  g_l->tick(kTimeout);
  g_l->system_message(kHub, true, kTimeout + 10);
  TEST_ASSERT_EQUAL(LinkError::NoLive, g_l->last_error());
}

// Runs the link tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_start);
  RUN_TEST(test_retained_only_keeps_0);
  RUN_TEST(test_live_sets_1);
  RUN_TEST(test_timeout_minus_1_keeps_1);
  RUN_TEST(test_timeout_equal_drops);
  RUN_TEST(test_timeout_plus_1_drops);
  RUN_TEST(test_reconnect_within_timeout_keeps_1);
  RUN_TEST(test_session_error_and_up);
  RUN_TEST(test_session_error_repeated_keeps_command_error);
  RUN_TEST(test_session_error_new_episode_sets_again);
  RUN_TEST(test_other_mac_stops);
  RUN_TEST(test_other_mac_retained_stops);
  RUN_TEST(test_confirm_wrong_mac);
  RUN_TEST(test_confirm_nothing_seen);
  RUN_TEST(test_confirm_resumes);
  RUN_TEST(test_first_hub_stored);
  RUN_TEST(test_no_mac_ignored);
  RUN_TEST(test_error_seq_only_on_change_to_nonzero);
  RUN_TEST(test_clear_does_not_touch_other_code);
  RUN_TEST(test_live_clears_3);
  RUN_TEST(test_retained_does_not_clear_3);
  return UNITY_END();
}

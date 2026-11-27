// Unit tests for bewave_map topic classification and command topics (lib/clu/clu_bewave_map/src/bewave_topic.h).
// Run: bash .claude/skills/openclu-coding/test.sh test_bewave_topic

#include "bewave_topic.h"

#include <unity.h>

#include <cstring>
#include <string>
#include <string_view>

using namespace bewave_map;

namespace
{

// Classifies `t` below prefix "hubPub" and returns the kind; ref in `out`.
TopicKind cls(std::string_view t, TopicRef &out)
{
  return classify(t, "hubPub", out);
}

} // namespace

// Resets nothing: the functions are stateless.
void setUp() {}

// Nothing to clean up.
void tearDown() {}

// Device ids: 0 invalid, 1 and 65535 valid, 65536 and "12a" invalid.
void test_classify_device_id_boundaries()
{
  TopicRef r;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Invalid), static_cast<int>(cls("hubPub/devices/0/tx", r)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Device), static_cast<int>(cls("hubPub/devices/1/tx", r)));
  TEST_ASSERT_EQUAL_UINT16(1, r.id);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Device), static_cast<int>(cls("hubPub/devices/65535/tx", r)));
  TEST_ASSERT_EQUAL_UINT16(65535, r.id);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Invalid), static_cast<int>(cls("hubPub/devices/65536/tx", r)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Invalid), static_cast<int>(cls("hubPub/devices/12a/tx", r)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Invalid), static_cast<int>(cls("hubPub/devices//tx", r)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Invalid), static_cast<int>(cls("hubPub/devices/123456/tx", r)));
}

// System topic and topics that are not hub state topics.
void test_classify_system_and_other()
{
  TopicRef r;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::System), static_cast<int>(cls("hubPub/system/tx", r)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Other), static_cast<int>(cls("hubPub/system/rx", r)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Other), static_cast<int>(cls("other/system/tx", r)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Other), static_cast<int>(cls("hubPubX/system/tx", r)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Other), static_cast<int>(cls("hubPub/tx", r)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Other), static_cast<int>(cls("hubPub", r)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Other), static_cast<int>(cls("hubPub/alarms//tx", r)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Other), static_cast<int>(cls("hubPub/x/tx", r)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Other), static_cast<int>(classify("a/tx", "", r)));
}

// A profile name keeps slashes, spaces and Polish letters; scene names likewise.
void test_profile_name_with_slash_and_space()
{
  TopicRef r;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Profile),
                        static_cast<int>(cls("hubPub/alarms/Noc częściowy/a b/tx", r)));
  TEST_ASSERT_EQUAL_STRING("Noc częściowy/a b", std::string(r.name).c_str());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TopicKind::Scene), static_cast<int>(cls("hubPub/scenes/Światło 07/tx", r)));
  TEST_ASSERT_EQUAL_STRING("Światło 07", std::string(r.name).c_str());
}

// Names with + or # cannot be published.
void test_name_with_plus_not_publishable()
{
  TEST_ASSERT_FALSE(publishable("a+b"));
  TEST_ASSERT_FALSE(publishable("a#"));
  TEST_ASSERT_TRUE(publishable("Noc częściowy/x"));
}

// Command topics for each kind, exact text; System has none.
void test_command_topic_exact()
{
  char buf[64];
  TEST_ASSERT_TRUE(command_topic(TopicKind::Device, "hubSub", 41, "", buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("hubSub/devices/41/rx", buf);
  TEST_ASSERT_TRUE(command_topic(TopicKind::Profile, "hubSub", 0, "Pełny", buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("hubSub/alarms/Pełny/rx", buf);
  TEST_ASSERT_TRUE(command_topic(TopicKind::Scene, "hubSub", 0, "Światło 07", buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("hubSub/scenes/Światło 07/rx", buf);
  TEST_ASSERT_FALSE(command_topic(TopicKind::System, "hubSub", 0, "", buf, sizeof buf));
  TEST_ASSERT_FALSE(command_topic(TopicKind::Device, "hubSub", 0, "", buf, sizeof buf));
  TEST_ASSERT_FALSE(command_topic(TopicKind::Device, "hubSub", 1, "", nullptr, 8));
  TEST_ASSERT_FALSE(command_topic(TopicKind::Device, "hubSub", 1, "", buf, 0));
}

// A topic that needs exactly cap bytes with its NUL fits; one byte less does not and leaves an empty string.
void test_command_topic_too_long()
{
  char buf[32];
  // "hubSub/devices/41/rx" = 20 characters + NUL = 21 bytes.
  TEST_ASSERT_TRUE(command_topic(TopicKind::Device, "hubSub", 41, "", buf, 21));
  TEST_ASSERT_EQUAL_STRING("hubSub/devices/41/rx", buf);
  TEST_ASSERT_FALSE(command_topic(TopicKind::Device, "hubSub", 41, "", buf, 20));
  TEST_ASSERT_EQUAL_STRING("", buf);
}

// M4: an empty <S> builds no command topic for any kind.
void test_command_topic_empty_prefix_refused()
{
  char buf[64] = "x";
  TEST_ASSERT_FALSE(command_topic(TopicKind::Device, "", 41, "", buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("", buf);
  TEST_ASSERT_FALSE(command_topic(TopicKind::Profile, "", 0, "Noc", buf, sizeof buf));
  TEST_ASSERT_FALSE(command_topic(TopicKind::Scene, "", 0, "Noc", buf, sizeof buf));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_classify_device_id_boundaries);
  RUN_TEST(test_classify_system_and_other);
  RUN_TEST(test_profile_name_with_slash_and_space);
  RUN_TEST(test_name_with_plus_not_publishable);
  RUN_TEST(test_command_topic_exact);
  RUN_TEST(test_command_topic_too_long);
  RUN_TEST(test_command_topic_empty_prefix_refused);
  return UNITY_END();
}

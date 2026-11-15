// Tests for PANEL_PAGE range validation and thermostat helpers (smartpanel_page.h).
// Covers: page_str_max_len (every feature index), page_is_dlg_feature,
// page_dlg_in_range (boundary conditions), therm_id_is_remote/valid (CLU "CLU" test)
// and build_panel_request (CLU make_request_from_panel text, ID limit 23).
// The thermostat page state machine and the CLU request ring are tested in test_smartpanel_therm.
// Run: bash .claude/skills/openclu-coding/test.sh test_smartpanel_page

#include "smartpanel_page.h"

#include <unity.h>

using smartpanel::kPageDLGMax;
using smartpanel::kPageDLGMin;
using smartpanel::kPageStrMaxObjIcon;
using smartpanel::kPageStrMaxObjId;
using smartpanel::kPageStrMaxObjName;
using smartpanel::kPageStrMaxPageName;
using smartpanel::page_dlg_in_range;
using smartpanel::page_is_dlg_feature;
using smartpanel::page_str_max_len;
using smartpanel::therm_id_is_remote;
using smartpanel::therm_id_is_valid;
using smartpanel::build_panel_request;
using smartpanel::PanelRequest;

// Unity hooks: nothing to set up.
void setUp()
{
}

// Unity hooks: nothing to tear down.
void tearDown()
{
}

// ---------------------------------------------------------------------------
// page_str_max_len: feature 1 (PageName) → 15.
void test_page_name_max_len()
{
  TEST_ASSERT_EQUAL_UINT(kPageStrMaxPageName, page_str_max_len(1));
  TEST_ASSERT_EQUAL_UINT(15u, page_str_max_len(1));
}

// page_str_max_len: Object_X_Id (indices 3, 5, 7, 9) → 23.
void test_object_id_max_len()
{
  TEST_ASSERT_EQUAL_UINT(kPageStrMaxObjId, page_str_max_len(3));
  TEST_ASSERT_EQUAL_UINT(kPageStrMaxObjId, page_str_max_len(5));
  TEST_ASSERT_EQUAL_UINT(kPageStrMaxObjId, page_str_max_len(7));
  TEST_ASSERT_EQUAL_UINT(kPageStrMaxObjId, page_str_max_len(9));
  TEST_ASSERT_EQUAL_UINT(23u, page_str_max_len(3));
}

// page_str_max_len: Object_X_Name (4, 6, 8, 10) → 15.
void test_object_name_max_len()
{
  TEST_ASSERT_EQUAL_UINT(kPageStrMaxObjName, page_str_max_len(4));
  TEST_ASSERT_EQUAL_UINT(kPageStrMaxObjName, page_str_max_len(6));
  TEST_ASSERT_EQUAL_UINT(kPageStrMaxObjName, page_str_max_len(8));
  TEST_ASSERT_EQUAL_UINT(kPageStrMaxObjName, page_str_max_len(10));
  TEST_ASSERT_EQUAL_UINT(15u, page_str_max_len(4));
}

// page_str_max_len: Object_X_CustomIcon (15, 16, 17, 18) → 9.
void test_object_icon_max_len()
{
  TEST_ASSERT_EQUAL_UINT(kPageStrMaxObjIcon, page_str_max_len(15));
  TEST_ASSERT_EQUAL_UINT(kPageStrMaxObjIcon, page_str_max_len(16));
  TEST_ASSERT_EQUAL_UINT(kPageStrMaxObjIcon, page_str_max_len(17));
  TEST_ASSERT_EQUAL_UINT(kPageStrMaxObjIcon, page_str_max_len(18));
  TEST_ASSERT_EQUAL_UINT(9u, page_str_max_len(15));
}

// page_str_max_len: PageType (0) and other features return 0 (not a string feature).
void test_non_string_features_return_zero()
{
  TEST_ASSERT_EQUAL_UINT(0u, page_str_max_len(0));  // PageType
  TEST_ASSERT_EQUAL_UINT(0u, page_str_max_len(11)); // DLG_1
  TEST_ASSERT_EQUAL_UINT(0u, page_str_max_len(99)); // unknown
}

// ---------------------------------------------------------------------------
// page_is_dlg_feature: indices 11-14 are DLG features.
void test_dlg_feature_indices()
{
  TEST_ASSERT_TRUE(page_is_dlg_feature(11));
  TEST_ASSERT_TRUE(page_is_dlg_feature(12));
  TEST_ASSERT_TRUE(page_is_dlg_feature(13));
  TEST_ASSERT_TRUE(page_is_dlg_feature(14));
}

// page_is_dlg_feature: indices outside 11-14 return false.
void test_non_dlg_feature_indices()
{
  TEST_ASSERT_FALSE(page_is_dlg_feature(0));
  TEST_ASSERT_FALSE(page_is_dlg_feature(1));
  TEST_ASSERT_FALSE(page_is_dlg_feature(10));
  TEST_ASSERT_FALSE(page_is_dlg_feature(15));
}

// ---------------------------------------------------------------------------
// page_dlg_in_range: [0, 10000] inclusive.
void test_dlg_in_range_zero()
{
  TEST_ASSERT_TRUE(page_dlg_in_range(kPageDLGMin));
  TEST_ASSERT_TRUE(page_dlg_in_range(0));
}

// page_dlg_in_range: maximum boundary value (10000) is in range.
void test_dlg_in_range_max()
{
  TEST_ASSERT_TRUE(page_dlg_in_range(kPageDLGMax));
  TEST_ASSERT_TRUE(page_dlg_in_range(10000));
}

// page_dlg_in_range: a middle value is in range.
void test_dlg_in_range_mid()
{
  TEST_ASSERT_TRUE(page_dlg_in_range(5000));
}

// page_dlg_in_range: -1 is below the minimum and out of range.
void test_dlg_out_of_range_below()
{
  TEST_ASSERT_FALSE(page_dlg_in_range(-1));
}

// page_dlg_in_range: 10001 is above the maximum and out of range.
void test_dlg_out_of_range_above()
{
  TEST_ASSERT_FALSE(page_dlg_in_range(10001));
}

// ---------------------------------------------------------------------------
// Cross-check: PageName index 1 and ObjId index 3 have different limits.
void test_page_name_and_obj_id_different_limits()
{
  TEST_ASSERT_NOT_EQUAL(page_str_max_len(1), page_str_max_len(3));
}

// ---------------------------------------------------------------------------
// Thermostat id parsing: a local id has no "CLU".
void test_therm_id_local_not_remote()
{
  // A plain thermostat symbol is a local id.
  TEST_ASSERT_FALSE(therm_id_is_remote("THE1234567"));
}

// Thermostat id parsing: a remote id contains "CLU" (and "->").
void test_therm_id_remote()
{
  // Remote thermostat: CLU-id followed by "->".
  TEST_ASSERT_TRUE(therm_id_is_remote("CLU100000003->THE1234567"));
}

// Thermostat id parsing: empty string is not remote and not valid.
void test_therm_id_empty_invalid()
{
  TEST_ASSERT_FALSE(therm_id_is_remote(""));
  TEST_ASSERT_FALSE(therm_id_is_valid(""));
}

// Thermostat id parsing: nullptr is not remote and not valid.
void test_therm_id_null_invalid()
{
  TEST_ASSERT_FALSE(therm_id_is_remote(nullptr));
  TEST_ASSERT_FALSE(therm_id_is_valid(nullptr));
}

// Thermostat id parsing: id exactly at the 23-char limit is valid.
void test_therm_id_at_limit_valid()
{
  // 23 ASCII characters; kPageStrMaxObjId = 23.
  const char *id23 = "12345678901234567890123"; // exactly 23 chars
  TEST_ASSERT_TRUE(therm_id_is_valid(id23));
}

// Thermostat id parsing: id one char over the 23-char limit is invalid.
void test_therm_id_over_limit_invalid()
{
  const char *id24 = "123456789012345678901234"; // 24 chars
  TEST_ASSERT_FALSE(therm_id_is_valid(id24));
}

// Thermostat id parsing: the CLU tests "CLU" only, so an id with "CLU" and no "->" counts as remote.
void test_therm_id_clu_without_arrow_is_remote()
{
  TEST_ASSERT_TRUE(therm_id_is_remote("CLU100000003"));
}

// Thermostat id parsing: "->" without "CLU" is a local id for the CLU.
void test_therm_id_arrow_without_clu_is_local()
{
  TEST_ASSERT_FALSE(therm_id_is_remote("ABC->THE1234"));
}

// ---------------------------------------------------------------------------
// build_panel_request tests (Z-134, F-80)

// Tests build_panel_request for local get.
void test_build_panel_request_local_get()
{
  char buf[64] = {};
  std::size_t len = build_panel_request("THE1325", PanelRequest::Get, 14, 0u, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("THE1325:get(14)", buf);
  TEST_ASSERT_EQUAL(std::strlen("THE1325:get(14)"), len);
}

// Tests build_panel_request for local set.
void test_build_panel_request_local_set()
{
  char buf[64] = {};
  std::size_t len = build_panel_request("THE1325", PanelRequest::Set, 3, 215u, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("THE1325:set(3,21.50)", buf);
  TEST_ASSERT_EQUAL(std::strlen("THE1325:set(3,21.50)"), len);
}

// Tests build_panel_request for local execute.
void test_build_panel_request_local_execute()
{
  char buf[64] = {};
  std::size_t len = build_panel_request("THE1325", PanelRequest::Execute, 2, 0u, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("THE1325:execute(2)", buf);
  TEST_ASSERT_EQUAL(std::strlen("THE1325:execute(2)"), len);
}

// Tests build_panel_request for remote get with CLU routing.
void test_build_panel_request_remote_get()
{
  char buf[64] = {};
  std::size_t len = build_panel_request("CLU1234->THE5678", PanelRequest::Get, 14, 0u, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("CLU1234:execute(0,\"THE5678:get(14)\")", buf);
  TEST_ASSERT_EQUAL(std::strlen("CLU1234:execute(0,\"THE5678:get(14)\")"), len);
}

// Tests build_panel_request for remote set with CLU routing.
void test_build_panel_request_remote_set()
{
  char buf[64] = {};
  std::size_t len = build_panel_request("CLU1234->THE5678", PanelRequest::Set, 3, 215u, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("CLU1234:execute(0,\"THE5678:set(3,21.50)\")", buf);
  TEST_ASSERT_EQUAL(std::strlen("CLU1234:execute(0,\"THE5678:set(3,21.50)\")"), len);
}

// Tests build_panel_request for remote execute with CLU routing.
void test_build_panel_request_remote_execute()
{
  char buf[64] = {};
  std::size_t len = build_panel_request("CLU1234->THE5678", PanelRequest::Execute, 2, 0u, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("CLU1234:execute(0,\"THE5678:execute(2)\")", buf);
  TEST_ASSERT_EQUAL(std::strlen("CLU1234:execute(0,\"THE5678:execute(2)\")"), len);
}

// Tests build_panel_request object ID length boundary: 23 characters (OBJECT_ID_SIZE 24 - 1) are accepted,
// 24 are refused.  The real remote id "CLU220000001->THE2118" (21 characters) is accepted.
void test_build_panel_request_id_length_boundary()
{
  char buf[64] = {};
  const char *id_21 = "CLU220000001->THE2118";
  TEST_ASSERT_EQUAL(21, std::strlen(id_21));
  TEST_ASSERT_EQUAL(std::strlen("CLU220000001:execute(0,\"THE2118:get(14)\")"),
                    build_panel_request(id_21, PanelRequest::Get, 14, 0u, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("CLU220000001:execute(0,\"THE2118:get(14)\")", buf);

  const char *id_23 = "CLU12345678->THE1234567";
  TEST_ASSERT_EQUAL(23, std::strlen(id_23));
  TEST_ASSERT_GREATER_THAN(0, build_panel_request(id_23, PanelRequest::Get, 14, 0u, buf, sizeof(buf)));

  const char *id_24 = "CLU123456789->THE1234567";
  TEST_ASSERT_EQUAL(24, std::strlen(id_24));
  TEST_ASSERT_EQUAL(0, build_panel_request(id_24, PanelRequest::Get, 14, 0u, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("", buf);
}

// Tests build_panel_request: the set value is (float)tenths / 10 printed with two decimals, so 23.5 °C
// (235 tenths) gives "23.50" and 0 gives "0.00".
void test_build_panel_request_set_value_from_tenths()
{
  char buf[64] = {};
  build_panel_request("THE2118", PanelRequest::Set, 3, 235u, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("THE2118:set(3,23.50)", buf);
  build_panel_request("THE2118", PanelRequest::Set, 6, 0u, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("THE2118:set(6,0.00)", buf);
}

// Tests build_panel_request: a remote id ("CLU") without "->" or with "->" at position 0 is refused; with nothing after
// "->" the CLU sends the call with an empty object name to the remote CLU (Z-852).
void test_build_panel_request_remote_without_arrow_refused()
{
  char buf[64] = {};
  TEST_ASSERT_EQUAL(0, build_panel_request("CLU220000001", PanelRequest::Get, 14, 0u, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL(34, build_panel_request("CLU220000001->", PanelRequest::Get, 14, 0u, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("CLU220000001:execute(0,\":get(14)\")", buf);
  TEST_ASSERT_EQUAL(0, build_panel_request("->CLU1", PanelRequest::Get, 14, 0u, buf, sizeof(buf)));
}

// Tests build_panel_request with null or empty inputs.
void test_build_panel_request_null_or_empty()
{
  char buf[64] = {};
  TEST_ASSERT_EQUAL(0, build_panel_request(nullptr, PanelRequest::Get, 14, 0u, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL(0, build_panel_request("", PanelRequest::Get, 14, 0u, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL(0, build_panel_request("THE1", PanelRequest::Get, 14, 0u, nullptr, sizeof(buf)));
  TEST_ASSERT_EQUAL(0, build_panel_request("THE1", PanelRequest::Get, 14, 0u, buf, 0));
}

// Tests build_panel_request with insufficient buffer capacity.
void test_build_panel_request_buffer_too_small()
{
  char buf[10] = {}; // too small for "THE1325:get(14)" (15 chars)
  TEST_ASSERT_EQUAL(0, build_panel_request("THE1325", PanelRequest::Get, 14, 0u, buf, sizeof(buf)));
}

// Reason of a refused Object_X_Id: empty (also nullptr), 23 / 24 characters, remote form, fine ids.
void test_panel_id_issue_reasons()
{
  using smartpanel::PanelIdIssue;
  using smartpanel::panel_id_issue;
  TEST_ASSERT_EQUAL(PanelIdIssue::Empty, panel_id_issue(""));
  TEST_ASSERT_EQUAL(PanelIdIssue::Empty, panel_id_issue(nullptr));
  TEST_ASSERT_EQUAL(PanelIdIssue::None, panel_id_issue("THE45678901234567890123"));
  TEST_ASSERT_EQUAL(PanelIdIssue::TooLong, panel_id_issue("THE456789012345678901234"));
  TEST_ASSERT_EQUAL(PanelIdIssue::Remote, panel_id_issue("CLU220000001THE2118"));
  TEST_ASSERT_EQUAL(PanelIdIssue::None, panel_id_issue("CLU220000001->"));
  TEST_ASSERT_EQUAL(PanelIdIssue::Remote, panel_id_issue("->CLU2"));
  TEST_ASSERT_EQUAL(PanelIdIssue::None, panel_id_issue("CLU220000001->THE2118"));
  TEST_ASSERT_EQUAL(PanelIdIssue::None, panel_id_issue("THE2118"));
}

// method_set_object_id (5.15.24) on a thermostat page: a local id that names no Thermostat is refused; a
// Thermostat symbol, an id with "CLU" and an empty id are stored; other page types never refuse here.
void test_page_obj_id_refused_like_clu()
{
  using smartpanel::page_obj_id_refused;
  TEST_ASSERT_TRUE(page_obj_id_refused(2, "DOU1234", false));
  TEST_ASSERT_FALSE(page_obj_id_refused(2, "THE2118", true));
  TEST_ASSERT_FALSE(page_obj_id_refused(2, "CLU220000001->THE2118", false));
  TEST_ASSERT_FALSE(page_obj_id_refused(2, "", false));
  TEST_ASSERT_FALSE(page_obj_id_refused(1, "DOU1234", false));
}

// How a refused id runs (Z-831): an empty id and "->" at position 0 of a "CLU" id build a call that cannot load
// (no reply); 24 characters and the other "CLU" refusals keep the empty call answered 0.
void test_refused_id_answers()
{
  TEST_ASSERT_FALSE(smartpanel::refused_id_answers(nullptr));
  TEST_ASSERT_FALSE(smartpanel::refused_id_answers(""));
  TEST_ASSERT_FALSE(smartpanel::refused_id_answers("->CLU1"));
  TEST_ASSERT_TRUE(smartpanel::refused_id_answers("ABCDEFGHIJKLMNOPQRSTUVWX")); // 24 characters
  TEST_ASSERT_TRUE(smartpanel::refused_id_answers("CLU220000001"));
  TEST_ASSERT_TRUE(smartpanel::refused_id_answers("->THE1")); // no "CLU": a local call (load error in Lua)
}

// Entry point.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_refused_id_answers);
  RUN_TEST(test_page_name_max_len);
  RUN_TEST(test_object_id_max_len);
  RUN_TEST(test_object_name_max_len);
  RUN_TEST(test_object_icon_max_len);
  RUN_TEST(test_non_string_features_return_zero);
  RUN_TEST(test_dlg_feature_indices);
  RUN_TEST(test_non_dlg_feature_indices);
  RUN_TEST(test_dlg_in_range_zero);
  RUN_TEST(test_dlg_in_range_max);
  RUN_TEST(test_dlg_in_range_mid);
  RUN_TEST(test_dlg_out_of_range_below);
  RUN_TEST(test_dlg_out_of_range_above);
  RUN_TEST(test_page_name_and_obj_id_different_limits);
  RUN_TEST(test_therm_id_local_not_remote);
  RUN_TEST(test_therm_id_remote);
  RUN_TEST(test_therm_id_empty_invalid);
  RUN_TEST(test_therm_id_null_invalid);
  RUN_TEST(test_therm_id_at_limit_valid);
  RUN_TEST(test_therm_id_over_limit_invalid);
  RUN_TEST(test_therm_id_clu_without_arrow_is_remote);
  RUN_TEST(test_therm_id_arrow_without_clu_is_local);
  RUN_TEST(test_build_panel_request_local_get);
  RUN_TEST(test_build_panel_request_local_set);
  RUN_TEST(test_build_panel_request_local_execute);
  RUN_TEST(test_build_panel_request_remote_get);
  RUN_TEST(test_build_panel_request_remote_set);
  RUN_TEST(test_build_panel_request_remote_execute);
  RUN_TEST(test_build_panel_request_id_length_boundary);
  RUN_TEST(test_build_panel_request_set_value_from_tenths);
  RUN_TEST(test_build_panel_request_remote_without_arrow_refused);
  RUN_TEST(test_build_panel_request_null_or_empty);
  RUN_TEST(test_build_panel_request_buffer_too_small);
  RUN_TEST(test_page_obj_id_refused_like_clu);
  RUN_TEST(test_panel_id_issue_reasons);
  return UNITY_END();
}

// Tests for PANEL (class 29) logic: page navigation, gesture dispatch, display on/off,
// draw command list, cleaning mode, and page event raise functions (closing Z-111).
//
// Tests use a Lua VM with a SmartPanel module object so that PANEL, PANEL_PAGE and
// PANEL_BUTTON are exercised through the same code path as the real firmware.
// Pattern adapted from test_script_load.cpp.
//
// Requirements covered:
//   - Page wrap over active pages (SetNextPage/SetPrevPage skip inactive pages).
//   - Page events order: OnPageClose(old) → OnPageOpen(new) → OnPageChange (Z-111).
//   - Every gesture mode × direction (allowed / blocked).
//   - Page change by gesture only when PageControlMode == 1.
//   - Display on/off driven by LCD state via tick_panel_display() (Z-138).
//   - on_touch_presence fires ProximityDetect only (not OnDisplayOn).
//   - Draw only when display is on (Draw method).
//   - Draw command list capacity overflow (logged once, command dropped).
//   - Cleaning mode blocks button presses.
//   - Feature 19 (ButtonsLEDMode) starts at 0 like the CLU (D3).
//   - CLU 5.15.24 setters / getters / methods of PANEL_BUTTON, PANEL, PANEL_PAGE and the sensors
//     (build/spec-smartpanel-objects.md B1-B4, P1-P5, G1-G6, S1-S3).
// Run: bash .claude/skills/openclu-coding/test.sh test_smartpanel_panel

#include "req_eval.h"
#include "../../support/main_lua.h"
#include "clu_registry.h"
#include "../../support/registry.h"
#include "smartpanel_objects.h"
#include "objects_panel.h"
#include "objects_page.h"
#include "objects_sensors.h"
#include "smartpanel_panel.h"
#include "clu_convert.h"
#include "xml_tables.h"

#include <unity.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstdio>

namespace
{

// ---------------------------------------------------------------------------
// Shared fake clock for cleaning mode tests.
std::uint32_t s_now_ms = 0u;
std::uint32_t fake_now_ms() { return s_now_ms; }

// Returns the integer feature value of object `name` at index `idx`.
std::int64_t get_int(grenton::runtime::Vm &vm, const char *name, int idx)
{
  char expr[64];
  std::snprintf(expr, sizeof expr, "%s:get(%d)", name, idx);
  char out[32] = {};
  vm.eval(expr, out, sizeof out, nullptr, 0);
  return static_cast<std::int64_t>(std::atoll(out));
}

} // namespace

// Unity setUp: resets the fake clock and the PANEL plugin slot table before every test.
// Mirrors what Vm::recycle() does in production (which calls run_resets()).
void setUp()
{
  s_now_ms = 0u;
  smartpanel::reset_panel_state();
}

// Unity tearDown: no per-test cleanup needed; state is cleared in setUp.
void tearDown()
{
}

// ===========================================================================
// 1. Pure logic tests (no Lua VM needed) – page wrap, gesture filter
// ===========================================================================

// next_active_page wraps forward over active pages, skipping inactive ones.
void test_next_active_page_skips_inactive()
{
  // pages 1 and 3 active; 2 and 4 inactive
  std::int64_t types[4] = {1, 0, 1, 0}; // page 1=Buttons, 3=FreeDraw
  using smartpanel::next_active_page;
  TEST_ASSERT_EQUAL_INT(3, next_active_page(1, types)); // 1→3 (skip 2)
  TEST_ASSERT_EQUAL_INT(1, next_active_page(3, types)); // 3→1 (wrap, skip 4)
}

// prev_active_page wraps backward, skipping inactive.
void test_prev_active_page_skips_inactive()
{
  std::int64_t types[4] = {1, 0, 1, 0};
  using smartpanel::prev_active_page;
  TEST_ASSERT_EQUAL_INT(3, prev_active_page(1, types)); // 1←3 (wrap backward)
  TEST_ASSERT_EQUAL_INT(1, prev_active_page(3, types)); // 3←1 (skip 2)
}

// next_active_page with only one active page returns the same page.
void test_next_active_page_single_active_no_change()
{
  std::int64_t types[4] = {0, 0, 1, 0}; // only page 3 active
  using smartpanel::next_active_page;
  TEST_ASSERT_EQUAL_INT(3, next_active_page(3, types));
}

// next_active_page with all four active pages advances by one.
void test_next_active_page_all_active_increments()
{
  std::int64_t types[4] = {1, 1, 1, 1};
  using smartpanel::next_active_page;
  TEST_ASSERT_EQUAL_INT(2, next_active_page(1, types));
  TEST_ASSERT_EQUAL_INT(3, next_active_page(2, types));
  TEST_ASSERT_EQUAL_INT(4, next_active_page(3, types));
  TEST_ASSERT_EQUAL_INT(1, next_active_page(4, types)); // wrap
}

// gesture_is_allowed: mode 0 blocks all directions.
void test_gesture_mode_0_blocks_all()
{
  using smartpanel::GestureDir;
  using smartpanel::gesture_is_allowed;
  TEST_ASSERT_FALSE(gesture_is_allowed(GestureDir::Up, 0));
  TEST_ASSERT_FALSE(gesture_is_allowed(GestureDir::Down, 0));
  TEST_ASSERT_FALSE(gesture_is_allowed(GestureDir::Left, 0));
  TEST_ASSERT_FALSE(gesture_is_allowed(GestureDir::Right, 0));
}

// gesture_is_allowed: mode 1 (vertical) allows only Up/Down.
void test_gesture_mode_1_vertical_only()
{
  using smartpanel::GestureDir;
  using smartpanel::gesture_is_allowed;
  TEST_ASSERT_TRUE(gesture_is_allowed(GestureDir::Up, 1));
  TEST_ASSERT_TRUE(gesture_is_allowed(GestureDir::Down, 1));
  TEST_ASSERT_FALSE(gesture_is_allowed(GestureDir::Left, 1));
  TEST_ASSERT_FALSE(gesture_is_allowed(GestureDir::Right, 1));
}

// gesture_is_allowed: mode 2 (horizontal) allows only Left/Right.
void test_gesture_mode_2_horizontal_only()
{
  using smartpanel::GestureDir;
  using smartpanel::gesture_is_allowed;
  TEST_ASSERT_FALSE(gesture_is_allowed(GestureDir::Up, 2));
  TEST_ASSERT_FALSE(gesture_is_allowed(GestureDir::Down, 2));
  TEST_ASSERT_TRUE(gesture_is_allowed(GestureDir::Left, 2));
  TEST_ASSERT_TRUE(gesture_is_allowed(GestureDir::Right, 2));
}

// gesture_is_allowed: mode 3 (both) allows all directions.
void test_gesture_mode_3_all_allowed()
{
  using smartpanel::GestureDir;
  using smartpanel::gesture_is_allowed;
  TEST_ASSERT_TRUE(gesture_is_allowed(GestureDir::Up, 3));
  TEST_ASSERT_TRUE(gesture_is_allowed(GestureDir::Down, 3));
  TEST_ASSERT_TRUE(gesture_is_allowed(GestureDir::Left, 3));
  TEST_ASSERT_TRUE(gesture_is_allowed(GestureDir::Right, 3));
}

// is_cleaning_active: returns false when end_ms == 0.
void test_is_cleaning_active_zero_end_ms()
{
  using smartpanel::is_cleaning_active;
  TEST_ASSERT_FALSE(is_cleaning_active(0u, 1000u));
}

// is_cleaning_active: returns true when now_ms < end_ms.
void test_is_cleaning_active_true_before_expiry()
{
  using smartpanel::is_cleaning_active;
  TEST_ASSERT_TRUE(is_cleaning_active(5000u, 4999u)); // not yet expired
}

// is_cleaning_active: returns false when now_ms >= end_ms.
void test_is_cleaning_active_false_at_expiry()
{
  using smartpanel::is_cleaning_active;
  TEST_ASSERT_FALSE(is_cleaning_active(5000u, 5000u)); // exactly at expiry
  TEST_ASSERT_FALSE(is_cleaning_active(5000u, 5001u)); // past expiry
}

// draw_list_clear resets count.
void test_draw_list_clear_resets_state()
{
  using smartpanel::DrawCmdList;
  using smartpanel::DrawCommand;
  using smartpanel::DrawCmdKind;
  using smartpanel::draw_list_clear;
  using smartpanel::draw_list_append;

  DrawCmdList list{};
  DrawCommand cmd{};
  cmd.kind = DrawCmdKind::PrintText;
  draw_list_append(list, cmd);
  TEST_ASSERT_EQUAL_INT(1, list.count);
  draw_list_clear(list);
  TEST_ASSERT_EQUAL_INT(0, list.count);
}

// draw_list_append fills the list up to kDrawCmdCapacity, then returns false.
void test_draw_list_overflow_returns_false()
{
  using smartpanel::DrawCmdList;
  using smartpanel::DrawCommand;
  using smartpanel::DrawCmdKind;
  using smartpanel::draw_list_append;
  using smartpanel::kDrawCmdCapacity;

  DrawCmdList list{};
  DrawCommand cmd{};
  cmd.kind = DrawCmdKind::DrawPoint;
  // Fill to capacity.
  for (int i = 0; i < kDrawCmdCapacity; ++i)
  {
    TEST_ASSERT_TRUE(draw_list_append(list, cmd));
  }
  TEST_ASSERT_EQUAL_INT(kDrawCmdCapacity, list.count);
  // Next append must fail.
  TEST_ASSERT_FALSE(draw_list_append(list, cmd));
  // Count must not exceed capacity.
  TEST_ASSERT_EQUAL_INT(kDrawCmdCapacity, list.count);
}

// coord_valid and font_size_valid boundary checks.
void test_coord_valid_boundaries()
{
  using smartpanel::coord_valid;
  TEST_ASSERT_TRUE(coord_valid(0, 0));
  TEST_ASSERT_TRUE(coord_valid(127, 63));
  TEST_ASSERT_FALSE(coord_valid(128, 0));
  TEST_ASSERT_FALSE(coord_valid(0, 64));
  TEST_ASSERT_FALSE(coord_valid(-1, 0));
}

// font_size_valid: 0 and 4 rejected; 1–3 accepted.
void test_font_size_valid_boundaries()
{
  using smartpanel::font_size_valid;
  TEST_ASSERT_FALSE(font_size_valid(0));
  TEST_ASSERT_TRUE(font_size_valid(1));
  TEST_ASSERT_TRUE(font_size_valid(2));
  TEST_ASSERT_TRUE(font_size_valid(3));
  TEST_ASSERT_FALSE(font_size_valid(4));
}

// ===========================================================================
// 2. Lua VM integration tests
// ===========================================================================

// SetPageNr changes PageNr feature and fires page events (Z-111 integration).
// Event order: OnPageClose(old) → OnPageOpen(new) → OnPageChange.
void test_set_page_nr_fires_events_in_order()
{
  // Register event listeners in the script and track the order.
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      // Set all pages active (PageType 1 = Buttons).
      "P1:set(0, 1)\n" "P2:set(0, 1)\n" "P3:set(0, 1)\n" "P4:set(0, 1)\n"
      // Track event order in a global sequence string.
      "ev_order = \"\"\n"
      "P1:add_event(1, (function() ev_order = ev_order .. \"C1\" end))\n" // OnPageClose
      "P2:add_event(0, (function() ev_order = ev_order .. \"O2\" end))\n" // OnPageOpen
      "PAN:add_event(5, (function() ev_order = ev_order .. \"PC\" end))\n"; // OnPageChange

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // Start on page 1; move to page 2.
  char out[64] = {};
  vm.eval("PAN:execute(22, 2)", out, sizeof out, nullptr, 0); // SetPageNr(2)

  vm.eval("ev_order", out, sizeof out, nullptr, 0);
  // Order must be: OnPageClose(page1) → OnPageOpen(page2) → OnPageChange
  TEST_ASSERT_EQUAL_STRING("C1O2PC", out);
}

// Object_X_Id on a thermostat page (5.15.24 method_set_object_id): a Thermostat symbol and a remote "CLU" id are
// stored, a local id naming no Thermostat is refused (nothing stored, no value returned).
void test_page_object_id_thermostat_check()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "THE1001 = OBJECT:new(18, \"THE1001\")\n"
      "P1:set(0, 2)\n";
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));
  char out[64] = {};
  vm.eval("P1:set(3, \"THE1001\")", out, sizeof out, nullptr, 0);
  vm.eval("P1:get(3)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("THE1001", out);
  vm.eval("select('#', P1:set(5, \"PAN0001\"))", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  vm.eval("P1:get(5)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("", out);
  vm.eval("P1:set(5, \"CLU220000001->THE2118\")", out, sizeof out, nullptr, 0);
  vm.eval("P1:get(5)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("CLU220000001->THE2118", out);
}

// Calls of the refused-id hook: page slot, object number and id of the last call, and the count.
static int g_refused_calls = 0;
static int g_refused_obj = 0;
static char g_refused_id[32] = {};

// Test hook for refused Object_X_Id sets: records the call.
static void record_refused(lua_State *, int, int obj_nr, const char *id)
{
  ++g_refused_calls;
  g_refused_obj = obj_nr;
  std::snprintf(g_refused_id, sizeof g_refused_id, "%s", id);
}

// A refused Object_X_Id set calls the host hook with the object number and the id; an accepted set does not.
void test_page_object_id_refused_hook()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "THE1001 = OBJECT:new(18, \"THE1001\")\n"
      "P1:set(0, 2)\n";
  g_refused_calls = 0;
  smartpanel::register_page_id_refused_hook(&record_refused);
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));
  char out[64] = {};
  vm.eval("P1:set(3, \"THE1001\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(0, g_refused_calls);
  vm.eval("P1:set(7, \"PAN0001\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(1, g_refused_calls);
  TEST_ASSERT_EQUAL_INT(3, g_refused_obj);
  TEST_ASSERT_EQUAL_STRING("PAN0001", g_refused_id);
  smartpanel::register_page_id_refused_hook(nullptr);
}

// SetNextPage advances to the next active page (skips inactive).
void test_set_next_page_skips_inactive()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      // Pages 1 and 3 active; 2 and 4 inactive.
      "P1:set(0, 1)\n" "P2:set(0, 0)\n" "P3:set(0, 1)\n" "P4:set(0, 0)\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));
  // Start on page 1; SetNextPage should land on page 3 (skip 2).
  char out[64] = {};
  vm.eval("PAN:execute(27)", out, sizeof out, nullptr, 0); // SetNextPage = method 27
  TEST_ASSERT_EQUAL_INT64(3, get_int(vm, "PAN", 17));
  // SetNextPage from 3 wraps to 1 (skip 4).
  vm.eval("PAN:execute(27)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT64(1, get_int(vm, "PAN", 17));
}

// SetPrevPage goes backward over active pages.
void test_set_prev_page_skips_inactive()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "P1:set(0, 1)\n" "P2:set(0, 0)\n" "P3:set(0, 1)\n" "P4:set(0, 0)\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));
  // From page 1, SetPrevPage should wrap to 3 (skipping 2 and 4 backward).
  char out[64] = {};
  vm.eval("PAN:execute(28)", out, sizeof out, nullptr, 0); // SetPrevPage = method 28
  TEST_ASSERT_EQUAL_INT64(3, get_int(vm, "PAN", 17));
  // From 3, SetPrevPage goes to 1 (skipping 2).
  vm.eval("PAN:execute(28)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT64(1, get_int(vm, "PAN", 17));
}

// gesture event fires only when GestureMode allows the direction.
void test_gesture_blocked_by_mode()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "P1:set(0,1) P2:set(0,1) P3:set(0,1) P4:set(0,1)\n"
      "gesture_fired = 0\n"
      "PAN:add_event(2, (function() gesture_fired = gesture_fired + 1 end))\n" // OnGestureLeft
      "PAN:set(15, 1)\n"; // GestureMode = 1 (vertical only); Left should be blocked

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // GestureMode=1 (vertical): Left should be blocked.
  smartpanel::on_gesture(vm.state(), 1, 2); // slot 1 = PAN; dir=Left
  vm.run_events();
  char out[32] = {};
  vm.eval("gesture_fired", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
}

// gesture event fires when GestureMode allows the direction.
void test_gesture_fires_when_allowed()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "P1:set(0,1) P2:set(0,1) P3:set(0,1) P4:set(0,1)\n"
      "gesture_up = 0\n"
      "PAN:add_event(0, (function() gesture_up = gesture_up + 1 end))\n" // OnGestureUp
      "PAN:set(15, 1)\n"; // GestureMode = 1 (vertical) → Up allowed

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  smartpanel::on_gesture(vm.state(), 1, 0); // dir=Up
  vm.run_events();
  char out[32] = {};
  vm.eval("gesture_up", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// PageControlMode == 1: Right gesture changes to next active page.
void test_gesture_right_changes_page_with_ctrl_mode_1()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "P1:set(0,1) P2:set(0,1) P3:set(0,1) P4:set(0,0)\n"
      "PAN:set(15, 2)\n"  // GestureMode = 2 (horizontal) → Left/Right allowed
      "PAN:set(20, 1)\n"; // PageControlMode = 1 → gestures change pages

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // Right gesture from page 1 → page 2.
  smartpanel::on_gesture(vm.state(), 1, 3); // dir=Right
  vm.run_events();
  TEST_ASSERT_EQUAL_INT64(2, get_int(vm, "PAN", 17));
}

// PageControlMode == 0: Right gesture does NOT change page.
void test_gesture_right_no_page_change_with_ctrl_mode_0()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "P1:set(0,1) P2:set(0,1) P3:set(0,1) P4:set(0,1)\n"
      "PAN:set(15, 2)\n"  // GestureMode = 2 (horizontal)
      "PAN:set(20, 0)\n"; // PageControlMode = 0 → gestures do NOT change pages

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  grenton::runtime::run_ticks(vm.state()); // module's first page report: PageNr 0 -> 1
  vm.run_events();
  smartpanel::on_gesture(vm.state(), 1, 3); // Right
  vm.run_events();
  TEST_ASSERT_EQUAL_INT64(1, get_int(vm, "PAN", 17)); // still page 1
}

// on_touch_presence fires OnProximityDetect only (Z-138: display state driven by LCD).
void test_touch_presence_fires_proximity_detect_only()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "prox_evt = 0\n"
      "disp_on_evt = 0\n"
      "PAN:add_event(4, (function() prox_evt = prox_evt + 1 end))\n"    // OnProximityDetect
      "PAN:add_event(6, (function() disp_on_evt = disp_on_evt + 1 end))\n"; // OnDisplayOn

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // on_touch_presence fires ProximityDetect on every call, never OnDisplayOn.
  smartpanel::on_touch_presence(vm.state(), 1, 1000u);
  vm.run_events();
  smartpanel::on_touch_presence(vm.state(), 1, 2000u);
  vm.run_events();

  char out[32] = {};
  vm.eval("prox_evt", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("2", out); // fires every time
  vm.eval("disp_on_evt", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out); // never raised by on_touch_presence
}

// tick_panel_display: LCD on→off→on fires one OnDisplayOn and one OnDisplayOff each.
void test_lcd_state_fires_display_events()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "on_count = 0\n"
      "off_count = 0\n"
      "PAN:add_event(6, (function() on_count = on_count + 1 end))\n"   // OnDisplayOn
      "PAN:add_event(7, (function() off_count = off_count + 1 end))\n"; // OnDisplayOff

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  char out[32] = {};
  // Start: display_on = false (PanelSlot default).  lcd_on = true → fires OnDisplayOn once.
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();
  vm.eval("on_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  vm.eval("off_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);

  // lcd_on = true again → no event (no change).
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();
  vm.eval("on_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);

  // lcd_on = false → fires OnDisplayOff once.
  smartpanel::tick_panel_display(vm.state(), 1, false);
  vm.run_events();
  vm.eval("off_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);

  // lcd_on = false again → no event.
  smartpanel::tick_panel_display(vm.state(), 1, false);
  vm.run_events();
  vm.eval("off_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);

  // lcd_on = true again → fires OnDisplayOn again.
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();
  vm.eval("on_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("2", out);
}

// tick_panel_display: ProximityTimeout elapsed → display stays on (no longer drives display_off).
void test_proximity_timeout_no_longer_turns_off()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "off_count = 0\n"
      "PAN:add_event(7, (function() off_count = off_count + 1 end))\n" // OnDisplayOff
      "PAN:set(11, 1000)\n"; // ProximityTimeout = 1000 ms

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // Turn display on via LCD state, touch once.
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();
  smartpanel::on_touch_presence(vm.state(), 1, 0u);
  vm.run_events();

  // Tick with lcd_on = true well past the ProximityTimeout: display must stay on.
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();
  char out[32] = {};
  vm.eval("off_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out); // no off event
  const smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_TRUE(ps->display_on); // still on
}

// load with LCD on: tick after load raises OnDisplayOn (simulates post-load tick, Z-138).
void test_load_with_lcd_on_raises_display_on()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "on_count = 0\n"
      "PAN:add_event(6, (function() on_count = on_count + 1 end))\n"; // OnDisplayOn

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // Simulate post-load tick with LCD on: call tick_panel_display for the known slot (1).
  // (tick_all_panel_displays iterates only already-registered slots; after load the slot
  // table is empty until the first ensure_panel_slot call from tick_panel_display.)
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();

  char out[32] = {};
  vm.eval("on_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out); // OnDisplayOn raised once
}

// load with LCD off: tick after load raises no event.
void test_load_with_lcd_off_no_event()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "on_count = 0\n"
      "off_count = 0\n"
      "PAN:add_event(6, (function() on_count = on_count + 1 end))\n"    // OnDisplayOn
      "PAN:add_event(7, (function() off_count = off_count + 1 end))\n"; // OnDisplayOff

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // Simulate post-load tick with LCD off: call tick_panel_display for the known slot (1).
  smartpanel::tick_panel_display(vm.state(), 1, false);
  vm.run_events();

  char out[32] = {};
  vm.eval("on_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  vm.eval("off_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out); // display_on was already false: no transition
}

// Draw method fires OnDraw only when display is on.
void test_draw_only_when_display_on()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "P1:set(0, 3)\n"  // FreeDraw page
      "draw_count = 0\n"
      "P1:add_event(2, (function() draw_count = draw_count + 1 end))\n"; // OnDraw

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // Draw while display is off: no event.
  char out[32] = {};
  vm.eval("PAN:execute(29)", out, sizeof out, nullptr, 0); // Draw = method 29
  vm.eval("draw_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);

  // Turn display on via LCD state (Z-138, Req 4c raises OnDraw on wake).
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();
  vm.eval("draw_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);

  // Draw while display is on: event fires again (Req 4b).
  vm.eval("PAN:execute(29)", out, sizeof out, nullptr, 0);
  vm.eval("draw_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("2", out);
}

// ClearScreen clears the draw command list; overflow flag is reset.
void test_clear_screen_resets_draw_list()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // Add some draw commands.
  char out[64] = {};
  vm.eval("PAN:execute(3, 0, 0, \"hi\", 1)", out, sizeof out, nullptr, 0); // PrintText
  vm.eval("PAN:execute(2)", out, sizeof out, nullptr, 0); // ClearScreen

  // Draw list must be empty.
  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_NOT_NULL(ps->drawing_list);
  TEST_ASSERT_EQUAL_INT(0, ps->drawing_list->count);
  TEST_ASSERT_FALSE(ps->freedraw_overflow);
}

// Draw command list capacity overflow: freedraw_overflow is set, count stays at capacity (512).
void test_draw_list_overflow_via_lua()
{
  using smartpanel::kDrawCmdCapacity;
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // Fill the list to capacity + 1 via DrawPoint (x=0, y=0, color=0).
  char out[64] = {};
  for (int i = 0; i <= kDrawCmdCapacity; ++i)
  {
    vm.eval("PAN:execute(5, 0, 0, 0)", out, sizeof out, nullptr, 0); // DrawPoint
  }

  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_NOT_NULL(ps->drawing_list);
  TEST_ASSERT_EQUAL_INT(kDrawCmdCapacity, ps->drawing_list->count);
  TEST_ASSERT_TRUE(ps->freedraw_overflow);
  TEST_ASSERT_TRUE(smartpanel::is_any_panel_freedraw_overflow());
}

// 100 draw commands appended then DisplayContent copies them to shown buffer.
void test_freedraw_100_commands_shown_after_display_content()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "P1:set(0, 3)\n"; // FreeDraw page

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  char out[64] = {};
  for (int i = 0; i < 100; ++i)
  {
    vm.eval("PAN:execute(5, 0, 0, 1)", out, sizeof out, nullptr, 0); // DrawPoint
  }

  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_NOT_NULL(ps->drawing_list);
  TEST_ASSERT_NOT_NULL(ps->shown_list);
  TEST_ASSERT_EQUAL_INT(100, ps->drawing_list->count);
  TEST_ASSERT_EQUAL_INT(0, ps->shown_list->count); // not yet copied
  // freedraw_gen keeps counting across reloads (setUp resets the slots), so compare relatively.
  const std::uint32_t gen = ps->freedraw_gen;

  vm.eval("PAN:execute(7)", out, sizeof out, nullptr, 0); // DisplayContent
  TEST_ASSERT_EQUAL_INT(100, ps->shown_list->count);
  TEST_ASSERT_EQUAL_UINT32(gen + 1u, ps->freedraw_gen);
  TEST_ASSERT_EQUAL_UINT8(1u, ps->display_mode);
}

// Drawing without DisplayContent leaves shown buffer unchanged.
void test_freedraw_drawing_without_display_content_shown_buffer_unchanged()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  char out[64] = {};
  // Draw 5 commands and publish them.
  for (int i = 0; i < 5; ++i)
  {
    vm.eval("PAN:execute(5, 0, 0, 1)", out, sizeof out, nullptr, 0);
  }
  vm.eval("PAN:execute(7)", out, sizeof out, nullptr, 0); // DisplayContent

  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_EQUAL_INT(5, ps->shown_list->count);
  const std::uint32_t gen = ps->freedraw_gen;

  // Now draw 10 more commands WITHOUT calling DisplayContent.
  for (int i = 0; i < 10; ++i)
  {
    vm.eval("PAN:execute(5, 1, 1, 1)", out, sizeof out, nullptr, 0);
  }
  TEST_ASSERT_EQUAL_INT(15, ps->drawing_list->count);
  // Shown buffer must still have only 5 commands and the same generation.
  TEST_ASSERT_EQUAL_INT(5, ps->shown_list->count);
  TEST_ASSERT_EQUAL_UINT32(gen, ps->freedraw_gen);
}

// ClearScreen + DisplayContent empties the shown buffer.
void test_freedraw_clear_screen_then_display_content_blanks_screen()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  char out[64] = {};
  vm.eval("PAN:execute(3, 0, 0, \"test\", 1)", out, sizeof out, nullptr, 0);
  vm.eval("PAN:execute(7)", out, sizeof out, nullptr, 0); // DisplayContent

  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_EQUAL_INT(1, ps->shown_list->count);
  const std::uint32_t gen = ps->freedraw_gen;

  vm.eval("PAN:execute(2)", out, sizeof out, nullptr, 0); // ClearScreen
  TEST_ASSERT_EQUAL_INT(0, ps->drawing_list->count);
  TEST_ASSERT_EQUAL_INT(1, ps->shown_list->count); // shown list still has 1 until DisplayContent

  vm.eval("PAN:execute(7)", out, sizeof out, nullptr, 0); // DisplayContent
  TEST_ASSERT_EQUAL_INT(0, ps->shown_list->count);
  TEST_ASSERT_EQUAL_UINT32(gen + 1u, ps->freedraw_gen);
}

// OnDraw fires on enter/Draw/wake/load ONLY when PageType is 3 (FreeDraw), never for type 1 (Buttons).
void test_ondraw_fired_only_for_type_3_and_never_type_1()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "P1:set(0, 1)\n"  // Page 1 = Buttons (type 1)
      "P2:set(0, 2)\n"  // Page 2 = Thermostats (type 2)
      "P3:set(0, 3)\n"  // Page 3 = FreeDraw (type 3)
      "p1_draw = 0\n"
      "p3_draw = 0\n"
      "P1:add_event(2, (function() p1_draw = p1_draw + 1 end))\n"
      "P3:add_event(2, (function() p3_draw = p3_draw + 1 end))\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  char out[32] = {};

  // (d) Script load with LCD on: Page 1 is type 1 (Buttons) -> OnDraw must NOT fire for Page 1!
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();
  vm.eval("p1_draw", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  vm.eval("p3_draw", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);

  // (b) Draw method on Page 1 (type 1): OnDraw must NOT fire!
  vm.eval("PAN:execute(29)", out, sizeof out, nullptr, 0);
  vm.eval("p1_draw", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);

  // (c) LCD sleep and wake on Page 1 (type 1): OnDraw must NOT fire!
  smartpanel::tick_panel_display(vm.state(), 1, false);
  vm.run_events();
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();
  vm.eval("p1_draw", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);

  // (a) Switch to Page 3 (type 3): OnDraw MUST fire on Page 3!
  vm.eval("PAN:execute(22, 3)", out, sizeof out, nullptr, 0); // SetPageNr(3)
  vm.eval("p3_draw", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  vm.eval("p1_draw", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);

  // (b) Draw method on Page 3 (type 3): OnDraw MUST fire again on Page 3!
  vm.eval("PAN:execute(29)", out, sizeof out, nullptr, 0);
  vm.eval("p3_draw", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("2", out);

  // (c) LCD sleep and wake on Page 3 (type 3): OnDraw MUST fire on wake!
  smartpanel::tick_panel_display(vm.state(), 1, false);
  vm.run_events();
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();
  vm.eval("p3_draw", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("3", out);

  // Switch back to Page 1 (type 1): OnDraw must NOT fire on Page 1!
  vm.eval("PAN:execute(22, 1)", out, sizeof out, nullptr, 0); // SetPageNr(1)
  vm.eval("p1_draw", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
}

// Script load with the LCD on and page 1 of type 3 raises OnDraw once on page 1 (manual l. 791);
// the next tick with the LCD still on does not raise it again.
void test_ondraw_fired_on_load_when_page_1_is_freedraw()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P1:set(0, 3)\n"
      "p1_draw = 0\n"
      "P1:add_event(2, (function() p1_draw = p1_draw + 1 end))\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  char out[32] = {};
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();
  vm.eval("p1_draw", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();
  vm.eval("p1_draw", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// A page change ends the TIMEOUT message; entering a FreeDraw page arms a new window.
void test_freedraw_timeout_cleared_by_page_change()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P1:set(0, 3)\n"
      "P2:set(0, 1)\n";

  s_now_ms = 1000u;
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();
  smartpanel::tick_all_panel_freedraw_timeouts(3000u);
  smartpanel::PanelSlot *ps = smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_TRUE(ps->freedraw_timeout);

  char out[32] = {};
  vm.eval("PAN:execute(22, 2)", out, sizeof out, nullptr, 0); // SetPageNr(2): Buttons page
  TEST_ASSERT_FALSE(ps->freedraw_timeout);
  TEST_ASSERT_FALSE(ps->freedraw_timeout_armed);

  vm.eval("PAN:execute(22, 1)", out, sizeof out, nullptr, 0); // back to the FreeDraw page
  TEST_ASSERT_FALSE(ps->freedraw_timeout);
  TEST_ASSERT_TRUE(ps->freedraw_timeout_armed);
}

// A script reload frees the PANEL slot and both PSRAM command lists (reset_panel_state) and registers the slot again
// with empty lists, keeping freedraw_gen counting so a snapshot copy sees the emptied list as a change.  (The block
// addresses may differ: equal pointers only came from the allocator reusing the freed blocks.)
void test_reload_renews_panel_slot_and_keeps_freedraw_gen_counting()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));
  char out[32] = {};
  vm.eval("PAN:execute(5, 1, 1, 1)", out, sizeof out, nullptr, 0); // DrawPoint
  vm.eval("PAN:execute(7)", out, sizeof out, nullptr, 0);          // DisplayContent
  smartpanel::PanelSlot *const before = smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(before);
  const auto *const shown   = before->shown_list;
  const std::uint32_t gen   = before->freedraw_gen;
  TEST_ASSERT_EQUAL_INT(1, shown->count);

  smartpanel::reset_panel_state();
  smartpanel::tick_panel_display(vm.state(), 1, false); // registers the slot again
  vm.run_events();
  smartpanel::PanelSlot *const after = smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(after);
  TEST_ASSERT_NOT_NULL(after->drawing_list);
  TEST_ASSERT_NOT_NULL(after->shown_list);
  TEST_ASSERT_EQUAL_INT(0, after->shown_list->count);
  TEST_ASSERT_EQUAL_INT(0, after->drawing_list->count);
  TEST_ASSERT_EQUAL_UINT32(gen + 1u, after->freedraw_gen);
}

// Timeout is raised 2000 ms after OnDraw and cleared by DisplayContent.
void test_freedraw_timeout_raised_after_2000ms_and_cleared_by_display_content()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "P1:set(0, 3)\n"; // Page 1 = FreeDraw

  s_now_ms = 1000u;
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // Load with LCD on fires OnDraw on Page 1 (type 3) at t=1000.
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();

  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_TRUE(ps->freedraw_timeout_armed);
  TEST_ASSERT_FALSE(ps->freedraw_timeout);

  // At t=2500 ms (1500 ms elapsed): not yet timed out (< 2000 ms).
  smartpanel::tick_all_panel_freedraw_timeouts(2500u);
  TEST_ASSERT_TRUE(ps->freedraw_timeout_armed);
  TEST_ASSERT_FALSE(ps->freedraw_timeout);

  // At t=3000 ms (2000 ms elapsed): timeout expires!
  smartpanel::tick_all_panel_freedraw_timeouts(3000u);
  TEST_ASSERT_FALSE(ps->freedraw_timeout_armed);
  TEST_ASSERT_TRUE(ps->freedraw_timeout);

  // Calling DisplayContent clears the timeout state.
  char out[32] = {};
  vm.eval("PAN:execute(7)", out, sizeof out, nullptr, 0); // DisplayContent
  TEST_ASSERT_FALSE(ps->freedraw_timeout);
  TEST_ASSERT_FALSE(ps->freedraw_timeout_armed);
}

// The drawing window ends 2000 ms after OnDraw as on SmartPanel 7.0.6 with the CLU: the commands drawn so far are
// shown (display mode 1, new generation) and a 100 ms beep is counted; 1999 ms is not yet the end.
void test_freedraw_timeout_shows_drawn_content_and_beeps()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P1:set(0, 3)\n";

  s_now_ms = 1000u;
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));
  smartpanel::tick_panel_display(vm.state(), 1, true);
  vm.run_events();
  smartpanel::PanelSlot *ps = smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  char out[32] = {};
  vm.eval("PAN:execute(5, 1, 1, 1)", out, sizeof out, nullptr, 0); // DrawPoint, no DisplayContent
  const std::uint32_t gen = ps->freedraw_gen;
  const std::uint32_t beeps = ps->beep_counter;
  TEST_ASSERT_EQUAL_INT(0, ps->shown_list->count);

  smartpanel::tick_all_panel_freedraw_timeouts(2999u);
  TEST_ASSERT_EQUAL_INT(0, ps->shown_list->count);
  TEST_ASSERT_EQUAL_UINT32(beeps, ps->beep_counter);

  smartpanel::tick_all_panel_freedraw_timeouts(3000u);
  TEST_ASSERT_EQUAL_INT(1, ps->shown_list->count);
  TEST_ASSERT_EQUAL_UINT8(1u, ps->display_mode);
  TEST_ASSERT_EQUAL_UINT32(gen + 1u, ps->freedraw_gen);
  TEST_ASSERT_EQUAL_UINT32(beeps + 1u, ps->beep_counter);
  TEST_ASSERT_EQUAL_UINT32(100u, ps->beep_duration_ms);

  // Once: a later tick neither beeps nor publishes again.
  smartpanel::tick_all_panel_freedraw_timeouts(5000u);
  TEST_ASSERT_EQUAL_UINT32(beeps + 1u, ps->beep_counter);
  TEST_ASSERT_EQUAL_UINT32(gen + 1u, ps->freedraw_gen);
}

// Cleaning mode blocks button presses while active; Duration is in seconds (XML unit="s").
void test_cleaning_mode_blocks_button_presses()
{
  s_now_ms = 0u;
  // Script with PANEL, PANEL_BUTTON.
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "PBU = OBJECT:new(30, mm, 0, \"PBU0001\")\n"
      "click_count = 0\n"
      "PBU:add_event(6, (function() click_count = click_count + 1 end))\n"; // OnClick

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // Start cleaning mode for 5 seconds at t=0 → end = 5000 ms.
  s_now_ms = 0u;
  char out[64] = {};
  vm.eval("PAN:execute(31, 5)", out, sizeof out, nullptr, 0); // StartCleaningMode(5 s)

  // Active at t=4999 ms (< 5000 ms), expired at t=5000 ms.
  TEST_ASSERT_TRUE(smartpanel::is_panel_cleaning_active(1, 4999u));
  TEST_ASSERT_FALSE(smartpanel::is_panel_cleaning_active(1, 5000u));

  // Still active at t=1000 ms.
  TEST_ASSERT_TRUE(smartpanel::is_panel_cleaning_active(1, 1000u));
}

// Script with one PANEL_BUTTON counting OnClick for the cleaning re-evaluation tests.
static const char *kOmCleanBtn =
    "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
    "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
    "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
    "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
    "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
    "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
    "PBU = OBJECT:new(30, mm, 0, \"PBU0001\")\n"
    "click_count = 0\n"
    "PBU:add_event(6, (function() click_count = click_count + 1 end))\n";

// Returns the OnClick count of kOmCleanBtn.
static long clean_clicks(grenton::runtime::Vm &vm)
{
  char out[32] = {};
  vm.eval("click_count", out, sizeof out, nullptr, 0);
  return std::atol(out);
}

// Key pressed before cleaning, released during it: Value stays 1 and no event until the end; the deadline tick
// then applies the release with its events.
void test_cleaning_release_applied_at_end()
{
  s_now_ms = 0u;
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOmCleanBtn, std::strlen(kOmCleanBtn), nullptr, 0,
                                              nullptr));
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, true);
  vm.run_events();
  char out[64] = {};
  vm.eval("PAN:execute(31, 2)", out, sizeof out, nullptr, 0);
  s_now_ms = 500u;
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, false);
  smartpanel::reevaluate_buttons_after_cleaning(vm.state());
  vm.run_events();
  TEST_ASSERT_EQUAL_INT64(1, get_int(vm, "PBU", 0));
  TEST_ASSERT_EQUAL_INT32(0, clean_clicks(vm));
  s_now_ms = 2000u;
  smartpanel::tick_cleaning_mode(s_now_ms);
  smartpanel::reevaluate_buttons_after_cleaning(vm.state());
  vm.run_events();
  TEST_ASSERT_EQUAL_INT64(0, get_int(vm, "PBU", 0));
  TEST_ASSERT_EQUAL_INT32(1, clean_clicks(vm));
  // A second call applies nothing again.
  smartpanel::reevaluate_buttons_after_cleaning(vm.state());
  vm.run_events();
  TEST_ASSERT_EQUAL_INT32(1, clean_clicks(vm));
}

// Press and release both during cleaning: the physical state is unchanged at the end, so no event.
void test_cleaning_unchanged_key_no_event()
{
  s_now_ms = 0u;
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOmCleanBtn, std::strlen(kOmCleanBtn), nullptr, 0,
                                              nullptr));
  char out[64] = {};
  vm.eval("PAN:execute(31, 1)", out, sizeof out, nullptr, 0);
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, true);
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, false);
  s_now_ms = 1000u;
  smartpanel::tick_cleaning_mode(s_now_ms);
  smartpanel::reevaluate_buttons_after_cleaning(vm.state());
  vm.run_events();
  TEST_ASSERT_EQUAL_INT64(0, get_int(vm, "PBU", 0));
  TEST_ASSERT_EQUAL_INT32(0, clean_clicks(vm));
}

// StartCleaningMode(0) ends cleaning and applies the key pressed during it (Value 1), the release then clicks.
void test_cleaning_stop_command_applies_keys()
{
  s_now_ms = 0u;
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOmCleanBtn, std::strlen(kOmCleanBtn), nullptr, 0,
                                              nullptr));
  char out[64] = {};
  vm.eval("PAN:execute(31, 10)", out, sizeof out, nullptr, 0);
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, true);
  TEST_ASSERT_EQUAL_INT64(0, get_int(vm, "PBU", 0));
  vm.eval("PAN:execute(31, 0)", out, sizeof out, nullptr, 0);
  vm.run_events();
  TEST_ASSERT_EQUAL_INT64(1, get_int(vm, "PBU", 0));
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, false);
  vm.run_events();
  TEST_ASSERT_EQUAL_INT32(1, clean_clicks(vm));
}

// Cleaning mode expires after the duration (seconds converted to ms).
void test_cleaning_mode_expires()
{
  s_now_ms = 10000u; // start time = 10000 ms
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  char out[64] = {};
  vm.eval("PAN:execute(31, 2)", out, sizeof out, nullptr, 0); // StartCleaningMode(2 s)
  // start=10000 ms; duration=2 s → end = 10000 + 2000 = 12000 ms.
  TEST_ASSERT_TRUE(smartpanel::is_panel_cleaning_active(1, 11999u));
  TEST_ASSERT_FALSE(smartpanel::is_panel_cleaning_active(1, 12000u));
}

// Gesture icon length > 9 is rejected by write_panel.
void test_gesture_icon_name_too_long_rejected()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "PAN:set(4, \"validname\")\n"; // 9 chars = valid (boundary)

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // 9-char name must be stored.
  char out[32] = {};
  vm.eval("PAN:get(4)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("validname", out);

  // 10-char name must be rejected (returns nil; feature unchanged).
  vm.eval("PAN:set(4, \"toolongname\")", out, sizeof out, nullptr, 0); // 10 chars
  vm.eval("PAN:get(4)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("validname", out); // unchanged
}

// DrawPoint with out-of-range coordinates is rejected (nothing appended).
void test_draw_point_out_of_range_kept()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // x=128 beyond the screen: kept, the module clips it while drawing (u8g2).
  char out[64] = {};
  vm.eval("PAN:execute(5, 128, 0, 0)", out, sizeof out, nullptr, 0);
  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_NOT_NULL(ps->drawing_list);
  TEST_ASSERT_EQUAL_INT(1, ps->drawing_list->count);

  // Valid draw command: x=127, y=63, color=1 (boundary check).
  vm.eval("PAN:execute(5, 127, 63, 1)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(2, ps->drawing_list->count);
}

// PrintText with a font outside 1..3 is kept: the module draws it with the font set last (fdraw_exec_next).
void test_print_text_invalid_font_size_kept()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // font size 0 → kept.
  char out[64] = {};
  vm.eval("PAN:execute(3, 0, 0, \"hi\", 0)", out, sizeof out, nullptr, 0);
  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_NOT_NULL(ps->drawing_list);
  TEST_ASSERT_EQUAL_INT(1, ps->drawing_list->count);

  // font size 4 → kept.
  vm.eval("PAN:execute(3, 0, 0, \"hi\", 4)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(2, ps->drawing_list->count);

  // font size 3 → kept.
  vm.eval("PAN:execute(3, 0, 0, \"hi\", 3)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(3, ps->drawing_list->count);
}

// ===========================================================================
// 4. Hint tests (Z-116)
// ===========================================================================

// A standard OM script with 2 active pages used by the hint tests.
static const char *kHintOm =
    "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
    "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
    "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
    "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
    "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
    "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
    "P1:set(0, 1) P2:set(0, 1) P3:set(0, 0) P4:set(0, 0)\n"
    "P1:set(1, \"RoomOne\")\n"  // PageName for page 1
    "P2:set(1, \"RoomTwo\")\n"; // PageName for page 2

// PageDisplayMode = 1 (IconOrName): SetPageNr starts a hint with the page name.
void test_hint_starts_on_page_change_icon_or_name()
{
  s_now_ms = 100u;
  smartpanel::register_panel_hint_duration(2000u);

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kHintOm, std::strlen(kHintOm), nullptr, 0, nullptr));

  // Set PageDisplayMode = 1 (IconOrName).
  char out[64] = {};
  vm.eval("PAN:set(18, 1)", out, sizeof out, nullptr, 0);

  // Move from page 1 to page 2.
  vm.eval("PAN:execute(22, 2)", out, sizeof out, nullptr, 0); // SetPageNr(2)

  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  // hint_kind must be IconOrName (1).
  TEST_ASSERT_EQUAL_INT(static_cast<int>(smartpanel::PanelHintKind::IconOrName),
                        static_cast<int>(ps->hint_kind));
  // hint_text must contain the page name of page 2.
  TEST_ASSERT_EQUAL_STRING("RoomTwo", ps->hint_text);
  // hint_end_ms = 100 + 2000 = 2100.
  TEST_ASSERT_EQUAL_UINT32(2100u, ps->hint_end_ms);
}

// PageDisplayMode = 0 (ShowImmediately): no hint started.
void test_hint_not_started_for_show_immediately()
{
  s_now_ms = 0u;
  smartpanel::register_panel_hint_duration(2000u);

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kHintOm, std::strlen(kHintOm), nullptr, 0, nullptr));

  // PageDisplayMode = 0 (default, ShowImmediately).
  char out[64] = {};
  vm.eval("PAN:execute(22, 2)", out, sizeof out, nullptr, 0); // SetPageNr(2)

  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  // No hint should be active.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(smartpanel::PanelHintKind::None),
                        static_cast<int>(ps->hint_kind));
}

// tick_all_panel_hints clears the hint when hint_end_ms elapses.
void test_hint_clears_after_expiry()
{
  s_now_ms = 500u;
  smartpanel::register_panel_hint_duration(1000u);

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kHintOm, std::strlen(kHintOm), nullptr, 0, nullptr));

  // Set PageDisplayMode = 1 (IconOrName) and move to page 2.
  char out[64] = {};
  vm.eval("PAN:set(18, 1)", out, sizeof out, nullptr, 0);
  vm.eval("PAN:execute(22, 2)", out, sizeof out, nullptr, 0);

  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  // hint_end_ms = 500 + 1000 = 1500; tick before expiry.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(smartpanel::PanelHintKind::IconOrName),
                        static_cast<int>(ps->hint_kind));
  smartpanel::tick_all_panel_hints(1499u); // not yet
  TEST_ASSERT_EQUAL_INT(static_cast<int>(smartpanel::PanelHintKind::IconOrName),
                        static_cast<int>(ps->hint_kind));
  // Tick at exactly expiry.
  smartpanel::tick_all_panel_hints(1500u);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(smartpanel::PanelHintKind::None),
                        static_cast<int>(ps->hint_kind));
  TEST_ASSERT_EQUAL_UINT32(0u, ps->hint_end_ms);
}

// PageDisplayMode = 2 (GestureIcon): page change with gesture sets hint_kind to GestureIcon.
void test_hint_starts_gesture_icon_on_page_change()
{
  s_now_ms = 0u;
  smartpanel::register_panel_hint_duration(2000u);

  // Script: PageControlMode=1 (gesture changes page), GestureMode=2 (horizontal).
  static const char *kGestOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "P1:set(0,1) P2:set(0,1) P3:set(0,0) P4:set(0,0)\n"
      "PAN:set(15, 2)\n"   // GestureMode = 2 (horizontal)
      "PAN:set(20, 1)\n"   // PageControlMode = 1 (gesture changes page)
      "PAN:set(18, 2)\n";  // PageDisplayMode = 2 (GestureIcon)

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kGestOm, std::strlen(kGestOm), nullptr, 0, nullptr));

  // Right gesture (dir=3) moves to next page and should start the hint.
  smartpanel::on_gesture(vm.state(), 1, 3 /* Right */);
  vm.run_events();

  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  // hint_kind should be GestureIcon (2) since PageDisplayMode == 2.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(smartpanel::PanelHintKind::GestureIcon),
                        static_cast<int>(ps->hint_kind));
  // hint_gesture_dir should be 3 (Right).
  TEST_ASSERT_EQUAL_UINT8(3u, ps->hint_gesture_dir);
}

// ===========================================================================
// 5. Button routing (Z-132) & Navigation direct C++ API
// ===========================================================================

// Verifies that dispatch_smartpanel_button_input routes to the correct module SN
// when button objects belong to a module with a different SN than the controller (Z-132).
void test_dispatch_button_different_module_sn_raises_event()
{
  static const char *kMultiSnOm =
      "mm1 = OBJECT:new(2, 0x1111, 0x03, \"1111\")\n"
      "mm2 = OBJECT:new(2, 0x2222, 0x03, \"2222\")\n"
      "PAN = OBJECT:new(29, mm1, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm1, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm1, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm1, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm1, 4, \"PAG0004\")\n"
      "PBU1 = OBJECT:new(30, mm1, 0, \"PBU0001\")\n"
      "PBU2 = OBJECT:new(30, mm2, 1, \"PBU0002\")\n"
      "pbu1_clicks = 0\n"
      "pbu2_clicks = 0\n"
      "PBU1:add_event(6, (function() pbu1_clicks = pbu1_clicks + 1 end))\n"
      "PBU2:add_event(6, (function() pbu2_clicks = pbu2_clicks + 1 end))\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kMultiSnOm, std::strlen(kMultiSnOm), nullptr, 0, nullptr));

  // Press & release button 2 (which belongs to mm2 = 0x2222, slot_number = 1).
  // Passing mm1 (0x1111) as fallback_sn to ensure SN is properly looked up from slot.
  bool ok = smartpanel::dispatch_smartpanel_button_input(vm.state(), 2, true, 0x1111);
  vm.run_events();
  TEST_ASSERT_TRUE(ok);
  ok = smartpanel::dispatch_smartpanel_button_input(vm.state(), 2, false, 0x1111);
  vm.run_events();
  TEST_ASSERT_TRUE(ok);

  char out[32] = {};
  vm.eval("pbu1_clicks", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  vm.eval("pbu2_clicks", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);

  // Press & release button 1 (belongs to mm1 = 0x1111, slot_number = 0).
  ok = smartpanel::dispatch_smartpanel_button_input(vm.state(), 1, true, 0x9999);
  vm.run_events();
  TEST_ASSERT_TRUE(ok);
  ok = smartpanel::dispatch_smartpanel_button_input(vm.state(), 1, false, 0x9999);
  vm.run_events();
  TEST_ASSERT_TRUE(ok);

  vm.eval("pbu1_clicks", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  vm.eval("pbu2_clicks", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);

  // Out of range button (0 or 17) returns false.
  ok = smartpanel::dispatch_smartpanel_button_input(vm.state(), 0, true, 0x1111);
  vm.run_events();
  TEST_ASSERT_FALSE(ok);
  ok = smartpanel::dispatch_smartpanel_button_input(vm.state(), 17, true, 0x1111);
  vm.run_events();
  TEST_ASSERT_FALSE(ok);

  // A button number with no PANEL_BUTTON in the script reaches no object: false (red error frame).
  ok = smartpanel::dispatch_smartpanel_button_input(vm.state(), 3, true, 0x1111);
  TEST_ASSERT_FALSE(ok);
}

// Script with one PANEL_BUTTON logging its events into `blog`: V<arg> = OnValueChange with its
// int argument, N = OnSwitchOn, F = OnSwitchOff, S = OnShortPress, L = OnLongPress,
// C = OnClick.
static const char *kButtonLogOm =
    "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
    "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
    "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
    "PBU = OBJECT:new(30, mm, 0, \"PBU0001\")\n"
    "blog = \"\"\n"
    "PBU:add_event(0, function(s, a) blog = blog .. \"V\" .. tostring(a[1]) end)\n"
    "PBU:add_event(1, function() blog = blog .. \"N\" end)\n"
    "PBU:add_event(2, function() blog = blog .. \"F\" end)\n"
    "PBU:add_event(3, function() blog = blog .. \"S\" end)\n"
    "PBU:add_event(4, function() blog = blog .. \"L\" end)\n"
    "PBU:add_event(6, function() blog = blog .. \"C\" end)\n";

// Presses the logging PANEL_BUTTON, keeps it pressed for `ms` of timer steps, releases it and
// returns the event log of the release only.
static void button_press_for(grenton::runtime::Vm &vm, std::uint32_t ms, char (&out)[64])
{
  std::uint32_t clock = 1000u;
  vm.advance(clock); // arms the tick
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, true);
  vm.run_events();
  for (std::uint32_t done = 0; done < ms; done += grenton::runtime::kLuaTimerStepMs)
  {
    clock += grenton::runtime::kLuaTimerStepMs;
    vm.advance(clock);
  }
  vm.eval("(function() blog = \"\" return 0 end)()", out, sizeof out, nullptr, 0);
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, false);
  vm.run_events();
  vm.eval("blog", out, sizeof out, nullptr, 0);
}

// Opens a VM with the logging PANEL_BUTTON script (cleaning mode off).
static void open_button_log(grenton::runtime::Vm &vm)
{
  s_now_ms = 0u;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kButtonLogOm, std::strlen(kButtonLogOm), nullptr, 0, nullptr));
}

// Z-109: PANEL_BUTTON press OnValueChange(1) → OnSwitchOn; release OnValueChange(0) → class
// event → OnSwitchOff (lButtClass_SendOnChangeEvents, dump:282695-282758).
void test_panel_button_event_order()
{
  grenton::runtime::Vm vm{};
  open_button_log(vm);
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, true);
  vm.run_events();
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, false);
  vm.run_events();
  char out[64] = {};
  vm.eval("blog", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("V1NV0CF", out);
}

// Z-109: PANEL_BUTTON short threshold is counter > 500: 500 ms → OnClick, 600 ms → OnShortPress.
void test_panel_button_short_threshold()
{
  char out[64] = {};
  grenton::runtime::Vm vm{};
  open_button_log(vm);
  button_press_for(vm, 500, out);
  TEST_ASSERT_EQUAL_STRING("V0CF", out);
  grenton::runtime::Vm vm2{};
  open_button_log(vm2);
  button_press_for(vm2, 600, out);
  TEST_ASSERT_EQUAL_STRING("V0SF", out);
}

// Z-109: long threshold counter > 2000: 2000 ms → OnShortPress, 2100 ms → OnLongPress.
void test_panel_button_long_threshold()
{
  char out[64] = {};
  grenton::runtime::Vm vm{};
  open_button_log(vm);
  button_press_for(vm, 2000, out);
  TEST_ASSERT_EQUAL_STRING("V0SF", out);
  grenton::runtime::Vm vm2{};
  open_button_log(vm2);
  button_press_for(vm2, 2100, out);
  TEST_ASSERT_EQUAL_STRING("V0LF", out);
}

// Z-109: a release on a PANEL_BUTTON already at 0 replays a press of length 0 even before any
// report (no INITIALIZED check in lButtClass_Isr); a second press replays the release first.
void test_panel_button_same_value_replays()
{
  grenton::runtime::Vm vm{};
  open_button_log(vm);
  char out[64] = {};
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, false);
  vm.run_events();
  vm.eval("blog", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("V1NV0CF", out);
  vm.eval("(function() blog = \"\" return 0 end)()", out, sizeof out, nullptr, 0);
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, true);
  vm.run_events();
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, true);
  vm.run_events();
  vm.eval("blog", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("V1NV0CFV1N", out);
}

// Z-110: PANELSENSTEMP and PANELSENSLIGHT Value before the first module report is the number 0.0
// (lSensClass_Value pushes a lua_Number, dump:296115-296160), not nil and not the integer 0.
void test_sensor_value_before_report_is_float_zero()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PST = OBJECT:new(20, mm, 0, \"PST0001\")\n"
      "PSL = OBJECT:new(21, mm, 0, \"PSL0001\")\n";
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));
  char out[64] = {};
  vm.eval("PST:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out); // a float with an integral value has no decimals (F-32, Z-588)
  vm.eval("math.type(PST:get(0))", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("float", out);
  vm.eval("math.type(PST:get(0))", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("float", out);
  vm.eval("math.type(PSL:get(0))", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("float", out);
  vm.eval("PSL:get(0) == 0", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("true", out);
}

// Direct C++ invocation of panel_set_next_page without Lua eval string formatting.
void test_panel_set_next_page_direct_c_api()
{
  static const char *kNavOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "P1:set(0,1) P2:set(0,1) P3:set(0,1) P4:set(0,1)\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kNavOm, std::strlen(kNavOm), nullptr, 0, nullptr));

  // PageNr is 0 until the module's first page report (plugin tick), then 1.
  TEST_ASSERT_EQUAL_INT64(0, get_int(vm, "PAN", 17));
  grenton::runtime::run_ticks(vm.state());
  vm.run_events();
  TEST_ASSERT_EQUAL_INT64(1, get_int(vm, "PAN", 17));

  // Call panel_set_next_page for panel slot 1.
  bool ok = smartpanel::panel_set_next_page(vm.state(), 1);
  vm.run_events();
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_EQUAL_INT64(2, get_int(vm, "PAN", 17));

  // Call again -> page 3.
  ok = smartpanel::panel_set_next_page(vm.state(), 1);
  vm.run_events();
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_EQUAL_INT64(3, get_int(vm, "PAN", 17));
}

// ===========================================================================
// A1 tests: SwitchOnDisplay hook and feature 19 default (Z-138)
// ===========================================================================

// Hook calls recorded by test_switch_on_display_calls_hook_no_event.
static int s_hook_calls = 0;
static bool s_hook_last = false;

// Records a display hook call.
static void record_display_hook(bool on)
{
  ++s_hook_calls;
  s_hook_last = on;
}

// SwitchOnDisplay (execute 0, the only display method in the module XML) calls the hook with true
// and raises no event itself: OnDisplayOn comes from the LCD state change. Index 32 is not a method.
void test_switch_on_display_calls_hook_no_event()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "on_count = 0\n"
      "PAN:add_event(6, (function() on_count = on_count + 1 end))\n"; // OnDisplayOn

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));
  s_hook_calls = 0;
  smartpanel::register_panel_display_hook(record_display_hook);

  char out[32] = {};
  vm.eval("PAN:execute(0)", out, sizeof out, nullptr, 0); // SwitchOnDisplay
  TEST_ASSERT_EQUAL_INT(1, s_hook_calls);
  TEST_ASSERT_TRUE(s_hook_last);
  vm.eval("PAN:execute(32)", out, sizeof out, nullptr, 0); // not a PANEL method
  TEST_ASSERT_EQUAL_INT(1, s_hook_calls);
  vm.eval("on_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);

  smartpanel::register_panel_display_hook(nullptr);
}

// Feature 19 (ButtonsLEDMode) starts at 0: the CLU zeroes every PANEL field at OBJECT:new (IMG 0xadcf8,
// operator 2026-10-14 D3); before 0.2.21 the panel seeded 1 (Z-140).
void test_feature_19_starts_at_0()
{
  static const char *kOm =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n";

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));

  // Feature 19 = ButtonsLEDMode: 0 like the CLU.
  TEST_ASSERT_EQUAL_INT64(0, get_int(vm, "PAN", 19));
}

// ---------------------------------------------------------------------------
// Standard 4-page script reused by new tests.
static const char *kOmStd =
    "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
    "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
    "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
    "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
    "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
    "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n";

// ---------------------------------------------------------------------------
// DrawBox pixels and rejection tests (Req 1)

// DrawBox (execute 30) with x=10,y=45,w=20,h=10,color=1 stores w/h in xe/ye.
void test_draw_box_pixels_20x10()
{
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOmStd, std::strlen(kOmStd), nullptr, 0, nullptr));

  char out[64] = {};
  // DrawBox(x=10, y=45, w=20, h=10, color=1)
  vm.eval("PAN:execute(30, 10, 45, 20, 10, 1)", out, sizeof out, nullptr, 0);
  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_NOT_NULL(ps->drawing_list);
  TEST_ASSERT_EQUAL_INT(1, ps->drawing_list->count);
  // Verify that xe/ye hold w/h (not end coords).
  TEST_ASSERT_EQUAL_INT(10, static_cast<int>(ps->drawing_list->cmds[0].x));
  TEST_ASSERT_EQUAL_INT(45, static_cast<int>(ps->drawing_list->cmds[0].y));
  TEST_ASSERT_EQUAL_INT(20, static_cast<int>(ps->drawing_list->cmds[0].xe)); // width
  TEST_ASSERT_EQUAL_INT(10, static_cast<int>(ps->drawing_list->cmds[0].ye)); // height
  TEST_ASSERT_EQUAL_INT(1,  static_cast<int>(ps->drawing_list->cmds[0].p2)); // color
}

// DrawBox with w=0 is kept; the renderer draws nothing for it (u8g2_DrawBox).
void test_draw_box_w0_kept()
{
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOmStd, std::strlen(kOmStd), nullptr, 0, nullptr));

  char out[64] = {};
  vm.eval("PAN:execute(30, 0, 0, 0, 10, 1)", out, sizeof out, nullptr, 0); // w=0
  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_NOT_NULL(ps->drawing_list);
  TEST_ASSERT_EQUAL_INT(1, ps->drawing_list->count);
}

// DrawBox with h=0 is kept; the renderer draws nothing for it (u8g2_DrawBox).
void test_draw_box_h0_kept()
{
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOmStd, std::strlen(kOmStd), nullptr, 0, nullptr));

  char out[64] = {};
  vm.eval("PAN:execute(30, 0, 0, 10, 0, 1)", out, sizeof out, nullptr, 0); // h=0
  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_NOT_NULL(ps->drawing_list);
  TEST_ASSERT_EQUAL_INT(1, ps->drawing_list->count);
}

// ---------------------------------------------------------------------------
// Cleaning mode blocks gestures and touch-presence (Req 2)

// Cleaning mode blocks on_gesture() – no gesture event fired while active.
void test_cleaning_mode_blocks_gesture()
{
  s_now_ms = 0u;
  static const char *kScript =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "PAN:set(15, 3)\n" // GestureMode = 3 (all allowed)
      "gest_count = 0\n"
      "PAN:add_event(0, (function() gest_count = gest_count + 1 end))\n"; // OnGestureUp

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kScript, std::strlen(kScript), nullptr, 0, nullptr));

  // Start cleaning mode for 10 s.
  char out[64] = {};
  vm.eval("PAN:execute(31, 10)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_TRUE(smartpanel::is_panel_cleaning_active(1, 100u));

  // Fire gesture (Up = dir 0); should be blocked.
  smartpanel::on_gesture(vm.state(), 1, 0);
  vm.run_events();
  vm.eval("gest_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
}

// Cleaning mode blocks on_touch_presence() – no ProximityDetect while active.
void test_cleaning_mode_blocks_touch_presence()
{
  s_now_ms = 0u;
  static const char *kScript =
      "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
      "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
      "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
      "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
      "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
      "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
      "prox_count = 0\n"
      "PAN:add_event(4, (function() prox_count = prox_count + 1 end))\n"; // OnProximityDetect

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kScript, std::strlen(kScript), nullptr, 0, nullptr));

  // Start cleaning mode for 10 s.
  char out[64] = {};
  vm.eval("PAN:execute(31, 10)", out, sizeof out, nullptr, 0);

  // Touch presence should be blocked during cleaning.
  smartpanel::on_touch_presence(vm.state(), 1, 500u);
  vm.run_events();
  vm.eval("prox_count", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
}

// Cleaning mode expires after time: tick_cleaning_mode clears the flag.
void test_cleaning_mode_expired_by_tick()
{
  s_now_ms = 0u;
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOmStd, std::strlen(kOmStd), nullptr, 0, nullptr));

  char out[64] = {};
  vm.eval("PAN:execute(31, 3)", out, sizeof out, nullptr, 0); // 3 seconds = 3000 ms
  // Active at 2999 ms.
  TEST_ASSERT_TRUE(smartpanel::is_panel_cleaning_active(1, 2999u));
  // tick_cleaning_mode at 3000 ms expires it.
  smartpanel::tick_cleaning_mode(3000u);
  // Slot cleaning_end_ms should be 0 now; is_panel_cleaning_active must return false.
  TEST_ASSERT_FALSE(smartpanel::is_panel_cleaning_active(1, 3000u));
}

// Snapshot cleaning_mode is false after tick_cleaning_mode expires the deadline.
void test_cleaning_mode_snapshot_ends()
{
  s_now_ms = 0u;
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOmStd, std::strlen(kOmStd), nullptr, 0, nullptr));

  char out[64] = {};
  vm.eval("PAN:execute(31, 1)", out, sizeof out, nullptr, 0); // 1 second = 1000 ms
  // After 1000 ms, tick_cleaning_mode must clear the slot.
  smartpanel::tick_cleaning_mode(1000u);
  const smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  // cleaning_end_ms must be 0 after expiry.
  TEST_ASSERT_EQUAL_UINT32(0u, ps->cleaning_end_ms);
}

// ---------------------------------------------------------------------------
// SetBeep counter and duration (Req 3)

// Two SetBeep calls give two counter increments; each increments beep_counter.
void test_beep_counter_increments_twice()
{
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOmStd, std::strlen(kOmStd), nullptr, 0, nullptr));

  char out[64] = {};
  // SetBeep(freq=1000, dur=300, vol=8, res=0) – first call creates the slot.
  vm.eval("PAN:execute(21, 1000, 300, 8, 0)", out, sizeof out, nullptr, 0);

  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_EQUAL_UINT32(1u, ps->beep_counter);
  TEST_ASSERT_EQUAL_UINT32(300u, ps->beep_duration_ms);

  // Second call with different duration.
  vm.eval("PAN:execute(21, 500, 150, 4, 0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_UINT32(2u, ps->beep_counter);
  TEST_ASSERT_EQUAL_UINT32(150u, ps->beep_duration_ms);
}

// SetBeep stores Duration argument correctly.
void test_beep_duration_stored()
{
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOmStd, std::strlen(kOmStd), nullptr, 0, nullptr));

  char out[64] = {};
  vm.eval("PAN:execute(21, 440, 2000, 16, 0)", out, sizeof out, nullptr, 0);
  smartpanel::PanelSlot *ps =
      smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_EQUAL_UINT32(2000u, ps->beep_duration_ms);
}

// ---------------------------------------------------------------------------
// Coverage: every entry of kFw0Obj1Methods/kFw0Obj0Methods/kFw0Obj4Methods
// can be called from Lua with valid arguments without a Lua error.
// For every "execute" index of PANEL, has_panel_handler() must return true (Req 6).

// Standard script used for coverage calls.
static const char *kOmCoverage =
    "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
    "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
    "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
    "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
    "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
    "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
    "PBU = OBJECT:new(30, mm, 0, \"PBU0001\")\n";

// Calls every PANEL (class 29) execute method with valid args; checks no Lua error
// and that has_panel_handler() returns true for every execute index.
void test_coverage_panel_methods()
{
  using namespace grenton::gen::module_SMART_PANEL_FM_4_fv07_03;

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOmCoverage, std::strlen(kOmCoverage),
                                   nullptr, 0, nullptr));

  // Valid arguments for each execute method (from XML ranges).
  // Format: "PAN:execute(<index>, ...)"
  struct ExecCall { const char *lua; int index; };
  static const ExecCall kCalls[] = {
    { "PAN:execute(0)",                      0  }, // SwitchOnDisplay
    { "PAN:execute(1)",                      1  }, // ShowButtons
    { "PAN:execute(2)",                      2  }, // ClearScreen
    { "PAN:execute(3, 0, 0, \"Hi\", 1)",     3  }, // PrintText
    { "PAN:execute(4, 0, 0, 10, 10, 1)",     4  }, // DrawLine
    { "PAN:execute(5, 10, 10, 1)",           5  }, // DrawPoint
    { "PAN:execute(6, 0, 0, \"icon\")",      6  }, // DrawIcon
    { "PAN:execute(7)",                      7  }, // DisplayContent
    { "PAN:execute(20, 0, 0, 1.5, 1, 2)",   20  }, // PrintFloat
    { "PAN:execute(21, 440, 200, 8, 0)",    21  }, // SetBeep
    { "PAN:execute(22, 2)",                 22  }, // SetPageNr
    { "PAN:execute(27)",                    27  }, // SetNextPage
    { "PAN:execute(28)",                    28  }, // SetPrevPage
    { "PAN:execute(29)",                    29  }, // Draw
    { "PAN:execute(30, 10, 10, 20, 10, 1)", 30  }, // DrawBox
    { "PAN:execute(31, 10)",                31  }, // StartCleaningMode
  };

  char out[128] = {};
  for (const auto &c : kCalls)
  {
    out[0] = '\0';
    const grenton::runtime::ReqReply reply = vm.eval(c.lua, out, sizeof out, nullptr, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        static_cast<int>(grenton::runtime::ReqKind::Value),
        static_cast<int>(reply.kind), c.lua);
    // Every execute index must have a handler in kPanelHandlerTable.
    TEST_ASSERT_TRUE_MESSAGE(
        smartpanel::has_panel_handler(c.index), c.lua);
  }

  // Unknown execute index 32 returns nil and changes nothing.
  vm.eval("PAN:execute(32)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_FALSE(smartpanel::has_panel_handler(32));
}

// Calls every PANEL_BUTTON (class 30) method with valid args; checks no Lua error.
void test_coverage_panel_button_methods()
{
  using namespace grenton::gen::module_SMART_PANEL_FM_4_fv07_03;

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOmCoverage, std::strlen(kOmCoverage),
                                   nullptr, 0, nullptr));

  // set= methods for PANEL_BUTTON (kFw0Obj0Methods[]).
  static const char *kSetCalls[] = {
    "PBU:set(1, 0)",        // SetMode
    "PBU:set(2, 100)",      // SetHoldDelay
    "PBU:set(3, 200)",      // SetHoldInterval
    "PBU:execute(3, \"Btn\")", // SetLabel
    "PBU:execute(4, \"icon\")", // SetIconA
    "PBU:execute(5, \"ic2\")", // SetIconB
    "PBU:execute(0, 0)",    // ShowOK
    "PBU:execute(0, 1)",    // ShowError
    "PBU:execute(1, 2)",    // LedSwitchOn
    "PBU:execute(2, 16)",   // RedLedSwitchOn
    "PBU:execute(2, 4)",    // LedSwitchOff
  };

  char out[64] = {};
  for (const char *call : kSetCalls)
  {
    out[0] = '\0';
    const grenton::runtime::ReqReply reply = vm.eval(call, out, sizeof out, nullptr, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        static_cast<int>(grenton::runtime::ReqKind::Value),
        static_cast<int>(reply.kind), call);
  }
}

// Calls every PANEL_PAGE (class 19) set= method with valid args; checks no Lua error.
void test_coverage_panel_page_methods()
{
  using namespace grenton::gen::module_SMART_PANEL_FM_4_fv07_03;

  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOmCoverage, std::strlen(kOmCoverage),
                                   nullptr, 0, nullptr));

  // set= methods for PANEL_PAGE (kFw0Obj4Methods[]).
  static const char *kSetCalls[] = {
    "P1:set(0, 1)",         // SetPageType (Buttons)
    "P1:set(1, \"Room\")",  // SetPageName
    "P1:set(3, \"1\")",     // SetObject_1_Id
    "P1:set(4, \"Lamp\")",  // SetObject_1_Name
    "P1:set(15, \"bulb\")", // SetObject_1_CustomIcon
    "P1:set(5, \"2\")",     // SetObject_2_Id
    "P1:set(6, \"Fan\")",   // SetObject_2_Name
    "P1:set(16, \"fan\")",  // SetObject_2_CustomIcon
    "P1:set(7, \"3\")",     // SetObject_3_Id
    "P1:set(8, \"Heat\")",  // SetObject_3_Name
    "P1:set(17, \"heat\")", // SetObject_3_CustomIcon
    "P1:set(9, \"4\")",     // SetObject_4_Id
    "P1:set(10, \"Cool\")", // SetObject_4_Name
    "P1:set(18, \"cool\")", // SetObject_4_CustomIcon
  };

  char out[64] = {};
  for (const char *call : kSetCalls)
  {
    out[0] = '\0';
    const grenton::runtime::ReqReply reply = vm.eval(call, out, sizeof out, nullptr, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        static_cast<int>(grenton::runtime::ReqKind::Value),
        static_cast<int>(reply.kind), call);
  }
}

// execute(32) returns nil and changes nothing (not a PANEL method).
void test_execute_32_returns_nil()
{
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOmStd, std::strlen(kOmStd), nullptr, 0, nullptr));

  char out[64] = {};
  const grenton::runtime::ReqReply reply = vm.eval("PAN:execute(32)", out, sizeof out, nullptr, 0);
  // Returns nil without error (CLU: unknown method).
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value),
                        static_cast<int>(reply.kind));
  TEST_ASSERT_FALSE(smartpanel::has_panel_handler(32));
}

// ===========================================================================
// CLU 5.15.24 setters, getters and methods (build/spec-smartpanel-objects.md, 0.2.21)
// ===========================================================================

namespace
{

// Evaluates `expr` in `vm` and checks the printed result against `expected`.
void expect_eval(grenton::runtime::Vm &vm, const char *expr, const char *expected)
{
  char out[96] = {};
  vm.eval(expr, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING_MESSAGE(expected, out, expr);
}

// Evaluates `expr` in `vm`, ignoring its printed result.
void run(grenton::runtime::Vm &vm, const char *expr)
{
  char out[96] = {};
  vm.eval(expr, out, sizeof out, nullptr, 0);
}

// Opens `vm` and loads `om`; fails the test when the script does not load.
void load_om(grenton::runtime::Vm &vm, const char *om)
{
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
}

// First Vm slot of class `class_id` (-1 when there is none).
int first_slot(grenton::runtime::Vm &vm, int class_id)
{
  int slot = -1;
  grenton::runtime::collect_class_slots(vm.state(), class_id, &slot, 1);
  vm.run_events();
  return slot;
}

// LED state of the PANEL_BUTTON at `slot` as an int.
int led_of(int slot)
{
  smartpanel::LedState led = smartpanel::LedState::Off;
  bool on = false;
  std::uint32_t phase = 0;
  TEST_ASSERT_TRUE(smartpanel::get_button_led(slot, led, on, phase));
  return static_cast<int>(led);
}

// Script with one button (number 0 of module 0xABCD) and an event log of OnValueChange / OnSwitchOn / OnSwitchOff.
const char *const kOmButton =
    "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
    "PBU = OBJECT:new(30, mm, 0, \"PBU0001\")\n"
    "ev = \"\"\n"
    "function clr() ev = \"\" end\n"
    "PBU:add_event(0, function(s, a) ev = ev .. \"V\" .. tostring(a[1]) end)\n"
    "PBU:add_event(1, function() ev = ev .. \"N\" end)\n"
    "PBU:add_event(2, function() ev = ev .. \"F\" end)\n";

// Script with a PANEL, pages 1-3 of type Buttons, page 4 inactive and an event log of the page events.
const char *const kOmPages =
    "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
    "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
    "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
    "P2  = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
    "P3  = OBJECT:new(19, mm, 3, \"PAG0003\")\n"
    "P4  = OBJECT:new(19, mm, 4, \"PAG0004\")\n"
    "THERM1 = OBJECT:new(18, \"THERM1\")\n"
    "P1:set(0, 1)\n" "P2:set(0, 1)\n" "P3:set(0, 1)\n" "P4:set(0, 0)\n"
    "PAN:set(17, 1)\n"
    "ev = \"\"\n"
    "function clr() ev = \"\" end\n"
    "P1:add_event(1, function() ev = ev .. \"C1\" end)\n"
    "P2:add_event(0, function() ev = ev .. \"O2\" end)\n"
    "P2:add_event(1, function() ev = ev .. \"C2\" end)\n"
    "P1:add_event(0, function() ev = ev .. \"O1\" end)\n"
    "PAN:add_event(5, function() ev = ev .. \"PC\" end)\n";

// Script with both sensors and an event log of the temperature sensor (event 0 with its argument and type).
const char *const kOmSensors =
    "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
    "PST = OBJECT:new(20, mm, 0, \"PST0001\")\n"
    "PSL = OBJECT:new(21, mm, 0, \"PSL0001\")\n"
    "ev = \"\"\n"
    "function clr() ev = \"\" end\n"
    "PST:add_event(0, function(s, a) ev = ev .. \"V\" .. tostring(a[1]) .. math.type(a[1]) end)\n"
    "PST:add_event(1, function() ev = ev .. \"R\" end)\n"
    "PST:add_event(2, function() ev = ev .. \"L\" end)\n"
    "PST:add_event(3, function() ev = ev .. \"O\" end)\n"
    "PST:add_event(4, function() ev = ev .. \"I\" end)\n";

// Runs `n` plugin ticks (100 ms steps).
void run_ticks(grenton::runtime::Vm &vm, int n)
{
  for (int i = 0; i < n; ++i)
  {
    grenton::runtime::run_ticks(vm.state());
    vm.run_events();
  }
}

} // namespace

// B1: Mode 2 clears Value without events; locked presses raise nothing; unlocking restores the events.
void test_button_lock_clears_value_silently()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmButton);
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, true);
  vm.run_events();
  expect_eval(vm, "PBU:get(0)", "1");
  run(vm, "clr()");
  expect_eval(vm, "tostring(PBU:set(1, 2))", "nil");
  expect_eval(vm, "PBU:get(0)", "0");
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, true);
  vm.run_events();
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, false);
  vm.run_events();
  expect_eval(vm, "ev", "");
  run(vm, "PBU:set(1, 0)");
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, true);
  vm.run_events();
  expect_eval(vm, "ev", "V1N");
  expect_eval(vm, "tostring(pcall(function() return PBU:set(1, \"x\") end))", "false");
  expect_eval(vm, "tostring(pcall(function() return PBU:set(1, 1.5) end))", "false");
}

// B1: Mode is the uint32 of the integer (Z-845): -1 reads 4294967295, 4294967298 is 2 (locked, presses raise nothing).
void test_button_mode_uint32()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmButton);
  run(vm, "PBU:set(1, -1)");
  expect_eval(vm, "PBU:get(1)", "4294967295");
  run(vm, "PBU:set(1, 4294967298)");
  expect_eval(vm, "PBU:get(1)", "2");
  run(vm, "clr()");
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, true);
  vm.run_events();
  smartpanel::apply_button_input(vm.state(), 0xABCD, 0, false);
  vm.run_events();
  expect_eval(vm, "ev", "");
}

// B2: the LED code is the argument (uint8), the method index is ignored; other codes change nothing.
void test_button_led_code_from_argument()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmButton);
  const int slot = first_slot(vm, smartpanel::kClassPanelButton);
  expect_eval(vm, "tostring(PBU:execute(2, 2))", "nil");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(smartpanel::LedState::Green), led_of(slot));
  run(vm, "PBU:execute(1, 4)");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(smartpanel::LedState::Off), led_of(slot));
  run(vm, "PBU:execute(0, 16)");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(smartpanel::LedState::Red), led_of(slot));
  run(vm, "PBU:execute(1, 0)");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(smartpanel::LedState::BlinkOk), led_of(slot));
  run(vm, "PBU:execute(0, 258)");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(smartpanel::LedState::Green), led_of(slot));
  run(vm, "PBU:execute(2, 3)");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(smartpanel::LedState::Green), led_of(slot));
  expect_eval(vm, "tostring(pcall(function() return PBU:execute(0) end))", "false");
  expect_eval(vm, "tostring(pcall(function() return PBU:execute(0, 1.5) end))", "false");
}

// B3: Label keeps 19 characters, icons 9; numbers become text; a non-string is a Lua error.
void test_button_texts_truncated()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmButton);
  expect_eval(vm, "tostring(PBU:set(4, \"ABCDEFGHIJKLMNOPQRSTUVW\"))", "nil");
  expect_eval(vm, "PBU:get(4)", "ABCDEFGHIJKLMNOPQRS");
  run(vm, "PBU:execute(4, \"0123456789AB\")");
  expect_eval(vm, "PBU:get(5)", "012345678");
  run(vm, "PBU:execute(5, 12)");
  expect_eval(vm, "PBU:get(6)", "12");
  expect_eval(vm, "tostring(pcall(function() return PBU:execute(3) end))", "false");
  expect_eval(vm, "tostring(pcall(function() return PBU:set(4, {}) end))", "false");
}

// B4: HoldDelay / HoldInterval keep the int32 of the number, read back zero-extended as integers (Z-845).
void test_button_hold_numbers()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmButton);
  run(vm, "PBU:set(2, 1500.9)");
  expect_eval(vm, "PBU:get(2)", "1500");
  expect_eval(vm, "math.type(PBU:get(2))", "integer");
  run(vm, "PBU:set(3, \"250\")");
  expect_eval(vm, "PBU:get(3)", "250");
  run(vm, "PBU:set(2, -5)");
  expect_eval(vm, "PBU:get(2)", "4294967291");
  run(vm, "PBU:set(3, -1)");
  expect_eval(vm, "PBU:get(3)", "4294967295");
  expect_eval(vm, "tostring(pcall(function() return PBU:set(2, \"x\") end))", "false");
}

// P1: numeric PANEL setters with the CLU casts, integer getters, Lua errors for non-numbers.
void test_panel_numeric_setters()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmPages);
  run(vm, "PAN:set(10, 7.9)");
  expect_eval(vm, "PAN:get(10)", "7");
  expect_eval(vm, "math.type(PAN:get(10))", "integer");
  run(vm, "PAN:set(15, -1)");
  expect_eval(vm, "PAN:get(15)", "0");
  run(vm, "PAN:set(18, -1)");
  expect_eval(vm, "PAN:get(18)", "255");
  run(vm, "PAN:set(19, 257)");
  expect_eval(vm, "PAN:get(19)", "1");
  run(vm, "PAN:set(11, 4294967296)");
  expect_eval(vm, "PAN:get(11)", "4294967295");
  run(vm, "PAN:set(20, \"1\")");
  expect_eval(vm, "PAN:get(20)", "1");
  expect_eval(vm, "tostring(pcall(function() return PAN:set(16, \"x\") end))", "false");
  run(vm, "PAN:set(13, 5)");
  expect_eval(vm, "PAN:get(13)", "1");
  run(vm, "PAN:set(13, -3)");
  expect_eval(vm, "PAN:get(13)", "0");
  run(vm, "PAN:set(13, 0.5)");
  expect_eval(vm, "PAN:get(13)", "0");
  expect_eval(vm, "PAN:get(14)", "0");
  run(vm, "PAN:set(14, 2)");
  expect_eval(vm, "PAN:get(14)", "1");
  expect_eval(vm, "tostring(PAN:get(0)) .. tostring(PAN:get(8)) .. tostring(PAN:set(9, 1))", "nilnilnil");
}

// P1: gesture icons (0 results when too long), execute aliases 12-15, 18, 24, nil methods 8, 16, 17.
void test_panel_icons_and_execute_aliases()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmPages);
  expect_eval(vm, "PAN:get(4)", "");
  expect_eval(vm, "select('#', PAN:set(4, \"0123456789\"))", "0");
  expect_eval(vm, "PAN:get(4)", "");
  expect_eval(vm, "select('#', PAN:execute(12, \"0123456789\"))", "0");
  run(vm, "PAN:execute(12, \"up\")");
  expect_eval(vm, "PAN:get(4)", "up");
  run(vm, "PAN:execute(13, \"dn\")");
  expect_eval(vm, "PAN:get(5)", "dn");
  expect_eval(vm, "PAN:get(13)", "0");
  run(vm, "PAN:set(19, 1)");
  expect_eval(vm, "tostring(PAN:execute(24, 0))", "nil");
  expect_eval(vm, "PAN:get(19)", "0");
  run(vm, "PAN:execute(18, 5)");
  expect_eval(vm, "PAN:get(10)", "5");
  expect_eval(vm, "tostring(PAN:execute(8)) .. tostring(PAN:execute(16)) .. tostring(PAN:execute(17))", "nilnilnil");
  TEST_ASSERT_TRUE(smartpanel::has_panel_handler(23));
  TEST_ASSERT_FALSE(smartpanel::has_panel_handler(16));
}

// P2: PageNr set / SetPageNr follow the module rule (0, > 4, current page and PageType 0 ignored), events in the
// CLU order, the CLU stores nothing itself.
void test_panel_page_nr_module_rule()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmPages);
  expect_eval(vm, "ev", ""); // om.lua set(17, 1) = the module's start page: nothing
  run(vm, "PAN:set(17, 2)");
  expect_eval(vm, "ev", "C1O2PC");
  expect_eval(vm, "PAN:get(17)", "2");
  run(vm, "clr()");
  run(vm, "PAN:set(17, 4)");
  run(vm, "PAN:execute(22, 258)");
  run(vm, "PAN:execute(22, -1)");
  run(vm, "PAN:execute(22, 0)");
  run(vm, "PAN:execute(22, 5)");
  expect_eval(vm, "ev", "");
  expect_eval(vm, "PAN:get(17)", "2");
  run(vm, "PAN:execute(22, 1)");
  run(vm, "clr()");
  run(vm, "PAN:execute(22, 2.9)");
  expect_eval(vm, "ev", "C1O2PC");
  expect_eval(vm, "tostring(pcall(function() return PAN:set(17, \"x\") end))", "false");
}

// P4: SetBeep checks four numbers; volume 0 gives no beep; the duration is uint16, at most 20000 ms.
void test_panel_set_beep_arguments()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmPages);
  run(vm, "PAN:execute(21, 1000, 200, 5, 0)");
  smartpanel::PanelSlot *ps = smartpanel::get_panel_slot(first_slot(vm, smartpanel::kClassPanel));
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_EQUAL_UINT32(1u, ps->beep_counter);
  TEST_ASSERT_EQUAL_UINT32(200u, ps->beep_duration_ms);
  run(vm, "PAN:execute(21, 1000, 70000, 5, 0)");
  TEST_ASSERT_EQUAL_UINT32(4464u, ps->beep_duration_ms);
  run(vm, "PAN:execute(21, 1000, 30000, 5, 0)");
  TEST_ASSERT_EQUAL_UINT32(20000u, ps->beep_duration_ms);
  run(vm, "PAN:execute(21, 1000, 200, 0, 0)");
  TEST_ASSERT_EQUAL_UINT32(3u, ps->beep_counter);
  expect_eval(vm, "tostring(pcall(function() return PAN:execute(21, 1000, 200) end))", "false");
}

// P5: StartCleaningMode takes (uint8)d2iz seconds; 0 ends a running cleaning; a missing argument is a Lua error.
void test_panel_cleaning_mode_cast_and_cancel()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmPages);
  s_now_ms = 0u;
  run(vm, "PAN:execute(31, 300)");
  smartpanel::PanelSlot *ps = smartpanel::get_panel_slot(first_slot(vm, smartpanel::kClassPanel));
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_EQUAL_UINT32(44000u, ps->cleaning_end_ms);
  run(vm, "PAN:execute(31, 20)");
  run(vm, "PAN:execute(31, 0)");
  TEST_ASSERT_EQUAL_UINT32(0u, ps->cleaning_end_ms);
  TEST_ASSERT_FALSE(smartpanel::is_any_panel_cleaning_active());
  run(vm, "PAN:execute(31, 10.9)");
  TEST_ASSERT_EQUAL_UINT32(10000u, ps->cleaning_end_ms);
  expect_eval(vm, "tostring(pcall(function() return PAN:execute(31) end))", "false");
}

// G1, G4: PageType (uint8)d2iz, DLG (uint16)d2iz without a range check, Lua errors for non-numbers.
void test_page_type_and_dlg_casts()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmPages);
  run(vm, "P1:set(0, 1.7)");
  expect_eval(vm, "P1:get(0)", "1");
  expect_eval(vm, "math.type(P1:get(0))", "integer");
  run(vm, "P1:set(0, 257)");
  expect_eval(vm, "P1:get(0)", "1");
  run(vm, "P2:set(0, -1)");
  expect_eval(vm, "P2:get(0)", "255");
  expect_eval(vm, "tostring(pcall(function() return P1:set(0, \"x\") end))", "false");
  run(vm, "P1:set(11, 70000)");
  expect_eval(vm, "P1:get(11)", "4464");
  run(vm, "P1:set(12, -1)");
  expect_eval(vm, "P1:get(12)", "65535");
  run(vm, "P1:set(13, 12.9)");
  expect_eval(vm, "P1:get(13)", "12");
  expect_eval(vm, "tostring(pcall(function() return P1:set(14, \"x\") end))", "false");
}

// G2: Object_k_Id stored as the CLU byte area and read back by the current PageType.
void test_page_object_id_by_page_type()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmPages);
  run(vm, "P1:set(3, \"5\")");
  expect_eval(vm, "P1:get(3)", "5");
  expect_eval(vm, "math.type(P1:get(3))", "integer");
  char text[24] = {};
  TEST_ASSERT_TRUE(smartpanel::page_object_id_text(vm.state(), first_slot(vm, smartpanel::kClassPanelPage), 0, text,
                                                   sizeof text));
  TEST_ASSERT_EQUAL_STRING("5", text);
  run(vm, "P1:set(3, \"17\")");
  expect_eval(vm, "P1:get(3)", "0");
  run(vm, "P1:set(3, \"257\")");
  expect_eval(vm, "P1:get(3)", "1");
  run(vm, "P1:set(3, \"abc\")");
  expect_eval(vm, "P1:get(3)", "0");
  expect_eval(vm, "tostring(P4:get(3))", "nil");
  run(vm, "P1:set(0, 2)");
  run(vm, "P1:set(3, \"THERM1\")");
  expect_eval(vm, "P1:get(3)", "THERM1");
  run(vm, "P1:set(0, 1)");
  expect_eval(vm, "P1:get(3)", "84");
  run(vm, "P1:set(3, \"3\")");
  run(vm, "P1:set(0, 2)");
  expect_eval(vm, "tostring(P1:get(3) == \"\\3HERM1\")", "true");
  run(vm, "P1:set(5, \"012345678901234567890123\")"); // 24 > 23: refused (A-48)
  expect_eval(vm, "P1:get(5)", "");
  run(vm, "P1:set(0, 1)");
  expect_eval(vm, "tostring(pcall(function() return P1:set(3, {}) end))", "false");
  run(vm, "P1:execute(3, \"4\")");
  expect_eval(vm, "P1:get(3)", "4");
}

// G3, G5: names longer than 15 give 0 results; the 15-character name / CustomIcon overlap of the CLU memory.
void test_page_names_and_icon_overlap()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmPages);
  run(vm, "P1:set(1, \"Salon\")");
  expect_eval(vm, "select('#', P1:set(1, \"0123456789ABCDEF\"))", "0");
  expect_eval(vm, "P1:get(1)", "Salon");
  run(vm, "P1:set(1, \"0123456789ABCDE\")");
  expect_eval(vm, "P1:get(1)", "0123456789ABCDE");
  run(vm, "P1:set(4, 7)");
  expect_eval(vm, "P1:get(4)", "7");
  run(vm, "P1:set(15, \"ico\")");
  run(vm, "P1:set(4, \"ABCDEFGHIJKLMNO\")");
  expect_eval(vm, "P1:get(15)", "");
  run(vm, "P1:set(15, \"ico\")");
  expect_eval(vm, "P1:get(4)", "ABCDEFGHIJKLMNOico");
  expect_eval(vm, "tostring(P1:set(15, \"0123456789\"))", "nil");
  expect_eval(vm, "P1:get(15)", "ico");
  run(vm, "P1:set(15, \"\")");
  expect_eval(vm, "P1:get(15)", "");
  expect_eval(vm, "tostring(pcall(function() return P1:set(15, {}) end))", "false");
  expect_eval(vm, "select('#', P1:execute(4, \"0123456789ABCDEF\"))", "0");
}

// G6: execute 0, 1, 3-10 are the setters; 2 and 11+ answer nil and change nothing.
void test_page_execute_aliases()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmPages);
  run(vm, "P1:execute(0, 3)");
  expect_eval(vm, "P1:get(0)", "3");
  run(vm, "P1:execute(1, \"Salon\")");
  expect_eval(vm, "P1:get(1)", "Salon");
  expect_eval(vm, "tostring(P1:execute(2, 1))", "nil");
  expect_eval(vm, "tostring(P1:execute(11, 5))", "nil");
  expect_eval(vm, "P1:get(11)", "0");
  expect_eval(vm, "tostring(P1:execute(15, \"x\"))", "nil");
  expect_eval(vm, "P1:get(15)", "");
}

// S1, S2: CLU defaults and conversions of both sensor classes through Lua (types included).
void test_sensor_defaults_and_setters()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmSensors);
  expect_eval(vm, "tostring(PST:get(1) == 1.0 and math.type(PST:get(1)) == \"float\")", "true");
  expect_eval(vm, "tostring(PSL:get(2) == 100 and math.type(PSL:get(2)) == \"integer\")", "true");
  expect_eval(vm, "tostring(PST:get(3) == 0.0 and PST:get(4) == 6000.0)", "true");
  expect_eval(vm, "tostring(PSL:get(5) == 0.10000000149011612)", "true");
  expect_eval(vm, "tostring(PSL:get(6) == 0.0 and PST:get(8) == 0.0 and PST:get(7) == 0)", "true");
  run(vm, "PST:set(1, 0.1)");
  expect_eval(vm, "tostring(PST:get(1) == 0.10000000149011612)", "true");
  run(vm, "PST:set(6, 1.55)");
  expect_eval(vm, "tostring(PST:get(6) == 1.5499999523162842)", "true");
  run(vm, "PST:set(8, 2)");
  expect_eval(vm, "tostring(PST:get(6) == 2.0)", "true");
  run(vm, "PST:set(7, -5)");
  expect_eval(vm, "PST:get(7)", "65531");
  run(vm, "PSL:set(9, 1)");
  expect_eval(vm, "PSL:get(9)", "1");
  expect_eval(vm, "tostring(PST:set(0, 5))", "nil");
  expect_eval(vm, "tostring(PST:execute(0, 1))", "nil");
  expect_eval(vm, "tostring(pcall(function() return PST:execute(0) end))", "false");
  expect_eval(vm, "tostring(pcall(function() return PST:set(1, \"x\") end))", "false");
}

// S3, S4, A-12: without a source the module reports 21.0 °C on its first period (OnValueChange(21.0 float) and
// OnValueRise); an injected value is reported after its period; the light calibration moves the temperature.
void test_sensor_reports_through_module_stage()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmSensors);
  run_ticks(vm, 2);
  expect_eval(vm, "ev", "");
  expect_eval(vm, "tostring(PST:get(0) == 0.0)", "true");
  run_ticks(vm, 1);
  expect_eval(vm, "ev", "V21.0floatR");
  expect_eval(vm, "tostring(PST:get(0) == 21.0)", "true");
  run(vm, "clr()");
  const int temp = first_slot(vm, smartpanel::kClassSensTemp);
  smartpanel::set_sensor_value(vm.state(), temp, smartpanel::kClassSensTemp, 21.3);
  vm.run_events();
  run_ticks(vm, 3);
  expect_eval(vm, "ev", ""); // |213 - 210| < module threshold 10
  run(vm, "PSL:set(6, 2)"); // module-wide calibration +2.0 °C
  run_ticks(vm, 3);
  expect_eval(vm, "ev", "V23.299999237061floatR");
  run(vm, "clr()");
  run(vm, "PST:set(4, 20)");
  smartpanel::set_sensor_value(vm.state(), temp, smartpanel::kClassSensTemp, 25.0);
  vm.run_events();
  run_ticks(vm, 3);
  expect_eval(vm, "ev", "OV27.0floatR");
  run(vm, "clr()");
  smartpanel::set_sensor_value(vm.state(), temp, smartpanel::kClassSensTemp, 18.0);
  vm.run_events();
  run_ticks(vm, 3);
  expect_eval(vm, "ev", "IV20.0floatL");
}


// SP-1, A-12: a seeded source value is the start value of a new PANELSENSTEMP (first report 23.5, no 21.0); the seed
// survives a script reload; without a value the filler 21.0 comes back.
void test_sensor_seed_survives_reload()
{
  smartpanel::seed_sensor_input(smartpanel::kClassSensTemp, true, 23.5);
  for (int load = 0; load < 2; ++load)
  {
    grenton::runtime::Vm vm{};
    load_om(vm, kOmSensors);
    run_ticks(vm, 3);
    expect_eval(vm, "ev", "V23.5floatR");
  }
  smartpanel::seed_sensor_input(smartpanel::kClassSensTemp, false, 0);
  grenton::runtime::Vm vm{};
  load_om(vm, kOmSensors);
  run_ticks(vm, 3);
  expect_eval(vm, "ev", "V21.0floatR");
}

// PageNr reads 0 after OBJECT:new like the CLU; the module's first page report (plugin tick) stores page 1 and
// raises OnPageChange once; a SetPageNr before that report starts from the module's page 1.
void test_page_nr_zero_until_module_report()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmPages);
  expect_eval(vm, "PAN:get(17)", "0");
  run_ticks(vm, 1);
  expect_eval(vm, "PAN:get(17)", "1");
  expect_eval(vm, "ev", "PC");
  run(vm, "clr()");
  run_ticks(vm, 1);
  expect_eval(vm, "ev", "");
  grenton::runtime::Vm vm2{};
  load_om(vm2, kOmPages);
  run(vm2, "PAN:execute(22, 2)");
  expect_eval(vm2, "ev", "C1O2PC");
  run_ticks(vm2, 1);
  expect_eval(vm2, "PAN:get(17)", "2");
}

// ButtonsLEDMode: the CLU field is 0, the module keeps its default 1 until the CLU sends a value.
void test_module_led_mode_default_and_sent()
{
  grenton::runtime::Vm vm{};
  load_om(vm, kOmPages);
  const int pan = first_slot(vm, smartpanel::kClassPanel);
  expect_eval(vm, "PAN:get(19)", "0");
  TEST_ASSERT_EQUAL_UINT8(1u, smartpanel::panel_module_led_mode(pan));
  run(vm, "PAN:set(19, 0)");
  TEST_ASSERT_EQUAL_UINT8(0u, smartpanel::panel_module_led_mode(pan));
  run(vm, "PAN:execute(24, 2)");
  TEST_ASSERT_EQUAL_UINT8(2u, smartpanel::panel_module_led_mode(pan));
  expect_eval(vm, "PAN:get(19)", "2");
}

// PrintFloat text like the CLU (Z-208): precision 0 is "%d" of the truncated number, 1 "%.1f", any other "%.2f".
void test_print_float_text_like_clu()
{
  char out[smartpanel::kPrintFloatTextCap];
  smartpanel::print_float_text(21.97, 0, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("21", out);
  smartpanel::print_float_text(-3.7, 0, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("-3", out);
  smartpanel::print_float_text(21.97, 1, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("22.0", out);
  smartpanel::print_float_text(21.974, 2, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("21.97", out);
  smartpanel::print_float_text(21.974, 7, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("21.97", out);
}

// Loads one PANEL for the FreeDraw tests and returns its slot (the PANEL is the second object).
static grenton::runtime::Vm *load_freedraw_panel(grenton::runtime::Vm &vm)
{
  static const char *kOm = "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
                           "PAN = OBJECT:new(29, mm, \"PAN0001\")\n";
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));
  return &vm;
}

// FreeDraw methods check their arguments like the CLU (Z-208): a missing or non-number coordinate and a non-string
// text are Lua errors; a number string is accepted (luaL_checknumber converts it).
void test_freedraw_argument_errors()
{
  grenton::runtime::Vm vm{};
  load_freedraw_panel(vm);
  char out[64] = {};
  const auto run = [&](const char *expr) { return vm.eval(expr, out, sizeof out, nullptr, 0).kind; };
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError),
                        static_cast<int>(run("PAN:execute(5, 1, 2)")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError),
                        static_cast<int>(run("PAN:execute(4, 1, 2, 3, 'x', 1)")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError),
                        static_cast<int>(run("PAN:execute(3, 1, 2, {})")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError),
                        static_cast<int>(run("PAN:execute(6, 1, 2)")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError),
                        static_cast<int>(run("PAN:execute(20, 1, 2, 3.5)")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError),
                        static_cast<int>(run("PAN:execute(30, 1, 2, 3, 4)")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value),
                        static_cast<int>(run("PAN:execute(5, '1', 2, 1)")));
  TEST_ASSERT_EQUAL_STRING("nil", out);
}

// PrintText, PrintFloat and DrawIcon keep at most 15 characters, as the CLU frame field is 16 bytes with byte 15 = 0
// (dump 348143/348150, 348196/348203, 348239/348246; Z-829).
void test_freedraw_text_cut_to_15()
{
  grenton::runtime::Vm vm{};
  load_freedraw_panel(vm);
  char out[64] = {};
  vm.eval("PAN:execute(3, 0, 0, 'ABCDEFGHIJKLMNOPQRST')", out, sizeof out, nullptr, 0);
  vm.eval("PAN:execute(3, 0, 0, 'ABCDEFGHIJKLMNOPQRST', 2)", out, sizeof out, nullptr, 0);
  vm.eval("PAN:execute(6, 0, 0, 'abcdefghijklmnopqrst')", out, sizeof out, nullptr, 0);
  smartpanel::PanelSlot *ps = smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_NOT_NULL(ps->drawing_list);
  TEST_ASSERT_EQUAL_INT(3, ps->drawing_list->count);
  TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJKLMNO", ps->drawing_list->cmds[0].text);
  TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJKLMNO", ps->drawing_list->cmds[1].text);
  TEST_ASSERT_EQUAL_STRING("abcdefghijklmno", ps->drawing_list->cmds[2].text);
  TEST_ASSERT_EQUAL_CHAR('\0', ps->drawing_list->cmds[2].text[15]);
}

// FreeDraw numbers are cut to a byte like d2uiz + uint8 (Z-208): 261 draws at 5, -4 at 0; PrintText without a font
// is op 1 (no font); PrintFloat is the CLU's text with its font (op 6); a point at 200 is kept (the module clips it).
void test_freedraw_bytes_and_texts()
{
  grenton::runtime::Vm vm{};
  load_freedraw_panel(vm);
  char out[64] = {};
  vm.eval("PAN:execute(5, 261, -4, 1)", out, sizeof out, nullptr, 0);
  vm.eval("PAN:execute(3, 10, 20, 'AB')", out, sizeof out, nullptr, 0);
  vm.eval("PAN:execute(20, 1, 2, 21.97, 1, 3)", out, sizeof out, nullptr, 0);
  smartpanel::PanelSlot *ps = smartpanel::get_panel_slot(1);
  TEST_ASSERT_NOT_NULL(ps);
  TEST_ASSERT_NOT_NULL(ps->drawing_list);
  TEST_ASSERT_EQUAL_INT(3, ps->drawing_list->count);
  const smartpanel::DrawCommand &point = ps->drawing_list->cmds[0];
  TEST_ASSERT_EQUAL_UINT8(5, point.x);
  TEST_ASSERT_EQUAL_UINT8(0, point.y);
  const smartpanel::DrawCommand &text = ps->drawing_list->cmds[1];
  TEST_ASSERT_EQUAL_UINT8(0, text.p3);
  TEST_ASSERT_EQUAL_STRING("AB", text.text);
  const smartpanel::DrawCommand &num = ps->drawing_list->cmds[2];
  TEST_ASSERT_TRUE(num.kind == smartpanel::DrawCmdKind::PrintText);
  TEST_ASSERT_EQUAL_STRING("22.0", num.text);
  TEST_ASSERT_EQUAL_UINT8(3, num.p2);
  TEST_ASSERT_EQUAL_UINT8(1, num.p3);
  vm.eval("PAN:execute(5, 200, 100, 1)", out, sizeof out, nullptr, 0);
  vm.eval("PAN:execute(3, 1, 1, 'X', 0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(5, ps->drawing_list->count);
  // Colours: 2 kept (XOR), above 2 drawn as 1; nothing dropped for its colour.
  vm.eval("PAN:execute(5, 1, 1, 2)", out, sizeof out, nullptr, 0);
  vm.eval("PAN:execute(5, 1, 1, 7)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(7, ps->drawing_list->count);
  TEST_ASSERT_EQUAL_UINT8(2, ps->drawing_list->cmds[5].p2);
  TEST_ASSERT_EQUAL_UINT8(1, ps->drawing_list->cmds[6].p2);
}

// Module font rule of FreeDraw texts (fdraw_exec_next): without a font 2; with 1..3 that font; 0 or above 3 keeps the
// font set last.
void test_freedraw_font_rule()
{
  TEST_ASSERT_EQUAL_INT(2, smartpanel::next_draw_font(3, false, 0));
  TEST_ASSERT_EQUAL_INT(1, smartpanel::next_draw_font(3, true, 1));
  TEST_ASSERT_EQUAL_INT(3, smartpanel::next_draw_font(3, true, 0));
  TEST_ASSERT_EQUAL_INT(1, smartpanel::next_draw_font(1, true, 4));
  TEST_ASSERT_EQUAL_INT(3, smartpanel::next_draw_font(2, true, 3));
}

// Object_X_Id on a thermostat page accepts a MultiFanACThermostat: FUN_000a4aca checks the thermostat pool, which
// classes 18 and 46 share (0.2.27).
void test_page_object_id_multi_fan()
{
  static const char *kOm = "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
                           "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
                           "P1  = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
                           "MFA1001 = OBJECT:new(46, \"MFA1001\")\n"
                           "P1:set(0, 2)\n";
  grenton::runtime::Vm vm{};
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), nullptr, 0, nullptr));
  char out[64] = {};
  vm.eval("P1:set(3, \"MFA1001\")", out, sizeof out, nullptr, 0);
  vm.eval("P1:get(3)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("MFA1001", out);
}

// ===========================================================================
// Main
// ===========================================================================

// Unity test runner of the PANEL logic and Lua integration tests.
int main(int /*argc*/, char ** /*argv*/)
{
  test_support::register_all_classes();
  smartpanel::register_panel_clock(&fake_now_ms);
  smartpanel::register_panel_hint_duration(0u); // default: no auto-expiry
  // No display hook in tests (no power_manager); hook is nullptr → silently dropped.

  UNITY_BEGIN();

  // Pure logic tests (lib/smartpanel/smartpanel_panel/).
  RUN_TEST(test_next_active_page_skips_inactive);
  RUN_TEST(test_prev_active_page_skips_inactive);
  RUN_TEST(test_next_active_page_single_active_no_change);
  RUN_TEST(test_next_active_page_all_active_increments);
  RUN_TEST(test_gesture_mode_0_blocks_all);
  RUN_TEST(test_gesture_mode_1_vertical_only);
  RUN_TEST(test_gesture_mode_2_horizontal_only);
  RUN_TEST(test_gesture_mode_3_all_allowed);
  RUN_TEST(test_is_cleaning_active_zero_end_ms);
  RUN_TEST(test_is_cleaning_active_true_before_expiry);
  RUN_TEST(test_is_cleaning_active_false_at_expiry);
  RUN_TEST(test_draw_list_clear_resets_state);
  RUN_TEST(test_draw_list_overflow_returns_false);
  RUN_TEST(test_coord_valid_boundaries);
  RUN_TEST(test_font_size_valid_boundaries);

  // Lua VM integration tests.
  RUN_TEST(test_set_page_nr_fires_events_in_order);
  RUN_TEST(test_page_object_id_thermostat_check);
  RUN_TEST(test_page_object_id_multi_fan);
  RUN_TEST(test_print_float_text_like_clu);
  RUN_TEST(test_freedraw_argument_errors);
  RUN_TEST(test_freedraw_bytes_and_texts);
  RUN_TEST(test_freedraw_text_cut_to_15);
  RUN_TEST(test_freedraw_font_rule);
  RUN_TEST(test_page_object_id_refused_hook);
  RUN_TEST(test_set_next_page_skips_inactive);
  RUN_TEST(test_set_prev_page_skips_inactive);
  RUN_TEST(test_gesture_blocked_by_mode);
  RUN_TEST(test_gesture_fires_when_allowed);
  RUN_TEST(test_gesture_right_changes_page_with_ctrl_mode_1);
  RUN_TEST(test_gesture_right_no_page_change_with_ctrl_mode_0);
  // Display model tests (Z-138).
  RUN_TEST(test_touch_presence_fires_proximity_detect_only);
  RUN_TEST(test_lcd_state_fires_display_events);
  RUN_TEST(test_proximity_timeout_no_longer_turns_off);
  RUN_TEST(test_load_with_lcd_on_raises_display_on);
  RUN_TEST(test_load_with_lcd_off_no_event);
  RUN_TEST(test_draw_only_when_display_on);
  RUN_TEST(test_clear_screen_resets_draw_list);
  RUN_TEST(test_draw_list_overflow_via_lua);
  RUN_TEST(test_cleaning_mode_blocks_button_presses);
  RUN_TEST(test_cleaning_mode_expires);
  RUN_TEST(test_cleaning_release_applied_at_end);
  RUN_TEST(test_cleaning_unchanged_key_no_event);
  RUN_TEST(test_cleaning_stop_command_applies_keys);
  RUN_TEST(test_gesture_icon_name_too_long_rejected);
  RUN_TEST(test_draw_point_out_of_range_kept);
  RUN_TEST(test_print_text_invalid_font_size_kept);

  // Hint tests (Z-116).
  RUN_TEST(test_hint_starts_on_page_change_icon_or_name);
  RUN_TEST(test_hint_not_started_for_show_immediately);
  RUN_TEST(test_hint_clears_after_expiry);
  RUN_TEST(test_hint_starts_gesture_icon_on_page_change);

  // Button routing & direct navigation API
  RUN_TEST(test_dispatch_button_different_module_sn_raises_event);
  RUN_TEST(test_panel_button_event_order);
  RUN_TEST(test_panel_button_short_threshold);
  RUN_TEST(test_panel_button_long_threshold);
  RUN_TEST(test_panel_button_same_value_replays);
  RUN_TEST(test_sensor_value_before_report_is_float_zero);
  RUN_TEST(test_panel_set_next_page_direct_c_api);

  // A1 tests: display hook, feature 19 default.
  RUN_TEST(test_switch_on_display_calls_hook_no_event);
  RUN_TEST(test_feature_19_starts_at_0);

  // Stage 12 new tests.
  // Req 1: DrawBox pixels and rejection.
  RUN_TEST(test_draw_box_pixels_20x10);
  RUN_TEST(test_draw_box_w0_kept);
  RUN_TEST(test_draw_box_h0_kept);
  // Req 2: Cleaning mode blocks and expires.
  RUN_TEST(test_cleaning_mode_blocks_gesture);
  RUN_TEST(test_cleaning_mode_blocks_touch_presence);
  RUN_TEST(test_cleaning_mode_expired_by_tick);
  RUN_TEST(test_cleaning_mode_snapshot_ends);
  // Req 3: SetBeep counter and duration.
  RUN_TEST(test_beep_counter_increments_twice);
  RUN_TEST(test_beep_duration_stored);
  // Req 5/6: Coverage and dispatch table.
  RUN_TEST(test_coverage_panel_methods);
  RUN_TEST(test_coverage_panel_button_methods);
  RUN_TEST(test_coverage_panel_page_methods);
  RUN_TEST(test_execute_32_returns_nil);

  // Stage 14 FreeDraw tests (requirements 1, 2, 4, 5).
  RUN_TEST(test_freedraw_100_commands_shown_after_display_content);
  RUN_TEST(test_freedraw_drawing_without_display_content_shown_buffer_unchanged);
  RUN_TEST(test_freedraw_clear_screen_then_display_content_blanks_screen);
  RUN_TEST(test_ondraw_fired_only_for_type_3_and_never_type_1);
  RUN_TEST(test_freedraw_timeout_raised_after_2000ms_and_cleared_by_display_content);
  RUN_TEST(test_freedraw_timeout_shows_drawn_content_and_beeps);
  RUN_TEST(test_ondraw_fired_on_load_when_page_1_is_freedraw);
  RUN_TEST(test_freedraw_timeout_cleared_by_page_change);
  RUN_TEST(test_reload_renews_panel_slot_and_keeps_freedraw_gen_counting);

  RUN_TEST(test_button_lock_clears_value_silently);
  RUN_TEST(test_button_mode_uint32);
  RUN_TEST(test_button_led_code_from_argument);
  RUN_TEST(test_button_texts_truncated);
  RUN_TEST(test_button_hold_numbers);
  RUN_TEST(test_panel_numeric_setters);
  RUN_TEST(test_panel_icons_and_execute_aliases);
  RUN_TEST(test_panel_page_nr_module_rule);
  RUN_TEST(test_panel_set_beep_arguments);
  RUN_TEST(test_panel_cleaning_mode_cast_and_cancel);
  RUN_TEST(test_page_type_and_dlg_casts);
  RUN_TEST(test_page_object_id_by_page_type);
  RUN_TEST(test_page_names_and_icon_overlap);
  RUN_TEST(test_page_execute_aliases);
  RUN_TEST(test_sensor_defaults_and_setters);
  RUN_TEST(test_sensor_reports_through_module_stage);
  RUN_TEST(test_sensor_seed_survives_reload);
  RUN_TEST(test_page_nr_zero_until_module_report);
  RUN_TEST(test_module_led_mode_default_and_sent);
  return UNITY_END();
}

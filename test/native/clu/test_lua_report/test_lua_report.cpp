// Purpose: native tests of the Lua engine's project report state, lib/clu/clu_engine_core/src/lua_report.h.
// Run: bash .claude/skills/openclu-coding/test.sh test_lua_report

#include <unity.h>

#include "lua_report.h"

using grenton::runtime::lua_report::Input;
using grenton::runtime::lua_report::load_error_id;
using grenton::runtime::lua_report::map;
using grenton::runtime::lua_report::State;

namespace
{

// A project running normally: files usable, loaded, Vm ready, 12 objects.
Input running()
{
  Input in;
  in.files_ok = true;
  in.loaded = true;
  in.vm_open = true;
  in.vm_ready = true;
  in.vm_objects = 12;
  return in;
}

// The same state in the emergency script (ready per the Vm, no objects).
Input in_emergency()
{
  Input in = running();
  in.emergency = true;
  in.vm_objects = 0;
  return in;
}

} // namespace

// No shared state.
void setUp() {}

// No shared state.
void tearDown() {}

// The case seen on the KC868-A2v3: a loaded project reads loaded and ready, not the empty report.
void test_running_project_reports_true_state()
{
  const State s = map(running());
  TEST_ASSERT_TRUE(s.loaded);
  TEST_ASSERT_FALSE(s.emergency);
  TEST_ASSERT_TRUE(s.ready);
  TEST_ASSERT_EQUAL_STRING("none", s.load_error);
  TEST_ASSERT_EQUAL_UINT16(12, s.objects);
}

// Default input (before the Vm opens): nothing loaded, no files.
void test_before_open_reports_nothing_loaded()
{
  const State s = map(Input{});
  TEST_ASSERT_FALSE(s.loaded);
  TEST_ASSERT_FALSE(s.emergency);
  TEST_ASSERT_FALSE(s.ready);
  TEST_ASSERT_EQUAL_STRING("no_files", s.load_error);
  TEST_ASSERT_EQUAL_UINT16(0, s.objects);
}

// `loaded` follows the snapshot value even while OnInit has not run: loaded and not ready.
void test_loaded_before_on_init_is_not_ready()
{
  Input in = running();
  in.vm_ready = false;
  const State s = map(in);
  TEST_ASSERT_TRUE(s.loaded);
  TEST_ASSERT_FALSE(s.ready);
}

// A closed Vm is never ready and has no objects, whatever its last values were.
void test_closed_vm_not_ready_no_objects()
{
  Input in = running();
  in.vm_open = false;
  in.loaded = false;
  const State s = map(in);
  TEST_ASSERT_FALSE(s.loaded);
  TEST_ASSERT_FALSE(s.ready);
  TEST_ASSERT_EQUAL_UINT16(0, s.objects);
}

// Emergency mode: loaded and emergency both true, as in lua_loaded / lua_emergency.
void test_emergency_is_loaded_and_emergency()
{
  const State s = map(in_emergency());
  TEST_ASSERT_TRUE(s.loaded);
  TEST_ASSERT_TRUE(s.emergency);
  TEST_ASSERT_TRUE(s.ready);
  TEST_ASSERT_EQUAL_STRING("load_error", s.load_error);
}

// Each emergency cause has its id; read_error wins over gate_float.
void test_emergency_cause_ids()
{
  Input in = in_emergency();
  TEST_ASSERT_EQUAL_STRING("load_error", load_error_id(in));
  in.gate_float = true;
  TEST_ASSERT_EQUAL_STRING("gate_modbus_float", load_error_id(in));
  in.read_error = true;
  TEST_ASSERT_EQUAL_STRING("read_error", load_error_id(in));
}

// No MAIN.LUA stored has its own id; read_error still wins, and outside emergency mode it is no failure (A-130).
void test_no_project_id()
{
  Input in = in_emergency();
  in.no_project = true;
  TEST_ASSERT_EQUAL_STRING("no_project", load_error_id(in));
  in.read_error = true;
  TEST_ASSERT_EQUAL_STRING("read_error", load_error_id(in));
  in = running();
  in.no_project = true;
  TEST_ASSERT_EQUAL_STRING("none", load_error_id(in));
}

// A cause left over from an earlier load is no failure outside emergency mode.
void test_stale_cause_without_emergency_is_none()
{
  Input in = running();
  in.read_error = true;
  in.gate_float = true;
  TEST_ASSERT_EQUAL_STRING("none", load_error_id(in));
}

// A missing file store is named first, also in emergency mode.
void test_no_files_comes_first()
{
  Input in = in_emergency();
  in.files_ok = false;
  in.read_error = true;
  TEST_ASSERT_EQUAL_STRING("no_files", load_error_id(in));
}

// No Vm at start: not loaded, with its own id, not "none" (Z-893); no files still comes first.
void test_no_interpreter_id()
{
  Input in;
  in.files_ok = true;
  in.interpreter_failed = true;
  TEST_ASSERT_EQUAL_STRING("no_interpreter", map(in).load_error);
  in.files_ok = false;
  TEST_ASSERT_EQUAL_STRING("no_files", map(in).load_error);
}

// The emergency script failed too: not loaded, not emergency, with its own id (Z-893); a running emergency script
// keeps its cause.
void test_emergency_failed_id()
{
  Input in;
  in.files_ok = true;
  in.emergency_failed = true;
  const State s = map(in);
  TEST_ASSERT_FALSE(s.loaded);
  TEST_ASSERT_FALSE(s.emergency);
  TEST_ASSERT_EQUAL_STRING("emergency_failed", s.load_error);
  in.emergency = true;
  TEST_ASSERT_EQUAL_STRING("load_error", map(in).load_error);
  in = Input{};
  in.files_ok = true;
  TEST_ASSERT_EQUAL_STRING("none", map(in).load_error);
}

// Object count: negative, zero, just below, at and above the 16-bit limit.
void test_object_count_bounds()
{
  Input in = running();
  in.vm_objects = -1;
  TEST_ASSERT_EQUAL_UINT16(0, map(in).objects);
  in.vm_objects = 0;
  TEST_ASSERT_EQUAL_UINT16(0, map(in).objects);
  in.vm_objects = 0xFFFE;
  TEST_ASSERT_EQUAL_UINT16(0xFFFE, map(in).objects);
  in.vm_objects = 0xFFFF;
  TEST_ASSERT_EQUAL_UINT16(0xFFFF, map(in).objects);
  in.vm_objects = 0x10000;
  TEST_ASSERT_EQUAL_UINT16(0xFFFF, map(in).objects);
}

// Runs every test of this suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_running_project_reports_true_state);
  RUN_TEST(test_before_open_reports_nothing_loaded);
  RUN_TEST(test_loaded_before_on_init_is_not_ready);
  RUN_TEST(test_closed_vm_not_ready_no_objects);
  RUN_TEST(test_emergency_is_loaded_and_emergency);
  RUN_TEST(test_emergency_cause_ids);
  RUN_TEST(test_no_project_id);
  RUN_TEST(test_stale_cause_without_emergency_is_none);
  RUN_TEST(test_no_files_comes_first);
  RUN_TEST(test_no_interpreter_id);
  RUN_TEST(test_emergency_failed_id);
  RUN_TEST(test_object_count_bounds);
  return UNITY_END();
}

// On-demand memory of the Lua plugins (operator 2026-10-13): a script without calendars, SmartPanel
// objects, value objects or Storage takes no plugin memory; each object takes its block when created;
// a reload frees the blocks; Storage is created by its first method and kept over a reload (user data),
// and the snapshot buffers of the host are needed only while something is dirty.
// Run: bash .claude/skills/openclu-coding/test.sh test_object_memory

#include "class_catalog.h"
#include "clu_registry.h"
#include "../../support/registry.h"
#include "object_table.h"
#include "req_eval.h"
#include "../../support/main_lua.h"
#include "object_settings/settings_usr.h"
#include "storage/storage.h"

#include <unity.h>

#include <cstdint>
#include <cstring>

namespace
{

grenton::runtime::Vm g_vm;

// Loads `om` into the shared Vm (reload: every plugin reset hook runs first).
void load(const char *om)
{
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
}

// Evaluates `expr` and returns the text in a static buffer.
const char *eval(const char *expr)
{
  static char out[96];
  out[0] = '\0';
  g_vm.eval(expr, out, sizeof out, nullptr, 0);
  return out;
}

} // namespace

// Unity hook: every test starts without Storage, without SETTINGS.USR records and with an empty script.
void setUp()
{
  clu_objects::storage::clear();
  clu_objects::object_settings::clear();
  load("X = 1\n");
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// A script without plugin objects holds no plugin block.
void test_empty_script_takes_no_plugin_memory()
{
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
  TEST_ASSERT_FALSE(clu_objects::storage::is_dirty());
  TEST_ASSERT_FALSE(clu_objects::object_settings::pending());
}

// Calendars and value objects take one block each (plus one index per table) and a reload frees them.
void test_objects_allocated_on_create_and_freed_on_reload()
{
  load("mm_1 = OBJECT:new(2, 0x05f5e105, 0x19, \"05f5e105\")\n"
       "CAL1 = OBJECT:new(15, 0, 0, \"CAL1001\")\n"
       "CAL2 = OBJECT:new(15, 0, 0, \"CAL1002\")\n"
       "AOUT = OBJECT:new(13, mm_1, 1, \"ANA0807\")\n");
  TEST_ASSERT_EQUAL_size_t(5, object_table::live_blocks()); // 2 calendars + index, 1 AnalogOUT + index
  TEST_ASSERT_EQUAL_STRING("1", eval("CAL2:get(3)"));
  load("X = 2\n");
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
}

// The first update of a calendar stores its CAL record and a runtime change updates it: both wait for the flush.
void test_object_settings_dirty_after_runtime_change()
{
  load("CAL = OBJECT:new(15, 0, 0, \"CAL2001\")\nCAL:set(0, \"00 3 * * 0-6\")\n");
  TEST_ASSERT_TRUE(clu_objects::object_settings::pending());
  clu_objects::object_settings::clear();
  TEST_ASSERT_FALSE(clu_objects::object_settings::pending());
  eval("(function() CAL:set(0, \"15 4 * * 1-5\") return 1 end)()");
  TEST_ASSERT_TRUE(clu_objects::object_settings::pending());
}

// Storage: no store until a method runs; a Set makes it dirty; it survives a reload (user data);
// clear() frees it; an empty snapshot file creates nothing.
void test_storage_store_on_first_use()
{
  load("STO = OBJECT:new(44, \"STO1\")\n");
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
  eval("STO:execute(0, \"a\", 5)");
  TEST_ASSERT_EQUAL_size_t(1, object_table::live_blocks());
  TEST_ASSERT_TRUE(clu_objects::storage::is_dirty());
  load("STO = OBJECT:new(44, \"STO1\")\n");
  TEST_ASSERT_EQUAL_STRING("5", eval("STO:execute(1, \"a\")"));
  clu_objects::storage::clear();
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
  TEST_ASSERT_TRUE(clu_objects::storage::LoadResult::Empty == clu_objects::storage::load_snapshot(nullptr, nullptr, 0));
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
  TEST_ASSERT_FALSE(clu_objects::storage::is_dirty());
}

// Unity runner: registers the plugins and opens the Vm once.
int main()
{
  if (!test_support::register_all_classes() || !g_vm.open(nullptr, nullptr))
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_empty_script_takes_no_plugin_memory);
  RUN_TEST(test_objects_allocated_on_create_and_freed_on_reload);
  RUN_TEST(test_object_settings_dirty_after_runtime_change);
  RUN_TEST(test_storage_store_on_first_use);
  return UNITY_END();
}

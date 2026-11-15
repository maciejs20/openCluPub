// Per-object state of the runtime and the board-sized IO_MODULE_DIN_8 arrays: compact feature cells (16 B for a
// number or a flag, a kFeatureTextCap text only for string features), CLU text truncation at 48 bytes kept, and the
// allocator counters (every block of a script released on reload; a 400-object project), and the fixed Vm blocks
// (object slot table, job pool) from the runtime allocator.  Uses a test class with its own feature table.
// Run: bash .claude/skills/openclu-coding/test.sh test_feature_cells

#include "class_catalog.h"
#include "io_din8/io_din8.h"
#include "req_eval.h"
#include "../../support/main_lua.h"

#include <unity.h>

#include <cstdio>
#include <cstring>
#include <string>

namespace
{

namespace rt = grenton::runtime;

// Class number of the test class (free in the CLU catalogue).
constexpr int kTestClass = 240;

// Features of the test class: a settable number, a settable text, a read-only text and a settable flag.
constexpr grenton::gen::XmlFeature kFeatures[] = {
    {0, "Value", "num", "", "", true, true},
    {1, "Label", "str", "string", "", true, true},
    {2, "Name", "str", "string", "", true, false},
    {3, "Flag", "confirmation", "", "", true, true},
};
// Block of one test object: 4 cells and 2 texts.
constexpr std::size_t kObjectBytes = 4 * sizeof(rt::FeatureCell) + 2 * rt::kFeatureTextCap;

rt::Vm g_vm;
// Blocks counted by the counting allocator below and its byte total.
std::size_t g_alloc_calls = 0;
std::size_t g_release_calls = 0;

// Counting allocator installed for every test: calloc plus a call count.
void *count_allocate(std::size_t bytes, const char *name)
{
  (void)name;
  ++g_alloc_calls;
  return std::calloc(1, bytes);
}

// Counting release of count_allocate().
void count_release(void *ptr)
{
  ++g_release_calls;
  std::free(ptr);
}

// Loads `om` into the shared Vm (a reload frees the blocks of the previous script).
void load(const char *om)
{
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
}

// Evaluates `expr` and returns the text in a static buffer.
const char *eval(const char *expr)
{
  static char out[128];
  out[0] = '\0';
  g_vm.eval(expr, out, sizeof out, nullptr, 0);
  return out;
}

// A script of `n` test objects T1..Tn, each with one event handler when `events` is true.
std::string project(int n, bool events)
{
  std::string om;
  char line[96];
  for (int i = 1; i <= n; ++i)
  {
    std::snprintf(line, sizeof line, "T%d = OBJECT:new(%d, \"T%d\")\n", i, kTestClass, i);
    om += line;
    if (events)
    {
      std::snprintf(line, sizeof line, "T%d:add_event(0, function() end)\n", i);
      om += line;
    }
  }
  return om;
}

} // namespace

// Unity hook: every test starts from an empty script and zeroed call counts.
void setUp()
{
  load("X = 1\n");
  g_alloc_calls = 0;
  g_release_calls = 0;
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// A numeric cell is 16 bytes (also checked by the header's static_assert).
void test_numeric_cell_is_16_bytes()
{
  static_assert(sizeof(rt::FeatureCell) == 16, "cell size");
  TEST_ASSERT_EQUAL_size_t(16, sizeof(rt::FeatureCell));
}

// A cell without text storage reads "" and ignores a text write.
void test_cell_without_text_reads_empty()
{
  rt::FeatureCell cell;
  cell.set_text("abc");
  TEST_ASSERT_EQUAL_STRING("", cell.text());
}

// A 47-byte text is kept whole.
void test_text_47_bytes_kept()
{
  load("T = OBJECT:new(240, \"T\")\n");
  TEST_ASSERT_EQUAL_STRING("47", eval("(function() T:set(1, string.rep(\"a\", 47)) return #T:get(1) end)()"));
}

// A 48-byte text loses its last byte (CLU cell of 48 bytes with the terminator).
void test_text_48_bytes_truncated_to_47()
{
  load("T = OBJECT:new(240, \"T\")\n");
  TEST_ASSERT_EQUAL_STRING("47", eval("(function() T:set(1, string.rep(\"b\", 48)) return #T:get(1) end)()"));
}

// A 49-byte text is truncated to its first 47 bytes.
void test_text_49_bytes_truncated_to_47()
{
  load("T = OBJECT:new(240, \"T\")\n");
  const std::string expected(47, 'c');
  TEST_ASSERT_EQUAL_STRING(expected.c_str(), eval("(function() T:set(1, string.rep(\"c\", 48) .. \"d\") "
                                                  "return T:get(1) end)()"));
}

// Two string features of one object keep separate texts; numbers and flags keep their types.
void test_texts_of_one_object_are_separate()
{
  load("T = OBJECT:new(240, \"T\")\nT:set(1, \"one\")\nT:set(0, 7)\nT:set(3, true)\n");
  TEST_ASSERT_TRUE(rt::write_str_feature(g_vm.state(), 0, 2, "two"));
  TEST_ASSERT_EQUAL_STRING("one", eval("T:get(1)"));
  TEST_ASSERT_EQUAL_STRING("two", eval("T:get(2)"));
  TEST_ASSERT_EQUAL_STRING("7", eval("T:get(0)"));
  TEST_ASSERT_EQUAL_STRING("true", eval("T:get(3)"));
  char out[8];
  TEST_ASSERT_TRUE(rt::read_str_feature(g_vm.state(), 0, 1, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("one", out);
}

// One object takes one counted block of cells and texts; an event takes the list and one refs array.
void test_object_block_and_events_counted()
{
  load("T = OBJECT:new(240, \"T\")\n");
  rt::ObjectMemStats st = rt::object_mem_stats();
  TEST_ASSERT_EQUAL_size_t(1, st.blocks);
  TEST_ASSERT_EQUAL_size_t(kObjectBytes, st.bytes);
  eval("T:add_event(0, function() end)");
  st = rt::object_mem_stats();
  TEST_ASSERT_EQUAL_size_t(3, st.blocks);
  TEST_ASSERT_EQUAL_size_t(3, g_alloc_calls);
}

// Three reloads of the same project leave the same counters; an empty script releases every block.
void test_no_leak_over_three_reloads()
{
  const std::string om = project(5, true);
  load(om.c_str());
  const rt::ObjectMemStats first = rt::object_mem_stats();
  for (int i = 0; i < 3; ++i)
  {
    load(om.c_str());
    const rt::ObjectMemStats again = rt::object_mem_stats();
    TEST_ASSERT_EQUAL_size_t(first.blocks, again.blocks);
    TEST_ASSERT_EQUAL_size_t(first.bytes, again.bytes);
  }
  load("X = 2\n");
  TEST_ASSERT_EQUAL_size_t(0, rt::object_mem_stats().blocks);
  TEST_ASSERT_EQUAL_size_t(0, rt::object_mem_stats().bytes);
  TEST_ASSERT_EQUAL_size_t(g_alloc_calls, g_release_calls);
}

// A generated 400-object project (the CLU object limit, F-02): 400 cell blocks of kObjectBytes through the
// injected allocator, all released by the next load.
void test_400_object_project_statistics()
{
  const std::string om = project(400, false);
  load(om.c_str());
  TEST_ASSERT_EQUAL_STRING("400", eval("(function() T400:set(0, 400) return T400:get(0) end)()"));
  const rt::ObjectMemStats st = rt::object_mem_stats();
  TEST_ASSERT_EQUAL_size_t(400, st.blocks);
  TEST_ASSERT_EQUAL_size_t(400 * kObjectBytes, st.bytes);
  TEST_ASSERT_EQUAL_size_t(400, g_alloc_calls);
  load("X = 3\n");
  TEST_ASSERT_EQUAL_size_t(0, rt::object_mem_stats().blocks);
  TEST_ASSERT_EQUAL_size_t(400, g_release_calls);
}

// The DOUT/DIN per-slot arrays take the board's object slots clamped to 1..kVmSlotCap; the size is fixed once
// register_plugin() allocated them.
void test_io_slot_count_clamped_and_fixed_after_register()
{
  namespace io = modules_objects::io_din8;
  io::set_io_slot_count(0);
  TEST_ASSERT_EQUAL_INT(1, io::io_slot_count());
  io::set_io_slot_count(rt::kVmSlotCap + 1);
  TEST_ASSERT_EQUAL_INT(rt::kVmSlotCap, io::io_slot_count());
  io::set_io_slot_count(64);
  TEST_ASSERT_EQUAL_INT(64, io::io_slot_count());
  TEST_ASSERT_TRUE(io::register_plugin());
  io::set_io_slot_count(10);
  TEST_ASSERT_EQUAL_INT(64, io::io_slot_count());
}

// Names and calls of the runtime allocator below (fixed Vm blocks).
const char *g_runtime_names[5] = {};
std::size_t g_runtime_allocs = 0;
std::size_t g_runtime_releases = 0;

// Runtime allocator recording the block names: calloc.
void *runtime_allocate(std::size_t bytes, const char *name)
{
  if (g_runtime_allocs < 5)
  {
    g_runtime_names[g_runtime_allocs] = name;
  }
  ++g_runtime_allocs;
  return std::calloc(1, bytes);
}

// Release of runtime_allocate().
void runtime_release(void *ptr)
{
  ++g_runtime_releases;
  std::free(ptr);
}

// Runtime allocator that has no memory.
void *runtime_refuse(std::size_t, const char *)
{
  return nullptr;
}

// The fixed blocks of a Vm (the object slot table at open, the job pool, its jobs and its req: answers at the first
// script) come from
// the runtime allocator, not from the per-object one, and are released with the Vm; a refused slot table makes open()
// fail (Z-515: the host keeps its memory reserve for them too).
void test_runtime_blocks_from_runtime_allocator()
{
  rt::set_runtime_allocator(runtime_allocate, runtime_release);
  g_runtime_allocs = 0;
  g_runtime_releases = 0;
  const std::size_t object_calls = g_alloc_calls;
  {
    rt::Vm vm;
    vm.set_object_slots(8);
    TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
    TEST_ASSERT_EQUAL_size_t(1, g_runtime_allocs);
    TEST_ASSERT_EQUAL_STRING("object slots", g_runtime_names[0]);
    const char *om = "x = 1\n";
    TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
    TEST_ASSERT_EQUAL_size_t(4, g_runtime_allocs);
    TEST_ASSERT_EQUAL_STRING("job pool", g_runtime_names[1]);
    TEST_ASSERT_EQUAL_STRING("jobs", g_runtime_names[2]);
    TEST_ASSERT_EQUAL_STRING("req answers", g_runtime_names[3]);
  }
  TEST_ASSERT_EQUAL_size_t(4, g_runtime_releases);
  TEST_ASSERT_EQUAL_size_t(object_calls, g_alloc_calls);
  rt::set_runtime_allocator(runtime_refuse, runtime_release);
  {
    rt::Vm vm;
    TEST_ASSERT_FALSE(vm.open(nullptr, nullptr));
  }
  rt::set_runtime_allocator(nullptr, nullptr);
}

// Unity runner: registers the test class, installs the counting allocator and opens the Vm once.
int main()
{
  rt::ClassPlugin plugin;
  plugin.class_id = kTestClass;
  plugin.name = "TEST_CELLS";
  plugin.features = kFeatures;
  plugin.feature_count = sizeof kFeatures / sizeof kFeatures[0];
  rt::set_object_allocator(count_allocate, count_release);
  if (!rt::register_class(plugin) || !g_vm.open(nullptr, nullptr))
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_numeric_cell_is_16_bytes);
  RUN_TEST(test_cell_without_text_reads_empty);
  RUN_TEST(test_text_47_bytes_kept);
  RUN_TEST(test_text_48_bytes_truncated_to_47);
  RUN_TEST(test_text_49_bytes_truncated_to_47);
  RUN_TEST(test_texts_of_one_object_are_separate);
  RUN_TEST(test_object_block_and_events_counted);
  RUN_TEST(test_no_leak_over_three_reloads);
  RUN_TEST(test_400_object_project_statistics);
  RUN_TEST(test_io_slot_count_clamped_and_fixed_after_register);
  RUN_TEST(test_runtime_blocks_from_runtime_allocator);
  return UNITY_END();
}

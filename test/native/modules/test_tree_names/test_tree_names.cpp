// Tree names of om.lua (F-45): parsing of `-- NAME_IO` comments on lines copied from the om.lua of
// docs/non-free/grentonProjekt/test.omp (with its repeated block after the second `-- NAME_CLU`), malformed
// lines, table limits, naming of module elements, the Lua class of the port objects and the module
// elements the Vm reports after a load.
// Run: bash .claude/skills/openclu-coding/test.sh test_tree_names

#include <unity.h>

#include "grenton_devices.h"
#include "clu_registry.h"
#include "../../support/registry.h"
#include "req_eval.h"
#include "../../support/main_lua.h"
#include "tree_names.h"

#include <cstdio>
#include <cstring>
#include <string>

using grenton::tree_names::Element;
using grenton::tree_names::Entry;
using grenton::tree_names::Named;
using grenton::tree_names::ParseStats;

namespace
{

// Copied from `unzip -p docs/non-free/grentonProjekt/test.omp '*om.lua'`: the first block (lines 12-23, the
// DIN lines and the voltage line) and the start of the repeated block after the second NAME_CLU.
const char kOm[] =
    "CLU100000002 = OBJECT:new(0, 0xA4D0B2E, \"CLU100000002\")\n"
    "-- NAME_CLU CLU100000002=CLU100000002\n"
    "\n"
    "-- MODULES\n"
    "mm_100000003 = OBJECT:new(2, 0x05f5e103, 0x1e, \"05f5e103\") -- 100000003 02 02\n"
    "\n"
    "-- IO_MODULES\n"
    " DOU8676 = OBJECT:new(4, mm_100000003, 0, \"DOU8676\")\n"
    "-- NAME_IO x100000003_DOUT_01=DOU8676\n"
    " DOU1072 = OBJECT:new(4, mm_100000003, 1, \"DOU1072\")\n"
    "-- NAME_IO x100000003_DOUT_02=DOU1072\n"
    " DIN1314 = OBJECT:new(3, mm_100000003, 0, \"DIN1314\")\n"
    "-- NAME_IO x100000003_DIN_01=DIN1314\n"
    " DIN5227 = OBJECT:new(3, mm_100000003, 1, \"DIN5227\")\n"
    "-- NAME_IO x100000003_DIN_02=DIN5227\n"
    " POW7118 = OBJECT:new(12, mm_100000003, 0, \"POW7118\")\n"
    "-- NAME_IO x100000003_PowerSupplyVoltage_01=POW7118\n"
    "\n"
    "CLU100000002 = OBJECT:new(0, 0xA4D0B2E, \"CLU100000002\")\n"
    "-- NAME_CLU CLU100000002=CLU100000002\n"
    " DOU8676 = OBJECT:new(4, mm_100000003, 0, \"DOU8676\")\n"
    "-- NAME_IO x100000003_DOUT_01=DOU8676\n"
    " DOU1072 = OBJECT:new(4, mm_100000003, 1, \"DOU1072\")\n"
    "-- NAME_IO x100000003_DOUT_02=DOU1072\n";

// Elements of a test source: a fixed array.
struct ElementList
{
  const Element *items;
  std::size_t count;
};

// ElementSource over an ElementList.
bool list_source(void *ctx, std::size_t index, Element &out)
{
  const ElementList *list = static_cast<const ElementList *>(ctx);
  if (index >= list->count)
  {
    return false;
  }
  out = list->items[index];
  return true;
}

} // namespace

void setUp() {}
void tearDown() {}

// The real block: five pairs, the repeated block counts as duplicates, NAME_CLU is not an IO name.
void test_parse_real_block_with_repeat()
{
  Entry table[16];
  const ParseStats st = grenton::tree_names::parse(kOm, table, 16);
  TEST_ASSERT_EQUAL_UINT(5, st.count);
  TEST_ASSERT_EQUAL_UINT(7, st.lines);
  TEST_ASSERT_EQUAL_UINT(2, st.duplicates);
  TEST_ASSERT_EQUAL_UINT(0, st.conflicts);
  TEST_ASSERT_EQUAL_UINT(0, st.malformed);
  TEST_ASSERT_EQUAL_UINT(0, st.overflow);
  TEST_ASSERT_EQUAL_STRING("x100000003_DIN_01", grenton::tree_names::find(table, st.count, "DIN1314"));
  TEST_ASSERT_EQUAL_STRING("x100000003_DOUT_02", grenton::tree_names::find(table, st.count, "DOU1072"));
  TEST_ASSERT_EQUAL_STRING("x100000003_PowerSupplyVoltage_01", grenton::tree_names::find(table, st.count, "POW7118"));
  TEST_ASSERT_NULL(grenton::tree_names::find(table, st.count, "CLU100000002"));
}

// A symbol without its comment has no name.
void test_missing_comment_has_no_name()
{
  const char om[] = " DIN9193 = OBJECT:new(3, mm_100000003, 7, \"DIN9193\")\n"
                    " DIN1314 = OBJECT:new(3, mm_100000003, 0, \"DIN1314\")\n"
                    "-- NAME_IO x100000003_DIN_01=DIN1314\n";
  Entry table[4];
  const ParseStats st = grenton::tree_names::parse(om, table, 4);
  TEST_ASSERT_EQUAL_UINT(1, st.count);
  TEST_ASSERT_NULL(grenton::tree_names::find(table, st.count, "DIN9193"));
}

// Malformed lines are counted and skipped; CRLF, leading spaces and trailing spaces are accepted.
void test_malformed_lines_and_line_ends()
{
  const char om[] = "-- NAME_IO x100000003_DIN_01\n"            // no '='
                    "-- NAME_IO =DIN1314\n"                      // empty name
                    "-- NAME_IO x100000003_DIN_01=\n"            // empty symbol
                    "-- NAME_IO x2 DIN=DIN1314\n"                // space in the name
                    "-- NAME_IO a=b=c\n"                         // second '='
                    "-- NAME_IOx=y\n"                            // not the prefix
                    "--NAME_IO x=y\n"                            // not the prefix
                    "  -- NAME_IO x100000003_DIN_02=DIN5227  \r\n" // accepted
                    "-- NAME_IO x100000003_DIN_03=DIN0879";       // last line without LF
  Entry table[8];
  const ParseStats st = grenton::tree_names::parse(om, table, 8);
  TEST_ASSERT_EQUAL_UINT(7, st.lines);
  TEST_ASSERT_EQUAL_UINT(5, st.malformed);
  TEST_ASSERT_EQUAL_UINT(2, st.count);
  TEST_ASSERT_EQUAL_STRING("x100000003_DIN_02", grenton::tree_names::find(table, st.count, "DIN5227"));
  TEST_ASSERT_EQUAL_STRING("x100000003_DIN_03", grenton::tree_names::find(table, st.count, "DIN0879"));
}

// Length limits: exactly at the limit is accepted, one more is malformed.
void test_length_limits()
{
  char om[256];
  const std::string name_ok(grenton::tree_names::kNameMax, 'n');
  const std::string sym_ok(grenton::tree_names::kSymbolMax, 's');
  std::snprintf(om, sizeof om, "-- NAME_IO %s=%s\n-- NAME_IO %sx=A\n-- NAME_IO B=%sx\n", name_ok.c_str(),
                sym_ok.c_str(), name_ok.c_str(), sym_ok.c_str());
  Entry table[4];
  const ParseStats st = grenton::tree_names::parse(om, table, 4);
  TEST_ASSERT_EQUAL_UINT(1, st.count);
  TEST_ASSERT_EQUAL_UINT(2, st.malformed);
  TEST_ASSERT_EQUAL_STRING(name_ok.c_str(), grenton::tree_names::find(table, 1, sym_ok));
}

// A symbol named twice differently keeps the first name; a full table counts the rest as overflow.
void test_conflict_and_overflow()
{
  const char om[] = "-- NAME_IO first=DIN1\n"
                    "-- NAME_IO second=DIN1\n"
                    "-- NAME_IO b=DIN2\n"
                    "-- NAME_IO c=DIN3\n";
  Entry table[2];
  const ParseStats st = grenton::tree_names::parse(om, table, 2);
  TEST_ASSERT_EQUAL_UINT(2, st.count);
  TEST_ASSERT_EQUAL_UINT(1, st.conflicts);
  TEST_ASSERT_EQUAL_UINT(1, st.overflow);
  TEST_ASSERT_EQUAL_STRING("first", grenton::tree_names::find(table, st.count, "DIN1"));
  TEST_ASSERT_NULL(grenton::tree_names::find(table, st.count, "DIN3"));
}

// Table size for a load: every valid pair (the repeated block of the test project counted again, malformed lines
// not), capped at the limit; a text without pairs needs none.
void test_entry_bound()
{
  const char om[] = "-- NAME_IO first=DIN1\n"
                    "-- NAME_IO first=DIN1\n"
                    "-- NAME_IO broken\n"
                    "-- NAME_IO b=DIN2\n";
  TEST_ASSERT_EQUAL_UINT(3, grenton::tree_names::entry_bound(om, 64));
  TEST_ASSERT_EQUAL_UINT(3, grenton::tree_names::entry_bound(om, 3));
  TEST_ASSERT_EQUAL_UINT(2, grenton::tree_names::entry_bound(om, 2));
  TEST_ASSERT_EQUAL_UINT(0, grenton::tree_names::entry_bound("CLU1 = OBJECT:new(0)\n", 64));
  TEST_ASSERT_EQUAL_UINT(0, grenton::tree_names::entry_bound("", 64));
  Entry table[3];
  const ParseStats st = grenton::tree_names::parse(om, table, grenton::tree_names::entry_bound(om, 64));
  TEST_ASSERT_EQUAL_UINT(2, st.count);
  TEST_ASSERT_EQUAL_UINT(0, st.overflow);
}

// Compares two parse results field by field.
void assert_same_stats(const ParseStats &want, const ParseStats &got)
{
  TEST_ASSERT_EQUAL_UINT(want.count, got.count);
  TEST_ASSERT_EQUAL_UINT(want.lines, got.lines);
  TEST_ASSERT_EQUAL_UINT(want.duplicates, got.duplicates);
  TEST_ASSERT_EQUAL_UINT(want.conflicts, got.conflicts);
  TEST_ASSERT_EQUAL_UINT(want.malformed, got.malformed);
  TEST_ASSERT_EQUAL_UINT(want.overflow, got.overflow);
}

// Streaming: the test project fed in chunks of 1..40 bytes (split anywhere, also inside CRLF) gives the same table and
// counters as the whole text, also into a bounded table of 3 rows (2 pairs overflow).
void test_collector_chunks_equal_whole_text()
{
  const std::string om = std::string(kOm) + "  -- NAME_IO crlf_name=CRLF1  \r\n-- NAME_IO last=LAST1";
  for (const std::size_t cap : {std::size_t{16}, std::size_t{3}})
  {
    Entry whole[16];
    const ParseStats want = grenton::tree_names::parse(om, whole, cap);
    for (std::size_t step = 1; step <= 40; ++step)
    {
      Entry table[16];
      grenton::tree_names::Collector c(table, cap);
      for (std::size_t at = 0; at < om.size(); at += step)
      {
        c.feed(std::string_view(om).substr(at, step));
      }
      c.finish();
      assert_same_stats(want, c.stats());
      for (std::size_t i = 0; i < want.count; ++i)
      {
        TEST_ASSERT_EQUAL_STRING(whole[i].symbol, table[i].symbol);
        TEST_ASSERT_EQUAL_STRING(whole[i].name, table[i].name);
      }
    }
  }
  Entry table[16];
  const ParseStats st = grenton::tree_names::parse(om, table, 16);
  TEST_ASSERT_EQUAL_UINT(7, st.count);
  TEST_ASSERT_EQUAL_STRING("crlf_name", grenton::tree_names::find(table, st.count, "CRLF1"));
  TEST_ASSERT_EQUAL_STRING("last", grenton::tree_names::find(table, st.count, "LAST1"));
  Entry small[3];
  const ParseStats bounded = grenton::tree_names::parse(om, small, 3);
  TEST_ASSERT_EQUAL_UINT(3, bounded.count);
  TEST_ASSERT_EQUAL_UINT(4, bounded.overflow);
}

// Line buffer: a line of exactly kLineMax kept bytes is parsed (here malformed: the name is too long), one byte more
// with the prefix is malformed without being kept, a long line without the prefix is ignored, and the next line parses.
// Leading spaces do not count against the buffer.  A counting collector (no table) counts valid pairs as overflow.
void test_collector_long_lines()
{
  const std::string prefix = "-- NAME_IO ";
  const std::string at_limit = prefix + std::string(grenton::tree_names::kLineMax - prefix.size() - 2, 'n') + "=S";
  const std::string over = at_limit + "x";
  const std::string other(300, 'z');
  const std::string om = "        " + at_limit + "\n" + over + "\n" + other + "\n-- NAME_IO ok=DIN1\n";
  Entry table[4];
  grenton::tree_names::Collector c(table, 4);
  c.feed(om);
  c.finish();
  TEST_ASSERT_EQUAL_UINT(3, c.stats().lines);
  TEST_ASSERT_EQUAL_UINT(2, c.stats().malformed);
  TEST_ASSERT_EQUAL_UINT(1, c.stats().count);
  TEST_ASSERT_EQUAL_STRING("ok", grenton::tree_names::find(table, 1, "DIN1"));
  grenton::tree_names::Collector counting(nullptr, 0);
  counting.feed(kOm);
  counting.finish();
  TEST_ASSERT_EQUAL_UINT(7, counting.stats().overflow);
  TEST_ASSERT_EQUAL_UINT(0, counting.stats().count);
}

// An empty file and a file of one LF give no lines; finish() without a pending line adds nothing.
void test_collector_empty()
{
  Entry table[2];
  grenton::tree_names::Collector c(table, 2);
  c.finish();
  c.feed("\n");
  c.finish();
  TEST_ASSERT_EQUAL_UINT(0, c.stats().lines);
  TEST_ASSERT_EQUAL_UINT(0, c.stats().count);
}

// Elements are named by symbol; an element without a name is left out, a repeated one named once,
// and the elements that do not fit are counted.
void test_name_elements()
{
  Entry table[16];
  const ParseStats st = grenton::tree_names::parse(kOm, table, 16);
  const Element els[] = {
      {100000003u, 4, 0, "DOU8676"}, {100000003u, 3, 0, "DIN1314"}, {100000003u, 3, 7, "DIN9193"},
      {100000003u, 4, 0, "DOU8676"}, {100000003u, 3, 1, "DIN5227"},
  };
  ElementList list{els, sizeof els / sizeof els[0]};
  Named named[8];
  std::size_t skipped = 99;
  std::size_t n = grenton::tree_names::name_elements(list_source, &list, table, st.count, named, 8, skipped);
  TEST_ASSERT_EQUAL_UINT(3, n);
  TEST_ASSERT_EQUAL_UINT(0, skipped);
  TEST_ASSERT_EQUAL_STRING("x100000003_DIN_01", grenton::tree_names::find_named(named, n, 100000003u, 3, 0));
  TEST_ASSERT_EQUAL_STRING("x100000003_DOUT_01", grenton::tree_names::find_named(named, n, 100000003u, 4, 0));
  TEST_ASSERT_EQUAL_STRING("x100000003_DIN_02", grenton::tree_names::find_named(named, n, 100000003u, 3, 1));
  TEST_ASSERT_NULL(grenton::tree_names::find_named(named, n, 100000003u, 3, 7));
  TEST_ASSERT_NULL(grenton::tree_names::find_named(named, n, 1u, 3, 0));
  n = grenton::tree_names::name_elements(list_source, &list, table, st.count, named, 2, skipped);
  TEST_ASSERT_EQUAL_UINT(2, n);
  TEST_ASSERT_EQUAL_UINT(1, skipped);
}

// DIN objects are Lua class 3 and DOUT objects class 4, as in om.lua.
void test_lua_class_of_port_objects()
{
  TEST_ASSERT_EQUAL_UINT8(3, grenton::devices::lua_class_of(grenton::devices::ObjectClass::Din));
  TEST_ASSERT_EQUAL_UINT8(4, grenton::devices::lua_class_of(grenton::devices::ObjectClass::Dout));
}

// Module elements of a loaded om.lua (lines from docs/non-free/grentonProjekt/test.omp) as the grenton task
// reads them for naming: class, module SN, number and symbol; the CLU and the module object are not
// elements.
void test_vm_element_at_lists_module_elements()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  const char *om = "CLU100000002 = OBJECT:new(0, 0xA4D0B2E, \"CLU100000002\")\n"
                   "mm_100000003 = OBJECT:new(2, 0x05f5e103, 0x1e, \"05f5e103\") -- 100000003 02 02\n"
                   " DOU1072 = OBJECT:new(4, mm_100000003, 1, \"DOU1072\")\n"
                   " DIN1314 = OBJECT:new(3, mm_100000003, 0, \"DIN1314\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_INT(4, vm.object_count());
  int class_id = 0;
  std::uint32_t sn = 0;
  std::uint8_t number = 0;
  const char *symbol = nullptr;
  TEST_ASSERT_FALSE(vm.element_at(0, class_id, sn, number, symbol));
  TEST_ASSERT_FALSE(vm.element_at(1, class_id, sn, number, symbol));
  TEST_ASSERT_TRUE(vm.element_at(2, class_id, sn, number, symbol));
  TEST_ASSERT_EQUAL_INT(4, class_id);
  TEST_ASSERT_EQUAL_UINT32(100000003u, sn);
  TEST_ASSERT_EQUAL_UINT8(1, number);
  TEST_ASSERT_EQUAL_STRING("DOU1072", symbol);
  TEST_ASSERT_TRUE(vm.element_at(3, class_id, sn, number, symbol));
  TEST_ASSERT_EQUAL_INT(3, class_id);
  TEST_ASSERT_EQUAL_UINT8(0, number);
  TEST_ASSERT_EQUAL_STRING("DIN1314", symbol);
  TEST_ASSERT_FALSE(vm.element_at(4, class_id, sn, number, symbol));
  TEST_ASSERT_FALSE(vm.element_at(-1, class_id, sn, number, symbol));
}

// Every object of a loaded om.lua with its class, address and symbol: the openClu CLU (line from
// docs/non-free/grentonProjekt/test.omp) and a remote CLU line in the form of a project with two CLUs
// (synthetic CLU220000001 at 10.77.12.100).
void test_vm_object_at_lists_clus()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  const char *om = "CLU100000002 = OBJECT:new(0, 0xA4D0B2E, \"CLU100000002\")\n"
                   "CLU220000001 = OBJECT:new(1, 0xA4D0C64, \"CLU220000001\")\n"
                   " DOU1072 = OBJECT:new(4, mm_100000003, 1, \"DOU1072\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  int class_id = -1;
  std::uint32_t address = 0;
  const char *symbol = nullptr;
  TEST_ASSERT_TRUE(vm.object_at(1, class_id, address, symbol));
  TEST_ASSERT_EQUAL_INT(1, class_id);
  TEST_ASSERT_EQUAL_HEX32(0x0A4D0C64u, address);
  TEST_ASSERT_EQUAL_STRING("CLU220000001", symbol);
  TEST_ASSERT_TRUE(vm.object_at(0, class_id, address, symbol));
  TEST_ASSERT_EQUAL_INT(0, class_id);
  TEST_ASSERT_EQUAL_STRING("CLU100000002", symbol);
  TEST_ASSERT_FALSE(vm.object_at(vm.object_count(), class_id, address, symbol));
  TEST_ASSERT_FALSE(vm.object_at(-1, class_id, address, symbol));
}

// Runs every test of this suite (the Lua classes are registered once, as at panel start).
int main(int, char **)
{
  if (!test_support::register_all_classes())
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_parse_real_block_with_repeat);
  RUN_TEST(test_missing_comment_has_no_name);
  RUN_TEST(test_malformed_lines_and_line_ends);
  RUN_TEST(test_length_limits);
  RUN_TEST(test_conflict_and_overflow);
  RUN_TEST(test_entry_bound);
  RUN_TEST(test_collector_chunks_equal_whole_text);
  RUN_TEST(test_collector_long_lines);
  RUN_TEST(test_collector_empty);
  RUN_TEST(test_name_elements);
  RUN_TEST(test_lua_class_of_port_objects);
  RUN_TEST(test_vm_element_at_lists_module_elements);
  RUN_TEST(test_vm_object_at_lists_clus);
  return UNITY_END();
}

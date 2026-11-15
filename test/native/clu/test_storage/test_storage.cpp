// Native tests of the Storage object (class 44) like CLU 5.15.24: boxes allocated one by one under the byte budget,
// keys of any bytes, the binary snapshot, RegisterFeature (type check, 0 results), the poll of 25 features per CLU
// poll tick and the overflow telnet line.
// Run: bash .claude/skills/openclu-coding/test.sh test_storage

#include "class_catalog.h"
#include "clu_registry.h"
#include "../../support/registry.h"
#include "req_eval.h"
#include "storage/storage.h"
#include "telnet_log.h"
#include "../../support/main_lua.h"

#include <unity.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace
{

grenton::runtime::Vm g_vm;
// Telnet queue of the Vm (overflow lines) and its storage.
telnetlog::Queue g_queue;
char g_queue_storage[telnetlog::kQueueBytes];

// Loads a Storage object STO with OnChange / OnNotStored counters followed by `more` (Lua statements).
void load(const std::string &more)
{
  clu_objects::storage::clear();
  clu_objects::storage::set_budget(0);
  const std::string om = "STO = OBJECT:new(44, \"STO99999\")\nchanges = 0\nlost = 0\n"
                         "STO:add_event(0, function() changes = changes + 1 end)\n"
                         "STO:add_event(1, function() lost = lost + 1 end)\n" +
                         more;
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, "", 0, om.c_str(), om.size(), nullptr, 0, nullptr));
}

// Evaluates `expr` and returns the readable answer.
std::string eval(const std::string &expr)
{
  char out[256] = {};
  const grenton::runtime::ReqReply reply = g_vm.eval(expr, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  return out;
}

// Snapshot sink: appends to the byte vector `ud`.
bool append(const std::uint8_t *data, std::size_t n, void *ud)
{
  auto *bytes = static_cast<std::vector<std::uint8_t> *>(ud);
  bytes->insert(bytes->end(), data, data + n);
  return true;
}

// Read position over a snapshot vector.
struct Reader
{
  const std::vector<std::uint8_t> *bytes;
  std::size_t pos;
};

// Snapshot reader over a Reader.
std::size_t read(std::uint8_t *dst, std::size_t n, void *ud)
{
  auto *r = static_cast<Reader *>(ud);
  const std::size_t left = r->bytes->size() - r->pos;
  const std::size_t take = n < left ? n : left;
  std::memcpy(dst, r->bytes->data() + r->pos, take);
  r->pos += take;
  return take;
}

// Counts the queued telnet lines that contain `text` and empties the queue.
int count_lines(const char *text)
{
  int found = 0;
  while (!g_queue.front().empty())
  {
    if (std::string(g_queue.front()).find(text) != std::string::npos)
    {
      found += 1;
    }
    g_queue.pop();
  }
  return found;
}

} // namespace

// Unity hook: an empty telnet queue with logging off.
void setUp()
{
  g_queue.clear();
  g_queue.force_logging(false);
}

// Unity hook: no budget left for the next test.
void tearDown()
{
  clu_objects::storage::set_budget(0);
}

// 50 boxes are stored (no fixed box count any more); keys with a space and a newline survive the binary snapshot.
void test_fifty_boxes_and_any_key_round_trip()
{
  load("for i = 1, 50 do STO:execute(0, 'k' .. i, i) end\n"
       "STO:execute(0, 'a key\\nwith newline', 'v')\n");
  TEST_ASSERT_EQUAL_STRING("50", eval("STO:execute(1, 'k50')").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("lost").c_str());
  std::vector<std::uint8_t> snap;
  TEST_ASSERT_TRUE(clu_objects::storage::write_snapshot(&append, &snap));
  clu_objects::storage::clear();
  Reader r{&snap, 0};
  TEST_ASSERT_TRUE(clu_objects::storage::LoadResult::Loaded ==
                   clu_objects::storage::load_snapshot(&read, &r, snap.size()));
  TEST_ASSERT_EQUAL_STRING("v", eval("STO:execute(1, 'a key\\nwith newline')").c_str());
  TEST_ASSERT_EQUAL_STRING("17", eval("STO:execute(1, 'k17')").c_str());
  // A changed byte breaks the CRC: the store stays empty.
  snap[3] ^= 0x01;
  r = Reader{&snap, 0};
  TEST_ASSERT_TRUE(clu_objects::storage::LoadResult::Corrupt ==
                   clu_objects::storage::load_snapshot(&read, &r, snap.size()));
  TEST_ASSERT_EQUAL_STRING("nil", eval("STO:execute(1, 'k17')").c_str());
}

// RegisterFeature returns no value; a table global registers nothing and keeps its value; a nil global nothing.
void test_register_feature_types_and_results()
{
  load("T = {1}\nSTO:execute(0, 'T', 5)\n");
  TEST_ASSERT_EQUAL_STRING("0", eval("select('#', STO:execute(4, 'x'))").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("select('#', STO:execute(4, 5))").c_str());
  eval("STO:execute(4, 'T')");
  TEST_ASSERT_EQUAL_STRING("table", eval("type(T)").c_str());
  eval("STO:execute(4, 'OBJ:1')");
  // A number global gets its stored value back at the registration.
  eval("(function() N = 1 STO:execute(0, 'N', 9) STO:execute(4, 'N') end)()");
  TEST_ASSERT_EQUAL_STRING("9", eval("N").c_str());
}

// 30 features: one CLU poll tick stores the first 25, the next one the other 5.
void test_poll_groups_of_25()
{
  std::string om;
  for (int i = 1; i <= 30; ++i)
  {
    om += "g" + std::to_string(i) + " = " + std::to_string(i) + "\nSTO:execute(4, 'g" + std::to_string(i) + "')\n";
  }
  load(om);
  grenton::runtime::run_poll_ticks(g_vm.state());
  TEST_ASSERT_EQUAL_STRING("25", eval("STO:execute(1, 'g25')").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("STO:execute(1, 'g26')").c_str());
  grenton::runtime::run_poll_ticks(g_vm.state());
  TEST_ASSERT_EQUAL_STRING("30", eval("STO:execute(1, 'g30')").c_str());
  // The groups wrap (operator NEW-3): the third tick stores the first group again.
  eval("(function() g1 = 100 end)()");
  grenton::runtime::run_poll_ticks(g_vm.state());
  TEST_ASSERT_EQUAL_STRING("100", eval("STO:execute(1, 'g1')").c_str());
}

// Budget (operator NEW-4): a Set that does not fit raises OnNotStored; a poll that does not fit writes the CLU
// overflow line once while telnet logging is on, and the line about its removal after a good round.
void test_budget_and_overflow_lines()
{
  g_vm.set_telnet(&g_queue);
  load("big = string.rep('x', 200)\nSTO:execute(4, 'big')\n");
  clu_objects::storage::set_budget(100);
  eval("STO:execute(0, 'v', string.rep('y', 200))");
  TEST_ASSERT_EQUAL_STRING("1", eval("lost").c_str());
  g_queue.set_dev_level(4);
  g_queue.clear();
  grenton::runtime::run_poll_ticks(g_vm.state());
  grenton::runtime::run_poll_ticks(g_vm.state());
  TEST_ASSERT_EQUAL_INT(1, count_lines("Storage memory overflow! Suggested action"));
  clu_objects::storage::set_budget(0);
  grenton::runtime::run_poll_ticks(g_vm.state());
  TEST_ASSERT_EQUAL_INT(1, count_lines("Storage memory overflow status removed"));
  g_vm.set_telnet(nullptr);
}

// Keys (property 0) like Storage_GetKeyList of 5.15.24: "{}" for an empty store, then {"key",value} per box in store
// order: true/false, NUMBER with %.20g, STRING in quotes, an INTEGER box without a value text; set answers nil.
void test_keys_property()
{
  load("");
  TEST_ASSERT_EQUAL_STRING("{}", eval("STO:get(0)").c_str());
  eval("STO:execute(0, 'b', true)");
  eval("STO:execute(0, 'n', 0.5)");
  eval("STO:execute(0, 's', 'ab')");
  eval("STO:execute(0, 'i', 7)");
  TEST_ASSERT_EQUAL_STRING("{{\"b\",true},{\"n\",0.5},{\"s\",\"ab\"},{\"i\",}}", eval("STO:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING(eval("STO:get(0)").c_str(), eval("STO:set(0, 'x')").c_str());
  TEST_ASSERT_EQUAL_STRING("true", eval("STO:set(0, 5) == STO:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("STO:set(1, 5)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("STO:set(7, 5)").c_str());
}

// RegisterObjectFeature: the index converted unsigned (d2uiz) and printed signed, one character after the colon
// (Z-846): -1 → "sw:0", 1e10 → 4294967295 printed "-1" → "sw:-".
void test_register_object_feature_index()
{
  load("");
  eval("(function() _G['sw:0'] = 1 _G['sw:-'] = 2 STO:execute(5, 'sw', -1) STO:execute(5, 'sw', 1e10) end)()");
  grenton::runtime::run_poll_ticks(g_vm.state());
  TEST_ASSERT_EQUAL_STRING("1", eval("STO:execute(1, 'sw:0')").c_str());
  TEST_ASSERT_EQUAL_STRING("2", eval("STO:execute(1, 'sw:-')").c_str());
}

// UsedSpace (property 1): the GFS accounting 4 + per box 8 + key + 1 + value over the 64 KB total, rounded, as a
// float number; 0 without a budget.
void test_used_space_property()
{
  load("");
  TEST_ASSERT_EQUAL_UINT32(4, static_cast<std::uint32_t>(clu_objects::storage::gfs_used_bytes()));
  eval("STO:execute(0, 'k', string.rep('x', 1000))");
  TEST_ASSERT_EQUAL_UINT32(4 + 8 + 1 + 1 + 1000, static_cast<std::uint32_t>(clu_objects::storage::gfs_used_bytes()));
  TEST_ASSERT_EQUAL_STRING("0.0", eval("tostring(STO:get(1))").c_str());
  clu_objects::storage::set_budget(65536);
  TEST_ASSERT_EQUAL_STRING("2.0", eval("tostring(STO:get(1))").c_str());
  TEST_ASSERT_EQUAL_UINT32(0, clu_objects::storage::used_space_percent(327, 65536));
  TEST_ASSERT_EQUAL_UINT32(1, clu_objects::storage::used_space_percent(328, 65536));
  TEST_ASSERT_EQUAL_UINT32(0, clu_objects::storage::used_space_percent(327, 0));
  TEST_ASSERT_EQUAL_UINT32(100, clu_objects::storage::used_space_percent(65536, 65536));
}

// Main Unity runner of the Storage tests.
int main()
{
  if (!test_support::register_all_classes() ||
      !g_queue.init(g_queue_storage, sizeof g_queue_storage, telnetlog::Clock{}) || !g_vm.open(nullptr, nullptr))
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_fifty_boxes_and_any_key_round_trip);
  RUN_TEST(test_register_feature_types_and_results);
  RUN_TEST(test_poll_groups_of_25);
  RUN_TEST(test_budget_and_overflow_lines);
  RUN_TEST(test_keys_property);
  RUN_TEST(test_register_object_feature_index);
  RUN_TEST(test_used_space_property);
  return UNITY_END();
}

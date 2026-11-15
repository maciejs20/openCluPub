// Static engine project parser (lib/clu/clu_static_script, LITE stage 8, slots and variables 2026-10-19): om.lua and
// main.lua of a synthetic KC868-A8 project (kc868_om.lua, kc868_main.lua in this directory: IO_MODULE_DIN_8,
// DIGITAL_INPUT_MINI_FM as the 1-Wire hub with 20 ONEW_SENSOR, OnInit, events of 1-5 lines, a remote execute, every
// argument kind OM writes (Z-740), a user call, user variables with their Storage lines, a virtual object), loaded
// like the executor loads it (name count, counting parse, exact pool, fill parse), the slot layout and record bytes,
// chunked input, table and line limits, every anomaly kind, the OM helper functions, numerals and strings as the
// Lua 5.3 lexer reads them, and (when OPENCLU_OM_PROJECT_DIR names an unpacked real main CLU of an OM project,
// test/native/support/om_project.h) the om.lua and main.lua of that installation; skipped without the variable.
// Run: bash .claude/skills/openclu-coding/test.sh test_static_script
//      with the real project: OPENCLU_OM_PROJECT_DIR=<absolute dir with om.lua, main.lua, config.txt> before it

#include <unity.h>

#include "clu_static_script.h"
#include "line_reader.h"
#include "lua_lexer.h"

#include "../../support/om_project.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <string>
#include <vector>

using namespace grenton::static_script;

namespace
{

// Table limits of one test program (the board's object_slots, static_anomalies, script_line_bytes and the engine's
// variable buffer tuning).
struct Caps
{
  std::uint16_t objects = 80;
  std::uint16_t anomalies = 32;
  std::uint16_t line = 512; // KC868-A8 script_line_bytes
  std::uint16_t var_text_step = 64; // cfg::kGrentonStaticTextStep
  std::uint16_t var_text_max = 700; // KC868-A8 static_text_max
};

// A program loaded like the executor loads it: the name count, the names block, the counting parse, the action pool
// sized exactly by it, the fill parse (test memory only).
struct Fixture
{
  Caps caps;
  std::vector<unsigned char> names_block;
  std::vector<unsigned char> pool;
  std::vector<char> line;
  Program p;
  PoolSizes counted; // what the counting parse asked for
  PoolLayout layout;

  // Takes the limits of `c`.
  explicit Fixture(const Caps &c = Caps()) : caps(c), line(c.line) {}

  // Loads `main` as main.lua (none when empty) and `om` as om.lua in chunks of `chunk` bytes (0 = whole); the
  // observer sees the fill parse.
  void load(const std::string &main, const std::string &om, std::size_t chunk = 0,
            FunctionObserver observer = nullptr, void *ctx = nullptr)
  {
    NameScan scan(line.data(), static_cast<std::uint16_t>(line.size()));
    feed_in_chunks(scan, om, chunk);
    const NamesLayout nl = names_layout(scan.finish(), caps.objects);
    names_block.assign(nl.bytes + 8, 0);
    p = Program{};
    p.var_text_step = caps.var_text_step;
    p.var_text_max = caps.var_text_max;
    reset(p, place_names(names_block.data(), nl));
    parse(main, om, chunk, nullptr, nullptr);
    counted = pool_sizes(p);
    layout = pool_layout(counted, 0, caps.anomalies, 0);
    pool.assign(layout.bytes + 8, 0);
    prepare_fill(p, place_pool(pool.data(), layout));
    parse(main, om, chunk, observer, ctx);
  }

  // Parses `om` as om.lua only.
  void om(const std::string &text, std::size_t chunk = 0, FunctionObserver observer = nullptr, void *ctx = nullptr)
  {
    load(std::string(), text, chunk, observer, ctx);
  }

  // Parses `text` as main.lua only.
  void main(const std::string &text, std::size_t chunk = 0) { load(text, std::string(), chunk); }

  // One parse of both files.
  void parse(const std::string &main, const std::string &om, std::size_t chunk, FunctionObserver observer, void *ctx)
  {
    if (!main.empty())
    {
      MainParser parser(p, line.data(), static_cast<std::uint16_t>(line.size()));
      feed_in_chunks(parser, main, chunk);
      parser.finish();
    }
    if (!om.empty())
    {
      OmParser parser(p, line.data(), static_cast<std::uint16_t>(line.size()));
      parser.observe(observer, ctx);
      feed_in_chunks(parser, om, chunk);
      parser.finish();
    }
  }

  // Feeds `text` to `parser` in pieces of `chunk` bytes.
  template <typename Parser> static void feed_in_chunks(Parser &parser, const std::string &text, std::size_t chunk)
  {
    if (chunk == 0)
    {
      parser.feed(text);
      return;
    }
    for (std::size_t at = 0; at < text.size(); at += chunk)
    {
      parser.feed(std::string_view(text).substr(at, chunk));
    }
  }

  // Object called `name` (fails the test when missing).
  const Object &object(const char *name) const
  {
    const std::uint16_t i = find_object(p, name);
    TEST_ASSERT_NOT_EQUAL_MESSAGE(kNone, i, name);
    return p.t.objects[i];
  }

  // The actions of the body bound to (object name, event index), in order (empty without a binding).
  std::vector<Action> body(const char *name, std::uint8_t ev) const
  {
    std::vector<Action> out;
    BodyPos pos;
    Action a;
    while (next_action(p, find_object(p, name), ev, pos, a))
    {
      out.push_back(a);
    }
    return out;
  }

  // The load list decoded in order.
  std::vector<Action> load_list() const
  {
    std::vector<Action> out;
    for (std::uint16_t i = 0; i < p.loads; ++i)
    {
      Action a;
      bool more = false;
      std::uint16_t next = 0;
      TEST_ASSERT_TRUE(decode_action(p, p.t.load[i], a, more, next));
      out.push_back(a);
    }
    return out;
  }

  // Anomaly `i` of the list.
  const Anomaly &anomaly(std::uint16_t i) const { return p.t.anomalies[i]; }
};

// Reads a file next to this test or relative to the project root; "" when it does not exist.
std::string read_file(const std::string &path)
{
  std::ifstream f(path, std::ios::binary);
  if (!f.good())
  {
    return std::string();
  }
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}

// Path of a fixture in this test directory.
std::string here(const char *name)
{
  std::string path = __FILE__;
  const auto slash = path.find_last_of("/\\");
  return (slash == std::string::npos ? std::string() : path.substr(0, slash + 1)) + name;
}

// The synthetic KC868 om.lua (fails the test when the fixture is missing).
std::string kc868_om()
{
  const std::string s = read_file(here("kc868_om.lua"));
  TEST_ASSERT_FALSE_MESSAGE(s.empty(), "kc868_om.lua missing");
  return s;
}

// Asserts that anomaly `i` is (line, kind) of om.lua.
void expect_anomaly(const Fixture &f, std::uint16_t i, std::uint16_t line, AnomalyKind kind, File file = File::Om)
{
  TEST_ASSERT_TRUE(i < f.p.anomalies);
  TEST_ASSERT_EQUAL_UINT16(line, f.anomaly(i).line);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(kind), static_cast<std::uint8_t>(f.anomaly(i).kind));
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(f.anomaly(i).file));
}

// Parses a small om.lua with the IO8 module, DOU1, DIN1, the CLU and a remote CLU declared first.
Fixture parse_small(const std::string &body, const Caps &caps = Caps())
{
  Fixture f(caps);
  f.om("CLU1 = OBJECT:new(0, 0xA4D0B2E, \"CLU1\")\n"
       "CLU2 = OBJECT:new(1, 0xA4D0C66, \"CLU2\")\n"
       "mm_1 = OBJECT:new(2, 0x05f5e103, 0x1e, \"05f5e103\")\n"
       "DOU1 = OBJECT:new(4, mm_1, 0, \"DOU1\")\n"
       "DIN1 = OBJECT:new(3, mm_1, 0, \"DIN1\")\n" +
       body);
  return f;
}

// Total anomalies (every kind).
std::uint32_t total_anomalies(const Program &p)
{
  std::uint32_t n = 0;
  for (const std::uint16_t c : p.kind_counts)
  {
    n += c;
  }
  return n;
}

} // namespace

void setUp() {}
void tearDown() {}

// The KC868 project declares the CLU, the remote CLU, Storage, one virtual object, 22 modules (IO8, MDI, 20 ONEW)
// and 40 elements with their classes, addresses and module links.
void test_kc868_objects()
{
  Fixture f;
  f.om(kc868_om());
  TEST_ASSERT_EQUAL_UINT16(66, f.p.objects);
  const Object &clu = f.object("CLU100000002");
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(ObjectKind::Clu), static_cast<std::uint8_t>(clu.kind));
  TEST_ASSERT_EQUAL_HEX32(0x0A4D0B2Eu, clu.address);
  const Object &remote = f.object("CLU521000634");
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(ObjectKind::RemoteClu), static_cast<std::uint8_t>(remote.kind));
  TEST_ASSERT_EQUAL_HEX32(0x0A4D0C66u, remote.address);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(ObjectKind::Storage),
                          static_cast<std::uint8_t>(f.object("STO99999").kind));
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(ObjectKind::Virtual),
                          static_cast<std::uint8_t>(f.object("TIM4527").kind));
  const Object &io8 = f.object("mm_100000003");
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(ObjectKind::Module), static_cast<std::uint8_t>(io8.kind));
  TEST_ASSERT_EQUAL_HEX32(0x05f5e103u, io8.address);
  TEST_ASSERT_TRUE(io8.hw_type == 0x1eu);
  const Object &dou8 = f.object("DOU2108");
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(ObjectKind::Element), static_cast<std::uint8_t>(dou8.kind));
  TEST_ASSERT_EQUAL_UINT8(4, dou8.cls);
  TEST_ASSERT_EQUAL_UINT8(7, dou8.index);
  TEST_ASSERT_EQUAL_UINT16(find_object(f.p, "mm_100000003"), dou8.module);
  const Object &one20 = f.object("ONE2520");
  TEST_ASSERT_EQUAL_UINT8(23, one20.cls);
  TEST_ASSERT_EQUAL_UINT8(0, one20.index);
  TEST_ASSERT_EQUAL_HEX32(56591460u, f.p.t.objects[one20.module].address);
  TEST_ASSERT_TRUE(f.p.t.objects[one20.module].hw_type == 0xffu);
  TEST_ASSERT_EQUAL_UINT16(find_object(f.p, "mm_100000006"), f.object("DIN2402").module);
}

// Kind of a value as a number for the asserts.
std::uint8_t k(ArgKind kind)
{
  return static_cast<std::uint8_t>(kind);
}

// Kind of an action as a number for the asserts.
std::uint8_t k(ActionKind kind)
{
  return static_cast<std::uint8_t>(kind);
}

// Event bodies of 1-5 lines: bindings and their actions; the event of the virtual timer is dropped with its action.
void test_kc868_events()
{
  Fixture f;
  f.om(kc868_om());
  TEST_ASSERT_EQUAL_UINT16(8, f.p.events);
  TEST_ASSERT_EQUAL_size_t(1, f.body("DIN2201", 0).size());
  TEST_ASSERT_EQUAL_size_t(2, f.body("DIN2202", 3).size());
  TEST_ASSERT_EQUAL_size_t(3, f.body("DIN2203", 4).size());
  TEST_ASSERT_EQUAL_size_t(3, f.body("DIN2401", 1).size()); // the user call is no action
  TEST_ASSERT_EQUAL_size_t(1, f.body("ONE2501", 0).size()); // setVar of the declared variable
  TEST_ASSERT_EQUAL_size_t(5, f.body("DIN2204", 0).size()); // the expression line runs (P-47)
  TEST_ASSERT_EQUAL_size_t(0, f.body("TIM4527", 0).size());
  TEST_ASSERT_EQUAL_size_t(0, f.body("DIN2201", 1).size()); // no binding: empty slots
  // Records: 1 + 2 + 3 + 3 + 1 + 1 + 5 + OnInit 21 + the load list 4; the timer's action was dropped.
  TEST_ASSERT_EQUAL_UINT16(41, f.p.actions);
}

// Actions with every literal kind: index, integer, float, string, nil, boolean, hex, get, and the remote execute
// with its decoded text.
void test_kc868_actions()
{
  Fixture f;
  f.om(kc868_om());
  const std::vector<Action> e2 = f.body("DIN2202", 3);
  TEST_ASSERT_EQUAL_UINT8(k(ActionKind::Execute), k(e2[0].kind));
  TEST_ASSERT_EQUAL_UINT16(find_object(f.p, "DOU2102"), e2[0].target);
  TEST_ASSERT_EQUAL_UINT8(1, e2[0].index);
  TEST_ASSERT_EQUAL_UINT8(1, e2[0].argc);
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Integer), k(e2[0].args[0].kind));
  TEST_ASSERT_EQUAL_INT64(5000, e2[0].args[0].integer);
  TEST_ASSERT_EQUAL_UINT8(k(ActionKind::Set), k(e2[1].kind));
  TEST_ASSERT_EQUAL_UINT8(0, e2[1].index);
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Get), k(e2[1].args[0].kind));
  TEST_ASSERT_EQUAL_UINT16(find_object(f.p, "DIN2202"), e2[1].args[0].object);
  TEST_ASSERT_EQUAL_UINT8(0, e2[1].args[0].feature);

  const std::vector<Action> e3 = f.body("DIN2203", 4);
  TEST_ASSERT_EQUAL_UINT8(k(ActionKind::RemoteExecute), k(e3[1].kind));
  TEST_ASSERT_EQUAL_UINT16(find_object(f.p, "CLU521000634"), e3[1].target);
  TEST_ASSERT_EQUAL_UINT8(0, e3[1].index);
  TEST_ASSERT_EQUAL_STRING("DOU4914:execute(0, \"x\")", std::string(e3[1].args[0].text).c_str());
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Float), k(e3[2].args[0].kind));
  TEST_ASSERT_TRUE(e3[2].args[0].number == -1.5);

  const std::vector<Action> e4 = f.body("DIN2401", 1);
  TEST_ASSERT_EQUAL_UINT8(4, e4[0].argc);
  const Value *a = e4[0].args;
  TEST_ASSERT_EQUAL_STRING("on", std::string(a[0].text).c_str());
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Nil), k(a[1].kind));
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Boolean), k(a[2].kind));
  TEST_ASSERT_EQUAL_INT64(1, a[2].integer);
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Get), k(a[3].kind));
  TEST_ASSERT_EQUAL_UINT16(find_object(f.p, "POW2301"), a[3].object);
  TEST_ASSERT_EQUAL_UINT8(1, a[3].feature);
  TEST_ASSERT_EQUAL_INT64(16, e4[1].args[0].integer); // 0x10
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Boolean), k(e4[2].args[0].kind));
  TEST_ASSERT_EQUAL_INT64(0, e4[2].args[0].integer);
}

// The argument kinds OM writes (Z-740): getVar("x"), a value of another CLU `CLUr:execute(0, "...")`, a feature of the
// CLU object, the bare name of a variable, and setVar of a variable with a remote value.
void test_kc868_argument_kinds()
{
  Fixture f;
  f.om(kc868_om());
  const std::vector<Action> b = f.body("DIN2204", 0);
  TEST_ASSERT_EQUAL_size_t(5, b.size());
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Var), k(b[0].args[0].kind));
  TEST_ASSERT_EQUAL_UINT16(find_variable(f.p, "tempTest"), b[0].args[0].object);
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Remote), k(b[1].args[0].kind));
  TEST_ASSERT_EQUAL_UINT16(find_object(f.p, "CLU521000634"), b[1].args[0].object);
  TEST_ASSERT_EQUAL_UINT8(0, b[1].args[0].feature);
  TEST_ASSERT_EQUAL_STRING("DOU4914:get(0)", std::string(b[1].args[0].text).c_str());
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Get), k(b[2].args[0].kind));
  TEST_ASSERT_EQUAL_UINT16(find_object(f.p, "CLU100000002"), b[2].args[0].object);
  TEST_ASSERT_EQUAL_UINT8(2, b[2].args[0].feature);
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Var), k(b[2].args[1].kind));
  TEST_ASSERT_EQUAL_UINT16(find_variable(f.p, "strTest"), b[2].args[1].object);
  TEST_ASSERT_EQUAL_UINT8(k(ActionKind::SetVar), k(b[3].kind));
  TEST_ASSERT_EQUAL_UINT16(find_variable(f.p, "strTest"), b[3].target);
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Remote), k(b[3].args[0].kind));
  TEST_ASSERT_EQUAL_STRING("getVar(\"x\")", std::string(b[3].args[0].text).c_str());
  // DOU2104:set(0, DIN2204:get(0)+1): an expression of three items (P-47).
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Expr), k(b[4].args[0].kind));
  TEST_ASSERT_EQUAL_UINT8(3, b[4].args[0].feature);
  std::uint16_t at = b[4].args[0].object;
  Value item;
  TEST_ASSERT_TRUE(expr_item(f.p, at, item));
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Get), k(item.kind));
  TEST_ASSERT_EQUAL_UINT16(find_object(f.p, "DIN2204"), item.object);
  TEST_ASSERT_TRUE(expr_item(f.p, at, item));
  TEST_ASSERT_EQUAL_INT64(1, item.integer);
  TEST_ASSERT_TRUE(expr_item(f.p, at, item));
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Op), k(item.kind));
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(ExprOp::Add), item.feature);
  const std::vector<Action> ow = f.body("ONE2501", 0);
  TEST_ASSERT_EQUAL_UINT8(k(ActionKind::SetVar), k(ow[0].kind));
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Get), k(ow[0].args[0].kind));
}

// User variables: declaration, start value on the load list in om.lua order with the Storage registrations, the
// _type of each, the names.
void test_kc868_variables()
{
  Fixture f;
  f.om(kc868_om());
  TEST_ASSERT_EQUAL_UINT16(2, f.p.vars);
  const std::uint16_t t = find_variable(f.p, "tempTest");
  const std::uint16_t s = find_variable(f.p, "strTest");
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(VarType::Number), static_cast<std::uint8_t>(f.p.t.vars[t].type));
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(VarType::String), static_cast<std::uint8_t>(f.p.t.vars[s].type));
  TEST_ASSERT_EQUAL_UINT16(126, f.p.t.vars[t].line);
  TEST_ASSERT_EQUAL_STRING("strTest", std::string(variable_name(f.p, s)).c_str());
  const std::vector<Action> l = f.load_list();
  TEST_ASSERT_EQUAL_size_t(4, l.size());
  TEST_ASSERT_EQUAL_UINT8(k(ActionKind::Assign), k(l[0].kind));
  TEST_ASSERT_EQUAL_UINT16(t, l[0].target);
  TEST_ASSERT_EQUAL_INT64(0, l[0].args[0].integer);
  TEST_ASSERT_EQUAL_UINT8(k(ActionKind::Execute), k(l[1].kind));
  TEST_ASSERT_EQUAL_UINT16(find_object(f.p, "STO99999"), l[1].target);
  TEST_ASSERT_EQUAL_UINT8(4, l[1].index);
  TEST_ASSERT_EQUAL_STRING("tempTest", std::string(l[1].args[0].text).c_str());
  TEST_ASSERT_EQUAL_UINT8(k(ActionKind::Assign), k(l[2].kind));
  TEST_ASSERT_EQUAL_STRING("abc", std::string(l[2].args[0].text).c_str());
  TEST_ASSERT_EQUAL_UINT8(2, l[3].index);
  // A number variable holds no string; the string one its literal "abc" with the NUL rounded up to 64 B (P-45).
  TEST_ASSERT_EQUAL_UINT16(kNone, f.p.t.vars[t].text);
  TEST_ASSERT_EQUAL_UINT16(64, f.p.t.vars[s].text_cap);
  TEST_ASSERT_TRUE(f.p.set_var && f.p.get_var && f.p.to_boolean);
}

// OnInit is the binding of event 0 of the CLU object: 21 sets of own objects through its four slots (the fourth a
// run of 18 records); the set of the virtual timer and the onInitScript call are anomalies.
void test_kc868_init_actions()
{
  Fixture f;
  f.om(kc868_om());
  const std::uint16_t clu = find_object(f.p, "CLU100000002");
  const std::vector<Action> init = f.body("CLU100000002", kOnInitEvent);
  TEST_ASSERT_EQUAL_size_t(21, init.size());
  TEST_ASSERT_EQUAL_UINT16(find_object(f.p, "DOU2101"), init[0].target);
  TEST_ASSERT_EQUAL_UINT8(k(ActionKind::Set), k(init[0].kind));
  TEST_ASSERT_EQUAL_UINT8(1, init[0].index);
  TEST_ASSERT_EQUAL_UINT16(find_object(f.p, "ONE2520"), init[20].target);
  for (std::uint8_t slot = 0; slot < kSlotsPerEvent; ++slot)
  {
    TEST_ASSERT_NOT_EQUAL(kNone, slot_ref(f.p, clu, kOnInitEvent, slot));
  }
}

// Slots: one per event index up to the highest bound one, four references each, an empty slot only a null
// reference; the first three actions of a body in slots 0-2, the rest a run in slot 3 marked `more` but its last.
void test_slot_layout()
{
  Fixture f = Fixture();
  f.om("CLU1 = OBJECT:new(0, 0xA4D0B2E, \"CLU1\")\nmm_1 = OBJECT:new(2, 0x05f5e103, 0x1e, \"05f5e103\")\n"
       "DOU1 = OBJECT:new(4, mm_1, 0, \"DOU1\")\nDIN1 = OBJECT:new(3, mm_1, 0, \"DIN1\")\n"
       "function EventsFor_DIN1_2()\nDOU1:execute(0)\nDOU1:execute(1)\nDOU1:execute(2)\nDOU1:execute(3)\n"
       "DOU1:execute(4)\nend\nDIN1:add_event(2, EventsFor_DIN1_2)\n");
  const Object &din = f.object("DIN1");
  TEST_ASSERT_EQUAL_UINT8(3, din.events);
  TEST_ASSERT_EQUAL_UINT8(0, f.object("DOU1").events);
  TEST_ASSERT_EQUAL_UINT16(kNone, f.object("DOU1").slots);
  TEST_ASSERT_EQUAL_UINT16(12, f.counted.refs); // 3 event vectors x 4 slots, only DIN1 has any
  const std::uint16_t o = find_object(f.p, "DIN1");
  for (std::uint8_t ev = 0; ev < 2; ++ev)
  {
    for (std::uint8_t slot = 0; slot < kSlotsPerEvent; ++slot)
    {
      TEST_ASSERT_EQUAL_UINT16(kNone, slot_ref(f.p, o, ev, slot));
    }
  }
  std::uint16_t at = 0;
  for (std::uint8_t i = 0; i < 5; ++i)
  {
    Action a;
    bool more = false;
    std::uint16_t next = 0;
    TEST_ASSERT_TRUE(decode_action(f.p, at, a, more, next));
    TEST_ASSERT_EQUAL_UINT8(i, a.index);
    if (i < kSlotsPerEvent)
    {
      TEST_ASSERT_EQUAL_UINT16(at, slot_ref(f.p, o, 2, i));
    }
    TEST_ASSERT_EQUAL(i == 3, more);
    at = next;
  }
  const std::vector<Action> b = f.body("DIN1", 2);
  TEST_ASSERT_EQUAL_size_t(5, b.size());
  TEST_ASSERT_EQUAL_UINT8(4, b[4].index);
  TEST_ASSERT_EQUAL_UINT16(5, body_length(f.p, o, 2));
}

// The pool is exactly what the counting parse asked for: the records take their summed bytes (4 per execute without
// arguments), the references, the load list and the anomaly list their counts.
void test_pool_equals_records()
{
  Fixture f;
  f.om(kc868_om());
  TEST_ASSERT_EQUAL_UINT32(f.counted.record_bytes, f.p.record_bytes);
  TEST_ASSERT_EQUAL_UINT16(f.counted.record_bytes, f.p.t.record_cap);
  TEST_ASSERT_EQUAL_UINT16(f.counted.loads, f.p.loads);
  TEST_ASSERT_EQUAL_UINT32(f.counted.refs, f.p.refs);
  TEST_ASSERT_EQUAL_UINT16(f.p.anomalies, f.p.t.anomaly_cap);
  std::uint32_t sum = 0;
  std::uint16_t at = 0;
  for (std::uint16_t i = 0; i < f.p.actions; ++i)
  {
    Action a;
    bool more = false;
    std::uint16_t next = 0;
    TEST_ASSERT_TRUE(decode_action(f.p, at, a, more, next));
    sum += static_cast<std::uint32_t>(action_bytes(a));
    TEST_ASSERT_EQUAL_UINT16(at + action_bytes(a), next);
    at = next;
  }
  TEST_ASSERT_EQUAL_UINT32(f.p.record_bytes, sum);
  Fixture g;
  g.om("mm_1 = OBJECT:new(2, 0x05f5e103, 0x1e, \"05f5e103\")\nDOU1 = OBJECT:new(4, mm_1, 0, \"DOU1\")\n"
       "DIN1 = OBJECT:new(3, mm_1, 0, \"DIN1\")\nfunction EventsFor_DIN1_0()\nDOU1:execute(0)\nend\n"
       "DIN1:add_event(0, EventsFor_DIN1_0)\n");
  TEST_ASSERT_EQUAL_UINT32(4, g.p.record_bytes);
}

// The record bytes of each argument kind: integers in their shortest width, strings with length and NUL.
void test_record_bytes()
{
  Action a;
  a.argc = 1;
  a.args[0].kind = ArgKind::Integer;
  a.args[0].integer = 127;
  TEST_ASSERT_EQUAL_size_t(4 + 2, action_bytes(a));
  a.args[0].integer = 128;
  TEST_ASSERT_EQUAL_size_t(4 + 3, action_bytes(a));
  a.args[0].integer = 0x10000;
  TEST_ASSERT_EQUAL_size_t(4 + 5, action_bytes(a));
  a.args[0].integer = 0x100000000LL;
  TEST_ASSERT_EQUAL_size_t(4 + 9, action_bytes(a));
  a.args[0].kind = ArgKind::String;
  a.args[0].text = "abc";
  TEST_ASSERT_EQUAL_size_t(4 + 1 + 2 + 3 + 1, action_bytes(a));
  a.args[0].kind = ArgKind::Remote;
  TEST_ASSERT_EQUAL_size_t(4 + 1 + 3 + 2 + 3 + 1, action_bytes(a));
  a.args[0].kind = ArgKind::Boolean;
  TEST_ASSERT_EQUAL_size_t(4 + 1, action_bytes(a));
}

// A negative integer of every width and a float round-trip through a record.
void test_record_round_trip()
{
  Fixture f;
  f.om("mm_1 = OBJECT:new(2, 0x05f5e103, 0x1e, \"05f5e103\")\nDOU1 = OBJECT:new(4, mm_1, 0, \"DOU1\")\n"
       "DIN1 = OBJECT:new(3, mm_1, 0, \"DIN1\")\nfunction EventsFor_DIN1_0()\n"
       "DOU1:execute(0, -1, -300, -70000, -5000000000)\nDOU1:set(0, 2.25)\nend\n"
       "DIN1:add_event(0, EventsFor_DIN1_0)\n");
  const std::vector<Action> b = f.body("DIN1", 0);
  TEST_ASSERT_EQUAL_INT64(-1, b[0].args[0].integer);
  TEST_ASSERT_EQUAL_INT64(-300, b[0].args[1].integer);
  TEST_ASSERT_EQUAL_INT64(-70000, b[0].args[2].integer);
  TEST_ASSERT_EQUAL_INT64(-5000000000LL, b[0].args[3].integer);
  TEST_ASSERT_TRUE(b[1].args[0].number == 2.25);
}

// A closed function without add_event is dropped before a later top-level record goes behind it: the load list keeps
// the start value and no load offset points past the records (also when the file ends there).
void test_load_after_unbound_function()
{
  const char *head = "mm_1 = OBJECT:new(2, 0x05f5e103, 0x1e, \"05f5e103\")\nDOU1 = OBJECT:new(4, mm_1, 0, \"DOU1\")\n"
                     "function F()\nDOU1:set(0, 1)\nDOU1:set(0, 2)\nend\nx = 5\n";
  for (const std::string &tail : {std::string("UNKNOWN:add_event(0, F)\nfunction G()\nDOU1:set(0, 3)\nend\n"),
                                 std::string()})
  {
    Fixture f;
    f.om(std::string(head) + tail);
    const std::vector<Action> l = f.load_list();
    TEST_ASSERT_EQUAL_size_t(1, l.size());
    TEST_ASSERT_EQUAL_UINT8(k(ActionKind::Assign), k(l[0].kind));
    TEST_ASSERT_EQUAL_INT64(5, l[0].args[0].integer);
    TEST_ASSERT_TRUE(f.p.t.load[0] < f.p.record_bytes);
  }
}

// An anonymous function in a call or an assignment at the top level opens a block that is not run: nothing of it goes
// on the load list, every line of it is an anomaly (Z-865 A5-01).
void test_top_level_anonymous_function_not_loaded()
{
  const Fixture plain = parse_small("");
  const Fixture f = parse_small("DIN1:add_event(0, function()\nDOU1:execute(1)\nend)\n"
                                "local f = function()\nDOU1:execute(0)\nend\n");
  TEST_ASSERT_EQUAL_UINT16(plain.p.loads, f.p.loads);
  TEST_ASSERT_EQUAL_UINT16(plain.p.anomalies + 6, f.p.anomalies);
  for (std::uint16_t i = 0; i < 6; ++i)
  {
    TEST_ASSERT_EQUAL_UINT16(6 + i, f.anomaly(plain.p.anomalies + i).line);
  }
  expect_anomaly(f, plain.p.anomalies + 1, 7, AnomalyKind::Unsupported);
  expect_anomaly(f, plain.p.anomalies + 4, 10, AnomalyKind::Unsupported);
  TEST_ASSERT_EQUAL_size_t(0, f.body("DIN1", 0).size());
}

// A local anonymous function inside an event function: its lines are anomalies, its `end` does not close the event
// function, the action after it stays in the body (Z-865 A5-01).
void test_anonymous_function_inside_event_body()
{
  const Fixture plain = parse_small("");
  const Fixture f = parse_small("function EventsFor_DIN1_0()\nlocal g = function()\nDOU1:execute(1)\nend\n"
                                "DOU1:execute(2)\nend\nDIN1:add_event(0, EventsFor_DIN1_0)\n");
  TEST_ASSERT_EQUAL_UINT16(plain.p.loads, f.p.loads);
  const std::vector<Action> b = f.body("DIN1", 0);
  TEST_ASSERT_EQUAL_size_t(1, b.size());
  TEST_ASSERT_EQUAL_UINT8(2, b[0].index);
  TEST_ASSERT_EQUAL_UINT16(plain.p.anomalies + 3, f.p.anomalies);
  TEST_ASSERT_EQUAL_UINT16(7, f.anomaly(plain.p.anomalies).line);
  expect_anomaly(f, plain.p.anomalies + 1, 8, AnomalyKind::Unsupported);
  expect_anomaly(f, plain.p.anomalies + 2, 9, AnomalyKind::Unsupported);
}

// Every anomaly of the KC868 project with its line; the OM helper functions, `_type = {}`, the user variables and
// the Storage registrations give none.
void test_kc868_anomalies()
{
  Fixture f;
  f.om(kc868_om());
  TEST_ASSERT_EQUAL_UINT16(5, f.p.anomalies);
  expect_anomaly(f, 0, 17, AnomalyKind::VirtualObject);  // TIM4527 = OBJECT:new(6, ...)
  expect_anomaly(f, 1, 187, AnomalyKind::UserCall);      // sterujLed(nil)
  expect_anomaly(f, 2, 206, AnomalyKind::VirtualObject); // TIM4527:add_event
  expect_anomaly(f, 3, 232, AnomalyKind::VirtualObject); // TIM4527:set(0, 900)
  expect_anomaly(f, 4, 234, AnomalyKind::UserCall);      // onInitScript(nil) -- CluOnInit
  TEST_ASSERT_EQUAL_UINT16(2, count_of(f.p, AnomalyKind::UserCall));
  TEST_ASSERT_EQUAL_UINT16(0, count_of(f.p, AnomalyKind::UserVariable));
  TEST_ASSERT_EQUAL_UINT16(0, f.p.anomalies_dropped);
}

// Chunks split anywhere (1, 2, 7, 64 bytes) give the same program as the whole file.
void test_chunks_split_anywhere()
{
  const std::string om = kc868_om();
  Fixture whole;
  whole.om(om);
  for (const std::size_t chunk : {std::size_t{1}, std::size_t{2}, std::size_t{7}, std::size_t{64}})
  {
    Fixture f;
    f.om(om, chunk);
    TEST_ASSERT_EQUAL_UINT16(whole.p.objects, f.p.objects);
    TEST_ASSERT_EQUAL_UINT16(whole.p.vars, f.p.vars);
    TEST_ASSERT_EQUAL_UINT16(whole.p.actions, f.p.actions);
    TEST_ASSERT_EQUAL_UINT32(whole.p.record_bytes, f.p.record_bytes);
    TEST_ASSERT_EQUAL_UINT16(whole.p.events, f.p.events);
    TEST_ASSERT_EQUAL_UINT16(whole.p.anomalies, f.p.anomalies);
    TEST_ASSERT_EQUAL_MEMORY(whole.p.t.records, f.p.t.records, whole.p.record_bytes);
    TEST_ASSERT_EQUAL_MEMORY(whole.p.t.refs, f.p.t.refs, sizeof(std::uint16_t) * whole.p.refs);
    TEST_ASSERT_EQUAL_MEMORY(whole.p.t.anomalies, f.p.t.anomalies, sizeof(Anomaly) * whole.p.anomalies);
  }
}

// CRLF line ends (also split between CR and LF) and a last line without LF give the same program.
void test_crlf_and_missing_final_lf()
{
  const std::string om = kc868_om();
  std::string crlf;
  for (const char c : om)
  {
    if (c == '\n')
    {
      crlf += '\r';
    }
    crlf += c;
  }
  crlf.pop_back(); // the last line ends without LF ("...\r")
  crlf.pop_back();
  Fixture whole;
  whole.om(om);
  Fixture f;
  f.om(crlf, 3);
  TEST_ASSERT_EQUAL_UINT16(whole.p.actions, f.p.actions);
  TEST_ASSERT_EQUAL_UINT16(whole.p.events, f.p.events);
  TEST_ASSERT_EQUAL_UINT16(whole.p.anomalies, f.p.anomalies);
  TEST_ASSERT_EQUAL_MEMORY(whole.p.t.anomalies, f.p.t.anomalies, sizeof(Anomaly) * whole.p.anomalies);
  TEST_ASSERT_EQUAL_MEMORY(whole.p.t.records, f.p.t.records, whole.p.record_bytes);
}

namespace
{

// Reads `text` split into two chunks at `cut` and returns the lines as "<number>:<text>|" (Z-865 A5-03 helper).
std::string read_lines(const std::string &text, std::size_t cut)
{
  char buf[16];
  LineReader r(buf, sizeof buf);
  std::string out;
  for (std::string_view chunk : {std::string_view(text).substr(0, cut), std::string_view(text).substr(cut)})
  {
    while (r.next(chunk))
    {
      out += std::to_string(r.number()) + ":" + std::string(r.text()) + "|";
    }
  }
  if (r.finish())
  {
    out += std::to_string(r.number()) + ":" + std::string(r.text()) + "|";
  }
  return out;
}

} // namespace

// A lone CR, CRLF and LFCR each end one line as in the Lua 5.3 lexer (inclinenumber), at every chunk split; CRCR
// and LFLF are two line ends (Z-865 A5-03).
void test_line_reader_cr_line_ends()
{
  for (const char *text : {"a\rb\n", "a\n\rb", "a\r\nb"})
  {
    const std::string t(text);
    for (std::size_t cut = 0; cut <= t.size(); ++cut)
    {
      TEST_ASSERT_EQUAL_STRING_MESSAGE("1:a|2:b|", read_lines(t, cut).c_str(), text);
    }
  }
  TEST_ASSERT_EQUAL_STRING("1:a|2:|3:b|", read_lines("a\r\rb", 2).c_str());
  TEST_ASSERT_EQUAL_STRING("1:a|2:|3:b|", read_lines("a\n\nb", 2).c_str());
  TEST_ASSERT_EQUAL_STRING("1:a|2:|3:b|", read_lines("a\r\n\r\nb", 3).c_str());
}

// A short comment ends at a lone CR: the statement after it runs at load as on the CLU (Z-865 A5-03).
void test_comment_ends_at_lone_cr()
{
  const Fixture plain = parse_small("");
  const Fixture f = parse_small("-- c\rDOU1:execute(0)\n");
  TEST_ASSERT_EQUAL_UINT16(plain.p.loads + 1, f.p.loads);
  TEST_ASSERT_EQUAL_UINT16(plain.p.anomalies, f.p.anomalies);
}

// Line buffer bound: a line of exactly the buffer size (leading spaces not counted) is read, one byte more is
// LineTooLong and its action is not kept.
void test_line_length_limit()
{
  // 80 bytes after the tab, longer than every other line of the project.
  const std::string action = "\tDOU1:execute(0, \"" + std::string(61, 'a') + "\")";
  Caps caps;
  caps.line = 80;
  Fixture fits = parse_small("function EventsFor_DIN1_0()\n" + action + "\nend\nDIN1:add_event(0, EventsFor_DIN1_0)\n",
                             caps);
  TEST_ASSERT_EQUAL_UINT16(0, fits.p.anomalies);
  TEST_ASSERT_EQUAL_UINT16(1, fits.p.actions);
  caps.line = 79;
  Fixture over = parse_small("function EventsFor_DIN1_0()\n" + action + "\nend\nDIN1:add_event(0, EventsFor_DIN1_0)\n",
                             caps);
  TEST_ASSERT_EQUAL_UINT16(1, over.p.anomalies);
  expect_anomaly(over, 0, 7, AnomalyKind::LineTooLong);
  TEST_ASSERT_EQUAL_UINT16(0, over.p.actions);
  TEST_ASSERT_EQUAL_UINT16(1, over.p.events); // the body still closes at its `end`
}

// The records end at kRecordBytesMax (16-bit slot references): the next action is TableFull, the program stays
// bounded and the counting and fill parses agree.
void test_records_full()
{
  std::string body;
  const std::string text(240, 'x');
  for (int i = 0; i < 280; ++i)
  {
    body += "DOU1:execute(0, \"" + text + "\")\n";
  }
  Fixture f = parse_small("function EventsFor_DIN1_0()\n" + body + "end\nDIN1:add_event(0, EventsFor_DIN1_0)\n");
  const std::size_t one = 4 + 1 + 2 + text.size() + 1;
  const std::size_t fit = kRecordBytesMax / one;
  TEST_ASSERT_EQUAL_UINT16(fit, f.p.actions);
  TEST_ASSERT_EQUAL_UINT16(280 - fit, count_of(f.p, AnomalyKind::TableFull));
  TEST_ASSERT_EQUAL_UINT32(f.counted.record_bytes, f.p.record_bytes);
  TEST_ASSERT_EQUAL_size_t(fit, f.body("DIN1", 0).size());
}

// The object table holds object_slots entries: the next declaration is TableFull and its binding is dropped.
void test_object_table_full()
{
  Caps few;
  few.objects = 5;
  Fixture g = parse_small("DOU2 = OBJECT:new(4, mm_1, 1, \"DOU2\")\n"
                          "function EventsFor_DIN1_0()\nDOU1:execute(0)\nend\nDIN1:add_event(0, EventsFor_DIN1_0)\n"
                          "function EventsFor_DOU2_1()\nDOU1:execute(1)\nend\nDOU2:add_event(1, EventsFor_DOU2_1)\n",
                          few);
  TEST_ASSERT_EQUAL_UINT16(5, g.p.objects);
  expect_anomaly(g, 0, 6, AnomalyKind::TableFull);
  expect_anomaly(g, 1, 14, AnomalyKind::UnknownObject);
  TEST_ASSERT_EQUAL_UINT16(1, g.p.events);
  TEST_ASSERT_EQUAL_UINT16(1, g.p.actions); // the second function's action was dropped with its binding
}

// The anomaly list keeps its capacity; every anomaly is still counted.
void test_anomaly_list_full()
{
  Caps caps;
  caps.anomalies = 2;
  Fixture f = parse_small("a = {}\nb = {}\nc = {}\n", caps);
  TEST_ASSERT_EQUAL_UINT16(2, f.p.anomalies);
  TEST_ASSERT_EQUAL_UINT16(1, f.p.anomalies_dropped);
  TEST_ASSERT_EQUAL_UINT16(3, count_of(f.p, AnomalyKind::UserVariable));
}

// Unknown names: an action on an undeclared object, a get of one, an element of an undeclared module, add_event of
// a function that is not the last one.
void test_unknown_objects()
{
  Fixture f = parse_small("X1 = OBJECT:new(4, mm_9, 0, \"X1\")\n"
                          "function EventsFor_DIN1_0()\nNOPE:execute(0)\nDOU1:set(0, NOPE:get(0))\nend\n"
                          "DIN1:add_event(0, EventsFor_OTHER)\n");
  expect_anomaly(f, 0, 6, AnomalyKind::UnknownObject);
  expect_anomaly(f, 1, 8, AnomalyKind::UnknownObject);
  expect_anomaly(f, 2, 9, AnomalyKind::UnknownObject);
  expect_anomaly(f, 3, 11, AnomalyKind::UnknownObject);
  expect_anomaly(f, 4, 7, AnomalyKind::Unsupported); // the function never got its add_event
  TEST_ASSERT_EQUAL_UINT16(5, f.p.anomalies);
  TEST_ASSERT_EQUAL_UINT16(0, f.p.events);
}

// Constructs outside the grammar: an if block (every line of it), local, a table argument, five arguments, an
// object as a bare argument; the body still ends at its `end`; an arithmetic expression runs (P-47).  A top-level
// action runs at load.
void test_unsupported_constructs()
{
  Fixture f = parse_small("function EventsFor_DIN1_0()\n"
                          "if DIN1:get(0) == 1 then\n"
                          "DOU1:execute(0)\n"
                          "end\n"
                          "local x = 1\n"
                          "DOU1:set(0, {DIN1,0})\n"
                          "DOU1:execute(0, 1, 2, 3, 4, 5)\n"
                          "DOU1:set(0, DIN1:get(0) + 1)\n"
                          "DOU1:set(0, DIN1)\n"
                          "DOU1:execute(1)\n"
                          "end\n"
                          "DIN1:add_event(0, EventsFor_DIN1_0)\n"
                          "DOU1:execute(0)\n");
  const std::uint16_t lines[] = {7, 8, 9, 10, 11, 12, 14};
  TEST_ASSERT_EQUAL_UINT16(7, f.p.anomalies);
  for (std::uint16_t i = 0; i < 7; ++i)
  {
    expect_anomaly(f, i, lines[i], AnomalyKind::Unsupported);
  }
  const std::vector<Action> b = f.body("DIN1", 0);
  TEST_ASSERT_EQUAL_size_t(2, b.size()); // DOU1:set(0, DIN1:get(0) + 1) and DOU1:execute(1)
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(ArgKind::Expr), static_cast<std::uint8_t>(b[0].args[0].kind));
  TEST_ASSERT_EQUAL_UINT8(1, b[1].index);
  TEST_ASSERT_EQUAL_size_t(1, f.load_list().size()); // the top-level DOU1:execute(0)
}

// The items of a decoded Expr argument, in record order.
std::vector<Value> expr_items(const Fixture &f, const Value &v)
{
  std::vector<Value> out;
  std::uint16_t at = v.object;
  for (std::uint8_t k = 0; k < v.feature; ++k)
  {
    Value item;
    TEST_ASSERT_TRUE(expr_item(f.p, at, item));
    out.push_back(item);
  }
  return out;
}

// One expression item: its kind and (operators) its operator, (literals) its integer.
void expect_item(const Value &v, ArgKind kind, std::int64_t value)
{
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(kind), static_cast<std::uint8_t>(v.kind));
  if (kind == ArgKind::Op)
  {
    TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(value), v.feature);
  }
  else if (kind == ArgKind::Integer)
  {
    TEST_ASSERT_EQUAL_INT64(value, v.integer);
  }
}

// Arithmetic arguments (P-47) as reverse Polish items in Lua order and precedence: unary minus before `*`, a negative
// numeral after an operand as the binary minus, parentheses, a value of another CLU as an operand, two arguments of
// one execute sharing the item buffer, a parenthesised single operand kept as itself.
void test_expression_items()
{
  Fixture f = parse_small("v = 2 -- number\n_type[\"v\"] = \"number\"\n"
                          "function getVar(name)\nreturn _G[name]\nend\n"
                          "function EventsFor_DIN1_0()\n"
                          "DOU1:set(0, -DIN1:get(0)*2 - -3)\n"
                          "DOU1:set(0, (1+2)*CLU2:execute(0, \"DOU4:get(0)\"))\n"
                          "DOU1:execute(1, 4 -1, 2/getVar(\"v\"))\n"
                          "DOU1:set(0, (DIN1:get(0)))\n"
                          "end\nDIN1:add_event(0, EventsFor_DIN1_0)\n");
  TEST_ASSERT_EQUAL_UINT16(0, f.p.anomalies);
  const std::vector<Action> b = f.body("DIN1", 0);
  TEST_ASSERT_EQUAL_size_t(4, b.size());
  const auto op = [](ExprOp o) { return static_cast<std::int64_t>(o); };
  std::vector<Value> e = expr_items(f, b[0].args[0]);
  TEST_ASSERT_EQUAL_size_t(6, e.size());
  expect_item(e[0], ArgKind::Get, 0);
  expect_item(e[1], ArgKind::Op, op(ExprOp::Neg));
  expect_item(e[2], ArgKind::Integer, 2);
  expect_item(e[3], ArgKind::Op, op(ExprOp::Mul));
  expect_item(e[4], ArgKind::Integer, -3); // `- -3`: the binary minus, then the numeral -3
  expect_item(e[5], ArgKind::Op, op(ExprOp::Sub));
  e = expr_items(f, b[1].args[0]);
  TEST_ASSERT_EQUAL_size_t(5, e.size());
  expect_item(e[0], ArgKind::Integer, 1);
  expect_item(e[1], ArgKind::Integer, 2);
  expect_item(e[2], ArgKind::Op, op(ExprOp::Add));
  expect_item(e[3], ArgKind::Remote, 0);
  TEST_ASSERT_EQUAL_STRING("DOU4:get(0)", std::string(e[3].text).c_str());
  expect_item(e[4], ArgKind::Op, op(ExprOp::Mul));
  e = expr_items(f, b[2].args[0]);
  TEST_ASSERT_EQUAL_size_t(3, e.size());
  expect_item(e[1], ArgKind::Integer, 1);
  expect_item(e[2], ArgKind::Op, op(ExprOp::Sub));
  e = expr_items(f, b[2].args[1]);
  TEST_ASSERT_EQUAL_size_t(3, e.size());
  expect_item(e[1], ArgKind::Var, 0);
  expect_item(e[2], ArgKind::Op, op(ExprOp::Div));
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(ArgKind::Get), static_cast<std::uint8_t>(b[3].args[0].kind));
}

// Expression limits of the static engine (A-100, P-47): 16 items per action (17 refused), stack depth 4 (5 refused),
// operators outside + - * /, a table operand and a cut expression refused; each line one Unsupported anomaly.
void test_expression_limits()
{
  Fixture f = parse_small("function EventsFor_DIN1_0()\n"
                          "DOU1:set(0, 1+2+3+4+5+6+7+8+9)\n"
                          "DOU1:set(0, 1+2+3+4+5+6+7+8)\n"
                          "DOU1:set(0, 1*(2*(3*(4*5))))\n"
                          "DOU1:set(0, 1*(2*(3*4)))\n"
                          "DOU1:set(0, 1 % 2)\n"
                          "DOU1:set(0, {DIN1,0}+1)\n"
                          "DOU1:set(0, 1 +)\n"
                          "DOU1:set(0, (1)\n"
                          "end\nDIN1:add_event(0, EventsFor_DIN1_0)\n");
  const std::uint16_t lines[] = {7, 9, 11, 12, 13, 14};
  TEST_ASSERT_EQUAL_UINT16(6, f.p.anomalies);
  for (std::uint16_t i = 0; i < 6; ++i)
  {
    expect_anomaly(f, i, lines[i], AnomalyKind::Unsupported);
  }
  const std::vector<Action> b = f.body("DIN1", 0);
  TEST_ASSERT_EQUAL_size_t(2, b.size());
  TEST_ASSERT_EQUAL_UINT8(15, b[0].args[0].feature);
  TEST_ASSERT_EQUAL_UINT8(7, b[1].args[0].feature);
}

// A remote execute needs exactly one string after the index; a remote value needs `execute(m, "<text>")`.
void test_remote_execute_needs_string()
{
  Fixture f = parse_small("function EventsFor_DIN1_0()\nCLU2:execute(0, 5)\nCLU2:execute(0, \"a\", 1)\n"
                          "CLU2:execute(0, \"DOU1:set(0, 1)\")\nDOU1:set(0, CLU2:get(0))\n"
                          "DOU1:set(0, CLU2:execute(0, 5))\nend\nDIN1:add_event(0, EventsFor_DIN1_0)\n");
  expect_anomaly(f, 0, 7, AnomalyKind::Unsupported);
  expect_anomaly(f, 1, 8, AnomalyKind::Unsupported);
  expect_anomaly(f, 2, 10, AnomalyKind::Unsupported);
  expect_anomaly(f, 3, 11, AnomalyKind::Unsupported);
  TEST_ASSERT_EQUAL_UINT16(4, f.p.anomalies);
  const std::vector<Action> b = f.body("DIN1", 0);
  TEST_ASSERT_EQUAL_size_t(1, b.size());
  TEST_ASSERT_EQUAL_STRING("DOU1:set(0, 1)", std::string(b[0].args[0].text).c_str());
}

// User variables outside the OM forms: getVar/setVar/bare name of an undeclared name, a _type of one, a table
// value, the helpers missing (an undefined global: UserCall); a second declaration assigns again.
void test_variable_anomalies()
{
  Fixture f = parse_small("v = 1 -- number\nv = 2\n_type[\"w\"] = \"number\"\nt = {}\n"
                          "function EventsFor_DIN1_0()\nDOU1:set(0, getVar(\"nope\"))\nsetVar(\"nope\", 1)\n"
                          "DOU1:set(0, nope)\nDOU1:set(0, getVar(\"v\"))\nsetVar(\"v\", 3)\nDOU1:set(0, v)\nend\n"
                          "DIN1:add_event(0, EventsFor_DIN1_0)\n");
  expect_anomaly(f, 0, 8, AnomalyKind::UserVariable); // _type of an undeclared name
  expect_anomaly(f, 1, 9, AnomalyKind::UserVariable); // a table value
  expect_anomaly(f, 2, 11, AnomalyKind::UserCall);    // getVar without the helper
  expect_anomaly(f, 3, 12, AnomalyKind::UserCall);    // setVar without the helper
  expect_anomaly(f, 4, 14, AnomalyKind::UserCall);
  expect_anomaly(f, 5, 15, AnomalyKind::UserCall);
  TEST_ASSERT_EQUAL_UINT16(6, f.p.anomalies);
  TEST_ASSERT_EQUAL_UINT16(1, f.p.vars);
  TEST_ASSERT_EQUAL_size_t(2, f.load_list().size()); // v = 1 and v = 2
  const std::vector<Action> b = f.body("DIN1", 0);
  TEST_ASSERT_EQUAL_size_t(2, b.size()); // DOU1:set(0, nope) (a global, P-46) and DOU1:set(0, v)
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Global), k(b[0].args[0].kind));
  TEST_ASSERT_EQUAL_STRING("nope", std::string(b[0].args[0].text).c_str());
}

// Globals om.lua does not declare (operator 2026-10-19, P-46): getVar and the bare name read them by name (Global),
// setVar creates them (SetGlobal with the name and the value); an object or a CLU global stays UserVariable, a name
// above 100 characters NameTooLong, a _type text that is no OM type Unsupported.
void test_undeclared_globals()
{
  Fixture g = parse_small("function getVar(name)\n\treturn _G[name]\nend\n"
                          "function setVar(name, value)\nt = _type[name]\nif(t == \"string\") then\n"
                          "_G[name] = tostring(value)\nelseif(t == \"number\") then\n_G[name] = tonumber(value)\n"
                          "elseif(t == \"boolean\") then\n_G[name] = toboolean(value)\nelse\n_G[name] = value\n"
                          "end\nend\n"
                          "x = 1 -- time_stamp\n_type[\"x\"] = \"time_stamp\"\ny = 1\n_type[\"y\"] = \"date\"\n"
                          "function EventsFor_DIN1_0()\n"
                          "DOU1:set(0, getVar(\"nope\"))\nDOU1:set(0, getVar(\"DOU1\"))\n"
                          "setVar(\"fresh\", DIN1:get(0)+1)\nsetVar(\"SYSTEM\", 1)\n"
                          "setVar(\"" + std::string(101, 'n') + "\", 1)\nend\n"
                          "DIN1:add_event(0, EventsFor_DIN1_0)\n");
  expect_anomaly(g, 0, 24, AnomalyKind::Unsupported);  // _type["y"] = "date"
  expect_anomaly(g, 1, 27, AnomalyKind::UserVariable); // getVar("DOU1")
  expect_anomaly(g, 2, 29, AnomalyKind::UserVariable); // setVar("SYSTEM", 1)
  expect_anomaly(g, 3, 30, AnomalyKind::NameTooLong);
  TEST_ASSERT_EQUAL_UINT16(4, g.p.anomalies);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(VarType::TimeStamp),
                          static_cast<std::uint8_t>(g.p.t.vars[find_variable(g.p, "x")].type));
  const std::vector<Action> b = g.body("DIN1", 0);
  TEST_ASSERT_EQUAL_size_t(2, b.size());
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Global), k(b[0].args[0].kind));
  TEST_ASSERT_EQUAL_UINT8(k(ActionKind::SetGlobal), k(b[1].kind));
  TEST_ASSERT_EQUAL_UINT8(2, b[1].argc);
  TEST_ASSERT_EQUAL_STRING("fresh", std::string(b[1].args[0].text).c_str());
  TEST_ASSERT_EQUAL_UINT8(k(ArgKind::Expr), k(b[1].args[1].kind));
}

// A second body for the same object event (OM writes one per event, P-44) and an event index of 16 (the CLU keeps
// none, F-90) are Unsupported; their functions are dropped.
void test_binding_limits()
{
  Fixture f = parse_small("function EventsFor_DIN1_0()\nDOU1:execute(0)\nend\nDIN1:add_event(0, EventsFor_DIN1_0)\n"
                          "function EventsFor_DIN1_0b()\nDOU1:execute(1)\nend\nDIN1:add_event(0, EventsFor_DIN1_0b)\n"
                          "function EventsFor_DIN1_16()\nDOU1:execute(2)\nend\n"
                          "DIN1:add_event(16, EventsFor_DIN1_16)\n");
  expect_anomaly(f, 0, 13, AnomalyKind::Unsupported);
  expect_anomaly(f, 1, 17, AnomalyKind::Unsupported);
  TEST_ASSERT_EQUAL_UINT16(1, f.p.events);
  TEST_ASSERT_EQUAL_UINT16(1, f.p.actions);
  TEST_ASSERT_EQUAL_UINT8(1, f.object("DIN1").events);
}

// A function bound to two events: both events read the same records.
void test_function_bound_twice()
{
  Fixture f = parse_small("function EventsFor_DIN1_0()\nDOU1:execute(0)\nDOU1:execute(1)\nend\n"
                          "DIN1:add_event(0, EventsFor_DIN1_0)\nDIN1:add_event(3, EventsFor_DIN1_0)\n");
  const std::uint16_t o = find_object(f.p, "DIN1");
  TEST_ASSERT_EQUAL_UINT16(slot_ref(f.p, o, 0, 0), slot_ref(f.p, o, 3, 0));
  TEST_ASSERT_EQUAL_UINT16(slot_ref(f.p, o, 0, 1), slot_ref(f.p, o, 3, 1));
  TEST_ASSERT_EQUAL_UINT16(2, f.p.actions);
  TEST_ASSERT_EQUAL_UINT16(2, f.p.events);
}

// The string buffer of a variable: none for number and boolean, the minimum or the longest string literal stored
// into it (declaration or setVar) with its NUL for the others.
void test_variable_buffers()
{
  Fixture f = parse_small("a = 1 -- number\n_type[\"a\"] = \"number\"\n"
                          "b = true -- boolean\n_type[\"b\"] = \"boolean\"\n"
                          "c = \"" + std::string(40, 'c') + "\" -- string\n_type[\"c\"] = \"string\"\nd = 0\n"
                          "function setVar(name, value)\nt = _type[name]\nif(t == \"string\") then\n"
                          "_G[name] = tostring(value)\nelseif(t == \"number\") then\n_G[name] = tonumber(value)\n"
                          "elseif(t == \"boolean\") then\n_G[name] = toboolean(value)\nelse\n_G[name] = value\n"
                          "end\nend\n"
                          "function EventsFor_DIN1_0()\nsetVar(\"d\", \"" + std::string(20, 'd') + "\")\nend\n"
                          "DIN1:add_event(0, EventsFor_DIN1_0)\n");
  TEST_ASSERT_EQUAL_UINT16(0, f.p.anomalies);
  TEST_ASSERT_EQUAL_UINT16(kNone, f.p.t.vars[find_variable(f.p, "a")].text);
  TEST_ASSERT_EQUAL_UINT16(kNone, f.p.t.vars[find_variable(f.p, "b")].text);
  // The longest literal with its NUL rounded up to 64 B (P-45): 41 -> 64, 21 -> 64; a 64-byte literal (65 with the
  // NUL) takes 128, one of 1000 bytes the bound 700.
  TEST_ASSERT_EQUAL_UINT16(64, f.p.t.vars[find_variable(f.p, "c")].text_cap);
  TEST_ASSERT_EQUAL_UINT16(64, f.p.t.vars[find_variable(f.p, "d")].text_cap);
  TEST_ASSERT_EQUAL_UINT16(128, f.counted.var_text);
  TEST_ASSERT_EQUAL_UINT16(128, f.p.t.var_text_cap);
  TEST_ASSERT_EQUAL_UINT16(64, text_buffer_bytes(64, 64, 700));
  TEST_ASSERT_EQUAL_UINT16(128, text_buffer_bytes(65, 64, 700));
  TEST_ASSERT_EQUAL_UINT16(640, text_buffer_bytes(640, 64, 700));
  TEST_ASSERT_EQUAL_UINT16(700, text_buffer_bytes(641, 64, 700));
  TEST_ASSERT_EQUAL_UINT16(700, text_buffer_bytes(1001, 64, 700));
  TEST_ASSERT_EQUAL_UINT16(1001, text_buffer_bytes(1001, 0, 0));
}

// The name count is exact for OM declarations and the names block holds every name.
void test_name_count()
{
  char line[512];
  NameScan scan(line, sizeof line);
  scan.feed(kc868_om());
  const NameCounts c = scan.finish();
  TEST_ASSERT_EQUAL_UINT32(66, c.objects);
  TEST_ASSERT_EQUAL_UINT32(2, c.vars);
  TEST_ASSERT_EQUAL_UINT32(sizeof "tempTest" + sizeof "strTest", c.name_bytes);
  const NamesLayout l = names_layout(c, 64);
  TEST_ASSERT_EQUAL_UINT16(64, l.objects); // capped at the object slots
}

// The OM helper functions pass only with their exact text: a changed line is Unsupported and the rest of the
// function too, up to its end; parsing continues after it.
void test_helper_functions_exact_text()
{
  Fixture same = parse_small("function getVar(name)\n\treturn _G[name]\nend\n_type = {}\n");
  TEST_ASSERT_EQUAL_UINT16(0, same.p.anomalies);
  Fixture changed = parse_small("function getVar(name)\nreturn _G[name] or 0\nend\nfunction setVar(name, value)\n"
                                "t = _type[name]\nif(t == \"string\") then\nprint(1)\nend\nend\nx = {}\n");
  expect_anomaly(changed, 0, 7, AnomalyKind::Unsupported);
  expect_anomaly(changed, 1, 8, AnomalyKind::Unsupported);
  expect_anomaly(changed, 2, 12, AnomalyKind::Unsupported);
  expect_anomaly(changed, 3, 13, AnomalyKind::Unsupported);
  expect_anomaly(changed, 4, 14, AnomalyKind::Unsupported);
  expect_anomaly(changed, 5, 15, AnomalyKind::UserVariable);
  TEST_ASSERT_EQUAL_UINT16(6, changed.p.anomalies);
  TEST_ASSERT_FALSE(changed.p.get_var);
  TEST_ASSERT_FALSE(changed.p.set_var);
}

// Functions that are not event functions: with parameters, one-line, unclosed at the end of the file.
void test_other_functions()
{
  Fixture f = parse_small("function myFn(a)\nDOU1:execute(0)\nend\nfunction f() end\nfunction EventsFor_DIN1_0()\n"
                          "DOU1:execute(0)\n");
  expect_anomaly(f, 0, 6, AnomalyKind::Unsupported);
  expect_anomaly(f, 1, 7, AnomalyKind::Unsupported);
  expect_anomaly(f, 2, 8, AnomalyKind::Unsupported);
  expect_anomaly(f, 3, 9, AnomalyKind::Unsupported);
  expect_anomaly(f, 4, 10, AnomalyKind::Unsupported); // unclosed at the end of the file
  TEST_ASSERT_EQUAL_UINT16(5, f.p.anomalies);
  TEST_ASSERT_EQUAL_UINT16(0, f.p.actions);
}

// Names longer than kept: an object (24 characters) and a function name (48 characters, its body up to `end` not
// run); 23 and 47 fit.
void test_name_too_long()
{
  const std::string ok23(23, 'A');
  const std::string long24(24, 'B');
  const std::string fn47 = "EventsFor_" + std::string(37, 'C');
  const std::string fn48 = "EventsFor_" + std::string(38, 'D');
  const std::string objects = ok23 + " = OBJECT:new(4, mm_1, 2, \"" + ok23 + "\")\n" + long24 +
                              " = OBJECT:new(4, mm_1, 3, \"" + long24 + "\")\n";
  Fixture f = parse_small(objects + "function " + fn47 + "()\nDOU1:execute(0)\nend\nDIN1:add_event(0, " + fn47 +
                          ")\nfunction " + fn48 + "()\nend\n");
  expect_anomaly(f, 0, 7, AnomalyKind::NameTooLong);
  expect_anomaly(f, 1, 12, AnomalyKind::NameTooLong);
  expect_anomaly(f, 2, 13, AnomalyKind::Unsupported); // the `end` of the refused function
  TEST_ASSERT_EQUAL_UINT16(3, f.p.anomalies);
  TEST_ASSERT_NOT_EQUAL(kNone, find_object(f.p, ok23));
  TEST_ASSERT_EQUAL_UINT16(1, f.p.events);
}

// Declarations outside the OM forms: a second own CLU, a name that differs from its string, a duplicate name, an
// OBJECT:new with one argument.
void test_bad_declarations()
{
  Fixture f = parse_small("CLU3 = OBJECT:new(0, 0xA4D0B2F, \"CLU3\")\nDOU9 = OBJECT:new(4, mm_1, 1, \"DOU8\")\n"
                          "DOU1 = OBJECT:new(4, mm_1, 1, \"DOU1\")\nX = OBJECT:new(4)\n");
  for (std::uint16_t i = 0; i < 4; ++i)
  {
    expect_anomaly(f, i, static_cast<std::uint16_t>(6 + i), AnomalyKind::Unsupported);
  }
  TEST_ASSERT_EQUAL_UINT16(5, f.p.objects);
}

// Every closed body is reported to the observer with its name, header line, lines and actions.
void test_function_observer()
{
  struct Seen
  {
    int count = 0;
    std::string last;
    std::uint16_t lines = 0;
  } seen;
  Fixture f;
  f.om(kc868_om(), 0, [](void *ctx, const FunctionInfo &info) {
    Seen &s = *static_cast<Seen *>(ctx);
    ++s.count;
    s.last = std::string(info.name);
    s.lines = info.lines;
  }, &seen);
  TEST_ASSERT_EQUAL_INT(9, seen.count);
  TEST_ASSERT_EQUAL_STRING("EventsFor_DIN2204_0", seen.last.c_str());
  TEST_ASSERT_EQUAL_UINT16(5, seen.lines);
}

// Numerals as the Lua 5.3 lexer of the CLU reads them (64-bit lua_Integer, double; P-10).
void test_numerals()
{
  Number n = parse_number("0xA4D0C66");
  TEST_ASSERT_EQUAL_INT64(0x0A4D0C66, n.integer);
  n = parse_number("0x014800030001");
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(NumKind::Integer), static_cast<std::uint8_t>(n.kind));
  TEST_ASSERT_EQUAL_INT64(0x014800030001LL, n.integer);
  n = parse_number("0x1ffffffffffffffff"); // hex wraps around modulo 2^64
  TEST_ASSERT_EQUAL_INT64(-1, n.integer);
  n = parse_number("2147483648"); // 0x7fffffff+1 stays an integer on the CLU (P-10)
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(NumKind::Integer), static_cast<std::uint8_t>(n.kind));
  TEST_ASSERT_EQUAL_INT64(2147483648LL, n.integer);
  n = parse_number("9223372036854775807");
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(NumKind::Integer), static_cast<std::uint8_t>(n.kind));
  n = parse_number("9223372036854775808"); // decimal overflow is a float
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(NumKind::Float), static_cast<std::uint8_t>(n.kind));
  TEST_ASSERT_TRUE(n.number == 9223372036854775808.0);
  n = parse_number("-5");
  TEST_ASSERT_EQUAL_INT64(-5, n.integer);
  n = parse_number("-0.004");
  TEST_ASSERT_TRUE(n.number == -0.004);
  n = parse_number("1e3");
  TEST_ASSERT_TRUE(n.number == 1000.0);
  n = parse_number(".5");
  TEST_ASSERT_TRUE(n.number == 0.5);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(NumKind::Bad),
                          static_cast<std::uint8_t>(parse_number("0x1p4").kind));
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(NumKind::Bad), static_cast<std::uint8_t>(parse_number("3e").kind));
}

// Numerals beyond the double range are inf, below it 0 (the CLU's strtod without errno check), Z-865 A5-02.
void test_numerals_out_of_range()
{
  Number n = parse_number("1e400");
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(NumKind::Float), static_cast<std::uint8_t>(n.kind));
  TEST_ASSERT_TRUE(std::isinf(n.number) && n.number > 0);
  n = parse_number("-1e400");
  TEST_ASSERT_TRUE(std::isinf(n.number) && n.number < 0);
  n = parse_number("1e-400");
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(NumKind::Float), static_cast<std::uint8_t>(n.kind));
  TEST_ASSERT_TRUE(n.number == 0.0);
  n = parse_number("1E+400");
  TEST_ASSERT_TRUE(std::isinf(n.number));
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(NumKind::Bad), static_cast<std::uint8_t>(parse_number("--5").kind));
}

// Module declarations of the production om.lua keep the whole hardware type and the 32-bit serial number; an
// address above 32 bits is not an OM form.
void test_module_declaration_values()
{
  Fixture f = parse_small("mm_3986508003 = OBJECT:new(2, 0xed9d48e3, 0x014800030001, \"ed9d48e3\") -- 3986508003 0 ff\n"
                          "mm_x = OBJECT:new(2, 0x1ed9d48e3, 0x1e, \"x\")\n");
  const Object &m = f.object("mm_3986508003");
  TEST_ASSERT_EQUAL_HEX32(0xed9d48e3u, m.address);
  TEST_ASSERT_TRUE(m.hw_type == 0x014800030001ULL);
  expect_anomaly(f, 0, 7, AnomalyKind::Unsupported);
  TEST_ASSERT_EQUAL_UINT16(1, f.p.anomalies);
}

// Strings: escapes decoded in place, `--` inside a string is no comment, bad escapes and long brackets refused.
void test_strings_and_comments()
{
  char line[] = "X(\"a\\\"b\\\\c\\65\\x41\", '--', 'q') -- comment";
  Tokens t;
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(LexResult::Ok),
                          static_cast<std::uint8_t>(tokenize(line, static_cast<std::uint16_t>(std::strlen(line)), t)));
  TEST_ASSERT_EQUAL_UINT8(8, t.count);
  TEST_ASSERT_EQUAL_STRING("a\"b\\cAA", std::string(token_text(line, t.tok[2])).c_str());
  TEST_ASSERT_EQUAL_STRING("--", std::string(token_text(line, t.tok[4])).c_str());
  const char *bad[] = {"X(\"\\z\")", "X(\"\\256\")", "X(\"open)", "X([[long]])", "--[[ long comment", "X(\"\\0\")"};
  for (const char *b : bad)
  {
    char copy[32];
    std::strcpy(copy, b);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(static_cast<std::uint8_t>(LexResult::BadString),
                                    static_cast<std::uint8_t>(tokenize(copy, static_cast<std::uint16_t>(
                                                                                 std::strlen(copy)), t)),
                                    b);
  }
}

// More tokens than kMaxTokens make the line Unsupported (tokenizer refuses it).
void test_too_many_tokens()
{
  std::string line = "X(";
  for (int i = 0; i < 25; ++i)
  {
    line += "1,";
  }
  line += "1)";
  Tokens t;
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(LexResult::TooManyTokens),
                          static_cast<std::uint8_t>(tokenize(line.data(), static_cast<std::uint16_t>(line.size()), t)));
}

// main.lua of the fixed shape: the checkAlive id, complete, no anomaly of its own (`require "user"` only keeps its
// line for note_user_script(), A-101 as decided 2026-10-19); the same in one-byte chunks.
void test_main_lua_shape()
{
  const std::string text = read_file(here("kc868_main.lua"));
  TEST_ASSERT_FALSE(text.empty());
  for (const std::size_t chunk : {std::size_t{0}, std::size_t{1}})
  {
    Fixture f;
    f.main(text, chunk);
    TEST_ASSERT_TRUE(f.p.main_complete);
    TEST_ASSERT_EQUAL_STRING("05f5e102", f.p.check_alive);
    TEST_ASSERT_EQUAL_UINT16(0, f.p.anomalies);
    TEST_ASSERT_EQUAL_UINT16(3, f.p.user_line);
  }
}

// main.lua with another line, a misplaced collectgarbage and a missing part: Unsupported lines and one Missing.
void test_main_lua_deviations()
{
  Fixture f;
  f.main("require \"user\"\nrequire \"om\"\nprint(1)\nfunction checkAlive()\ncollectgarbage(\"collect\")\n"
         "return \"12345678\"\nend\nSYSTEM.Init()\n");
  TEST_ASSERT_FALSE(f.p.main_complete);
  TEST_ASSERT_EQUAL_STRING("12345678", f.p.check_alive);
  TEST_ASSERT_EQUAL_UINT16(1, f.p.user_line);
  expect_anomaly(f, 0, 3, AnomalyKind::Unsupported, File::Main);
  expect_anomaly(f, 1, 5, AnomalyKind::Unsupported, File::Main);
  expect_anomaly(f, 2, 0, AnomalyKind::Missing, File::Main);
  TEST_ASSERT_EQUAL_UINT16(3, f.p.anomalies);

  Fixture longid;
  longid.main("require \"user\"\nrequire \"om\"\nfunction checkAlive()\nreturn \"0123456789abcdef\"\nend\n"
              "SYSTEM.Init()\nrepeat\nSYSTEM.Loop()\nuntil 1==2\n");
  TEST_ASSERT_TRUE(longid.p.main_complete);
  TEST_ASSERT_EQUAL_STRING("", longid.p.check_alive);
  expect_anomaly(longid, 0, 4, AnomalyKind::NameTooLong, File::Main);
}

// The parts the executor follows (stage 10): `require "om"` and `SYSTEM.Init()` are flagged when read in their order;
// a main.lua that stops after the require of om has no SYSTEM.Init; getVar is flagged only for its exact OM text.
void test_main_and_helper_flags()
{
  Fixture full;
  full.main(read_file(here("kc868_main.lua")));
  TEST_ASSERT_TRUE(full.p.om_required);
  TEST_ASSERT_TRUE(full.p.system_init);
  Fixture part;
  part.main("require \"user\"\nrequire \"om\"\n");
  TEST_ASSERT_TRUE(part.p.om_required);
  TEST_ASSERT_FALSE(part.p.system_init);
  Fixture none;
  none.main("require \"om\"\n");
  TEST_ASSERT_FALSE(none.p.om_required);
  Fixture helper;
  helper.om("function getVar(name)\n\treturn _G[name]\nend\n");
  TEST_ASSERT_TRUE(helper.p.get_var);
  TEST_ASSERT_EQUAL_UINT16(0, helper.p.anomalies);
  Fixture other;
  other.om("function getVar(name)\n\treturn _G[name] or 0\nend\n");
  TEST_ASSERT_FALSE(other.p.get_var);
  Fixture absent;
  absent.om("_type = {}\n");
  TEST_ASSERT_FALSE(absent.p.get_var);
}

// The status ids of every anomaly kind and file (the JSON of /api/status), and the fallback.
void test_anomaly_names()
{
  TEST_ASSERT_EQUAL_STRING("user_call", anomaly_kind_name(AnomalyKind::UserCall));
  TEST_ASSERT_EQUAL_STRING("user_script", anomaly_kind_name(AnomalyKind::UserScript));
  TEST_ASSERT_EQUAL_STRING("missing_file", anomaly_kind_name(AnomalyKind::MissingFile));
  TEST_ASSERT_EQUAL_STRING("module_type", anomaly_kind_name(AnomalyKind::ModuleType));
  TEST_ASSERT_EQUAL_STRING("table_full", anomaly_kind_name(AnomalyKind::TableFull));
  TEST_ASSERT_EQUAL_STRING("unsupported", anomaly_kind_name(static_cast<AnomalyKind>(200)));
  TEST_ASSERT_EQUAL_STRING("om", file_name(File::Om));
  TEST_ASSERT_EQUAL_STRING("main", file_name(File::Main));
  TEST_ASSERT_EQUAL_STRING("user", file_name(File::User));
}

// Body sizes of the production om.lua (FunctionObserver): counts of EventsFor_ bodies by line count.
struct BodySizes
{
  int bodies = 0;
  int by_lines[6] = {};
};

// Observer of test_production_om: counts the EventsFor_ bodies and their line counts.
void count_body(void *ctx, const FunctionInfo &info)
{
  BodySizes &s = *static_cast<BodySizes *>(ctx);
  if (info.name.starts_with("EventsFor_"))
  {
    ++s.bodies;
    ++s.by_lines[info.lines < 5 ? info.lines : 5];
  }
}

// The production om.lua of OPENCLU_OM_PROJECT_DIR (37-module CLU, skipped without it) through the KC868 512 B line
// buffer: 158 EventsFor_ bodies with 135/16/5/2 bodies of 1/2/3/4 lines, every user call flagged (61 in events plus
// onInitScript), the OM helpers not flagged, nothing unsupported.
void test_production_om()
{
  const std::string om = test_support::om_project_file("om.lua");
  if (om.empty())
  {
    TEST_IGNORE_MESSAGE(test_support::kOmProjectSkip);
  }
  Caps caps;
  caps.objects = 400;
  caps.anomalies = 500;
  Fixture f(caps);
  BodySizes sizes;
  f.om(om, 256, count_body, &sizes);
  TEST_ASSERT_EQUAL_INT(158, sizes.bodies);
  TEST_ASSERT_EQUAL_INT(135, sizes.by_lines[1]);
  TEST_ASSERT_EQUAL_INT(16, sizes.by_lines[2]);
  TEST_ASSERT_EQUAL_INT(5, sizes.by_lines[3]);
  TEST_ASSERT_EQUAL_INT(2, sizes.by_lines[4]);
  TEST_ASSERT_EQUAL_INT(0, sizes.by_lines[0] + sizes.by_lines[5]);
  TEST_ASSERT_EQUAL_UINT16(62, count_of(f.p, AnomalyKind::UserCall));
  TEST_ASSERT_EQUAL_UINT16(0, count_of(f.p, AnomalyKind::Unsupported));
  TEST_ASSERT_EQUAL_UINT16(0, count_of(f.p, AnomalyKind::UserVariable)); // 23 variables, their _type and Storage lines
  TEST_ASSERT_EQUAL_UINT16(23, f.p.vars);
  TEST_ASSERT_EQUAL_UINT16(46, f.p.loads); // 23 start values, 23 Storage registrations
  TEST_ASSERT_EQUAL_UINT16(12, count_of(f.p, AnomalyKind::LineTooLong));  // 1368-byte schedule strings
  TEST_ASSERT_EQUAL_UINT16(0, count_of(f.p, AnomalyKind::UnknownObject));
  TEST_ASSERT_EQUAL_UINT16(0, count_of(f.p, AnomalyKind::TableFull));
  TEST_ASSERT_EQUAL_UINT16(385, f.p.objects);
  TEST_ASSERT_EQUAL_UINT16(111, f.p.events); // 159 bodies, 48 bound to virtual objects
  TEST_ASSERT_EQUAL_size_t(1632, f.body(test_support::om_clu_name(om).c_str(), kOnInitEvent).size());
  TEST_ASSERT_EQUAL_UINT32(total_anomalies(f.p), f.p.anomalies + f.p.anomalies_dropped);
  TEST_ASSERT_EQUAL_UINT32(f.counted.record_bytes, f.p.record_bytes);
  char figures[320];
  std::snprintf(figures, sizeof figures,
                "production om.lua: names block %u B (%u objects, %u variables), action pool %u B (refs %u, load %u, "
              "records %u B in %u actions, variable text %u B, anomaly list %u), events %u",
              static_cast<unsigned>(names_layout(NameCounts{f.p.objects, f.p.vars, f.p.names}, 400).bytes),
              static_cast<unsigned>(f.p.objects), static_cast<unsigned>(f.p.vars),
              static_cast<unsigned>(f.layout.bytes), static_cast<unsigned>(f.counted.refs),
              static_cast<unsigned>(f.counted.loads), static_cast<unsigned>(f.counted.record_bytes),
              static_cast<unsigned>(f.p.actions), static_cast<unsigned>(f.counted.var_text),
              static_cast<unsigned>(f.layout.anomalies), static_cast<unsigned>(f.p.events));
  TEST_MESSAGE(figures);
}

// The production main.lua of OPENCLU_OM_PROJECT_DIR (skipped without it): complete, checkAlive id equal to line 2
// of the config.txt next to it.
void test_production_main()
{
  const std::string text = test_support::om_project_file("main.lua");
  const std::string config = test_support::om_project_file("config.txt");
  if (text.empty() || config.empty())
  {
    TEST_IGNORE_MESSAGE(test_support::kOmProjectSkip);
  }
  Fixture f;
  f.main(text);
  TEST_ASSERT_TRUE(f.p.main_complete);
  TEST_ASSERT_EQUAL_STRING(test_support::config_line(config, 2).c_str(), f.p.check_alive);
  TEST_ASSERT_EQUAL_UINT16(0, f.p.anomalies);
}

// reset() starts an empty program on the same tables (nothing of the previous parse stays).
void test_reset_clears()
{
  Fixture f;
  f.load(read_file(here("kc868_main.lua")), kc868_om());
  const Tables t = f.p.t;
  reset(f.p, f.p.t);
  TEST_ASSERT_EQUAL_UINT16(0, f.p.objects);
  TEST_ASSERT_EQUAL_UINT16(0, f.p.vars);
  TEST_ASSERT_EQUAL_UINT16(0, f.p.actions);
  TEST_ASSERT_EQUAL_UINT32(0, f.p.record_bytes);
  TEST_ASSERT_EQUAL_UINT16(0, f.p.anomalies);
  TEST_ASSERT_EQUAL_UINT16(0, count_of(f.p, AnomalyKind::UserCall));
  TEST_ASSERT_EQUAL_STRING("", f.p.check_alive);
  TEST_ASSERT_FALSE(f.p.main_complete);
  TEST_ASSERT_FALSE(f.p.fill);
  TEST_ASSERT_EQUAL_UINT16(64, f.p.var_text_step);
  TEST_ASSERT_EQUAL_UINT16(700, f.p.var_text_max);
  TEST_ASSERT_TRUE(t.records == f.p.t.records);
}

// Runs every test.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_kc868_objects);
  RUN_TEST(test_kc868_events);
  RUN_TEST(test_kc868_actions);
  RUN_TEST(test_kc868_argument_kinds);
  RUN_TEST(test_kc868_variables);
  RUN_TEST(test_kc868_init_actions);
  RUN_TEST(test_slot_layout);
  RUN_TEST(test_pool_equals_records);
  RUN_TEST(test_record_bytes);
  RUN_TEST(test_record_round_trip);
  RUN_TEST(test_kc868_anomalies);
  RUN_TEST(test_chunks_split_anywhere);
  RUN_TEST(test_crlf_and_missing_final_lf);
  RUN_TEST(test_line_reader_cr_line_ends);
  RUN_TEST(test_comment_ends_at_lone_cr);
  RUN_TEST(test_line_length_limit);
  RUN_TEST(test_records_full);
  RUN_TEST(test_object_table_full);
  RUN_TEST(test_anomaly_list_full);
  RUN_TEST(test_unknown_objects);
  RUN_TEST(test_unsupported_constructs);
  RUN_TEST(test_expression_items);
  RUN_TEST(test_expression_limits);
  RUN_TEST(test_remote_execute_needs_string);
  RUN_TEST(test_variable_anomalies);
  RUN_TEST(test_undeclared_globals);
  RUN_TEST(test_binding_limits);
  RUN_TEST(test_function_bound_twice);
  RUN_TEST(test_variable_buffers);
  RUN_TEST(test_name_count);
  RUN_TEST(test_helper_functions_exact_text);
  RUN_TEST(test_other_functions);
  RUN_TEST(test_name_too_long);
  RUN_TEST(test_bad_declarations);
  RUN_TEST(test_function_observer);
  RUN_TEST(test_numerals);
  RUN_TEST(test_top_level_anonymous_function_not_loaded);
  RUN_TEST(test_anonymous_function_inside_event_body);
  RUN_TEST(test_numerals_out_of_range);
  RUN_TEST(test_module_declaration_values);
  RUN_TEST(test_strings_and_comments);
  RUN_TEST(test_too_many_tokens);
  RUN_TEST(test_main_lua_shape);
  RUN_TEST(test_main_lua_deviations);
  RUN_TEST(test_main_and_helper_flags);
  RUN_TEST(test_anomaly_names);
  RUN_TEST(test_production_om);
  RUN_TEST(test_production_main);
  RUN_TEST(test_reset_clears);
  RUN_TEST(test_load_after_unbound_function);
  return UNITY_END();
}

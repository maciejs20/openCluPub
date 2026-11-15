// req: bodies of the static engine (lib/clu/clu_static_script req_grammar / req_answer, LITE stage 9): the shared
// vectors of test/native/support/req_vectors.txt (the same answers as the Lua engine in test_req_vectors), the F-32
// length caps, the client calls and the host order, the anomaly kinds of refused bodies (A-104), the counters, the
// Lua blanks and comments of a body, the body rewrite of client_source (F-34), and the user.lua content check
// (A-101, operator 2026-10-19), and the cluBridge Names and Health templates (Z-854).
// Run: bash .claude/skills/openclu-coding/test.sh test_static_req

#include <unity.h>

#include "clu_static_script.h"
#include "client_source.h"
#include "lua_lexer.h"
#include "om_grammar.h"
#include "req_templates.h"

#include "../../support/clubridge_bodies.h"
#include "../../support/req_vectors.h"

#include <cstdio>
#include <cstring>
#include <deque>
#include <limits>
#include <string>
#include <vector>

using namespace grenton::static_script;

namespace
{

// An enumerator as int, for the Unity integer asserts.
template <typename E> int ei(E v)
{
  return static_cast<int>(v);
}

// Object kind of a vector "object" line.
ObjectKind kind_of(const std::string &word)
{
  if (word == "clu")
  {
    return ObjectKind::Clu;
  }
  if (word == "remote")
  {
    return ObjectKind::RemoteClu;
  }
  if (word == "module")
  {
    return ObjectKind::Module;
  }
  if (word == "storage")
  {
    return ObjectKind::Storage;
  }
  return word == "virtual" ? ObjectKind::Virtual : ObjectKind::Element;
}

// Name of an anomaly kind as the vector file writes it.
const char *anomaly_name(AnomalyKind k)
{
  static const char *const kNames[kAnomalyKinds] = {"UserCall",      "Unsupported",  "LineTooLong",   "TableFull",
                                                     "UnknownObject", "UserVariable", "VirtualObject", "NameTooLong",
                                                     "Missing",       "UserScript"};
  return kNames[static_cast<std::size_t>(k)];
}

// Name of a NoAnswer reason as the vector file writes it.
const char *no_answer_name(NoAnswer n)
{
  static const char *const kNames[kNoAnswerKinds] = {"None", "CallError", "NoCheckAlive", "ReportTooLong",
                                                      "ClientMemory"};
  return kNames[static_cast<std::size_t>(n)];
}

// One host call, in order (host_log).
struct HostCall
{
  std::string what;
  std::uint16_t object = kNone;
  std::uint8_t index = 0;
  std::uint8_t argc = 0;
  std::string ip;
  std::uint16_t port = 0;
  std::uint32_t id = 0;
  std::vector<ReqEntry> entries;
};

// A host call record of `what` with its object, index and argument count.
HostCall host_call(const char *what, std::uint16_t object = kNone, std::uint8_t index = 0, std::uint8_t argc = 0)
{
  HostCall c;
  c.what = what;
  c.object = object;
  c.index = index;
  c.argc = argc;
  return c;
}

// A program with the vector objects and a fake host answering from the vector file.
struct Fixture
{
  test_support::VectorSet set;
  std::vector<Object> objects = std::vector<Object>(32);
  Program p;
  std::deque<std::string> literals; // decoded literal texts (stable addresses)
  std::vector<HostCall> log;
  bool fail_get = false;
  bool fail_keep = false;
  std::vector<char> body;
  char out[kReqAnswerCap];

  // Loads the vector file into the program (objects in file order) and the checkAlive id.
  Fixture()
  {
    set = test_support::load_req_vectors();
    Tables t;
    t.objects = objects.data();
    t.object_cap = static_cast<std::uint16_t>(objects.size());
    reset(p, t);
    for (const test_support::VecObject &o : set.objects)
    {
      Object &obj = objects[p.objects++];
      std::snprintf(obj.name, sizeof obj.name, "%s", o.name.c_str());
      obj.kind = kind_of(o.kind);
    }
    std::snprintf(p.check_alive, sizeof p.check_alive, "%s", set.alive.c_str());
    // The vector om.lua of the Lua side defines the OM helpers (Z-700, Z-740).
    p.get_var = true;
    p.set_var = true;
    p.to_boolean = true;
  }

  // The value of a Lua literal of the vector file.
  Value literal(const std::string &text)
  {
    literals.push_back(text);
    std::string &buf = literals.back();
    Tokens tk;
    TEST_ASSERT_EQUAL_INT(ei(LexResult::Ok), ei(tokenize(buf.data(), static_cast<std::uint16_t>(buf.size()), tk)));
    Literal lit;
    TEST_ASSERT_TRUE(tk.count == 1 && literal_token(buf.data(), tk.tok[0], lit));
    Value v;
    v.kind = lit.kind;
    v.integer = lit.integer;
    v.number = lit.number;
    v.text = lit.text;
    return v;
  }

  // Host get: the value or rep of the vector object, nil when none.
  static bool get(void *ctx, std::uint16_t object, std::uint8_t feature, Value &out)
  {
    Fixture &f = *static_cast<Fixture *>(ctx);
    f.log.push_back(host_call("get", object, feature));
    if (f.fail_get)
    {
      return false;
    }
    const test_support::VecObject &o = f.set.objects[object];
    out = Value{};
    if (const auto rep = o.reps.find(feature); rep != o.reps.end())
    {
      out.kind = ArgKind::String;
      out.text = rep->second;
    }
    else if (const auto val = o.values.find(feature); val != o.values.end())
    {
      out = f.literal(val->second);
    }
    return true;
  }

  // Host set: nil.
  static bool set_fn(void *ctx, std::uint16_t object, std::uint8_t feature, const Value &, Value &out)
  {
    static_cast<Fixture *>(ctx)->log.push_back(host_call("set", object, feature));
    out = Value{};
    return true;
  }

  // Host execute: the listed result, nil when none.
  static bool execute(void *ctx, std::uint16_t object, std::uint8_t method, const Value *, std::uint8_t argc,
                      Value &out)
  {
    Fixture &f = *static_cast<Fixture *>(ctx);
    f.log.push_back(host_call("execute", object, method, argc));
    const test_support::VecObject &o = f.set.objects[object];
    const auto r = o.results.find(method);
    out = r != o.results.end() ? f.literal(r->second) : Value{};
    return true;
  }

  // Host client drop: logged.
  static void drop(void *ctx, const ClientKey &key)
  {
    HostCall c = host_call("drop");
    c.ip = std::string(key.ip);
    c.port = key.port;
    c.id = key.id;
    static_cast<Fixture *>(ctx)->log.push_back(c);
  }

  // Host client keep: logged with the list entries; fails when fail_keep.
  static bool keep(void *ctx, const ClientKey &key, const Program &p, const ReqList &list)
  {
    Fixture &f = *static_cast<Fixture *>(ctx);
    HostCall c = host_call("keep");
    c.ip = std::string(key.ip);
    c.port = key.port;
    c.id = key.id;
    std::uint16_t cursor = 0;
    ReqEntry e;
    while (list_entry(p, list, cursor, e))
    {
      c.entries.push_back(e);
    }
    f.log.push_back(c);
    return !f.fail_keep;
  }

  // The host of this fixture.
  ReqHost host()
  {
    ReqHost h;
    h.ctx = this;
    h.get = &Fixture::get;
    h.set = &Fixture::set_fn;
    h.execute = &Fixture::execute;
    h.client_drop = &Fixture::drop;
    h.client_keep = &Fixture::keep;
    return h;
  }

  // Parses `text` (copied into the body buffer) into `call`.
  ReqParse parse(const std::string &text, ReqCall &call)
  {
    body.assign(text.begin(), text.end());
    body.push_back('\0');
    return parse_req(p, body.data(), text.size(), call);
  }

  // Parses and answers `text`; fails the test when the body is refused.
  ReqAnswer run(const std::string &text, std::size_t report_max = SIZE_MAX)
  {
    ReqCall call;
    const ReqParse r = parse(text, call);
    TEST_ASSERT_TRUE_MESSAGE(r.ok, text.c_str());
    return answer_req(p, call, host(), report_max, out);
  }

  // Refusal kind of `text` (fails the test when it is accepted).
  AnomalyKind refused(const std::string &text)
  {
    ReqCall call;
    const ReqParse r = parse(text, call);
    TEST_ASSERT_FALSE_MESSAGE(r.ok, text.c_str());
    return r.kind;
  }

  // Adds a declared object `name` of `kind` after the vector objects.
  void add_object(const char *name, ObjectKind kind)
  {
    Object &obj = objects[p.objects++];
    std::snprintf(obj.name, sizeof obj.name, "%s", name);
    obj.kind = kind;
  }

  // Index of object `name`.
  std::uint16_t index(const char *name) const { return find_object(p, name); }
};

// Message with the vector line.
std::string where(const test_support::Vector &v)
{
  return "req_vectors.txt line " + std::to_string(v.line);
}

} // namespace

void setUp() {}
void tearDown() {}

// Every "answer" vector: accepted and answered with exactly the text the Lua engine gives (test_req_vectors).
void test_vectors_answer()
{
  Fixture f;
  int checked = 0;
  for (const test_support::Vector &v : f.set.vectors)
  {
    if (v.kind != test_support::VecKind::Answer || f.set.names_var(v.body))
    {
      continue; // the user variables run against the executor (test_static_engine)
    }
    const ReqAnswer a = f.run(v.body, v.report_max != 0 ? v.report_max : SIZE_MAX);
    TEST_ASSERT_TRUE_MESSAGE(a.answered(), where(v).c_str());
    TEST_ASSERT_EQUAL_STRING_MESSAGE(v.expect.c_str(), f.out, where(v).c_str());
    TEST_ASSERT_EQUAL_UINT16_MESSAGE(v.expect.size(), a.len, where(v).c_str());
    ++checked;
  }
  TEST_ASSERT_TRUE(checked >= 60);
}

// Every "none" vector: refused with the listed anomaly kind or accepted without an answer for the listed reason.
void test_vectors_none()
{
  Fixture f;
  int checked = 0;
  for (const test_support::Vector &v : f.set.vectors)
  {
    if (v.kind != test_support::VecKind::None || f.set.names_var(v.body))
    {
      continue; // the user variables run against the executor (test_static_engine)
    }
    ReqCall call;
    const ReqParse r = f.parse(v.body, call);
    if (!r.ok)
    {
      TEST_ASSERT_EQUAL_STRING_MESSAGE(v.anomaly.c_str(), anomaly_name(r.kind), where(v).c_str());
    }
    else
    {
      const ReqAnswer a = answer_req(f.p, call, f.host(), v.report_max != 0 ? v.report_max : SIZE_MAX, f.out);
      TEST_ASSERT_EQUAL_STRING_MESSAGE(v.anomaly.c_str(), no_answer_name(a.why), where(v).c_str());
      TEST_ASSERT_EQUAL_STRING("", f.out);
    }
    ++checked;
  }
  TEST_ASSERT_TRUE(checked >= 5);
}

// Every "reject" vector: refused with the listed anomaly kind (A-104).
void test_vectors_reject()
{
  Fixture f;
  int checked = 0;
  for (const test_support::Vector &v : f.set.vectors)
  {
    if (v.kind != test_support::VecKind::Reject || f.set.names_var(v.body))
    {
      continue; // the user variables run against the executor (test_static_engine)
    }
    ReqCall call;
    const ReqParse r = f.parse(v.body, call);
    TEST_ASSERT_FALSE_MESSAGE(r.ok, where(v).c_str());
    TEST_ASSERT_EQUAL_STRING_MESSAGE(v.anomaly.c_str(), anomaly_name(r.kind), where(v).c_str());
    ++checked;
  }
  TEST_ASSERT_TRUE(checked >= 10);
}

// F-32 body cap: 2047 bytes are run, 2048 refused (LineTooLong) before any token is read.
void test_body_length_cap()
{
  Fixture f;
  std::string body = "checkAlive()";
  body.resize(kReqBodyMax, ' ');
  TEST_ASSERT_TRUE(f.run(body).answered());
  TEST_ASSERT_EQUAL_STRING("0d1cef01", f.out);
  body.push_back(' ');
  TEST_ASSERT_EQUAL_INT(ei(AnomalyKind::LineTooLong), ei(f.refused(body)));
}

// F-32 answer cap: a text of 2047 bytes is answered whole (len 2047), 2048 as an empty value; a fetchValues text
// over the cap is empty as well.
void test_answer_length_cap()
{
  Fixture f;
  ReqAnswer a = f.run("LONG:get(0)");
  TEST_ASSERT_TRUE(a.answered());
  TEST_ASSERT_EQUAL_UINT16(2047, a.len);
  TEST_ASSERT_EQUAL_size_t(2047, std::strlen(f.out));
  a = f.run("LONG:get(1)");
  TEST_ASSERT_TRUE(a.answered());
  TEST_ASSERT_EQUAL_UINT16(0, a.len);
  TEST_ASSERT_EQUAL_STRING("", f.out);
}

// clientRegister: the client with the same key is dropped first, then the report is built (gets in list order), then
// the client is kept with its entries; port and id cast like the Lua engine ((uint16) 70000 = 4464).
void test_client_register_host_order()
{
  Fixture f;
  const ReqAnswer a = f.run("SYSTEM:clientRegister(\"10.77.11.196\",70000,31640,{{DIN1,1},{DOU4914,0}})");
  TEST_ASSERT_TRUE(a.answered());
  TEST_ASSERT_EQUAL_STRING("clientReport:31640:{1,1}", f.out);
  TEST_ASSERT_EQUAL_size_t(4, f.log.size());
  TEST_ASSERT_EQUAL_STRING("drop", f.log[0].what.c_str());
  TEST_ASSERT_EQUAL_STRING("10.77.11.196", f.log[0].ip.c_str());
  TEST_ASSERT_EQUAL_UINT16(4464, f.log[0].port);
  TEST_ASSERT_EQUAL_UINT32(31640, f.log[0].id);
  TEST_ASSERT_EQUAL_STRING("get", f.log[1].what.c_str());
  TEST_ASSERT_EQUAL_UINT16(f.index("DIN1"), f.log[1].object);
  TEST_ASSERT_EQUAL_STRING("get", f.log[2].what.c_str());
  TEST_ASSERT_EQUAL_UINT16(f.index("DOU4914"), f.log[2].object);
  TEST_ASSERT_EQUAL_STRING("keep", f.log[3].what.c_str());
  TEST_ASSERT_EQUAL_size_t(2, f.log[3].entries.size());
  TEST_ASSERT_EQUAL_UINT16(f.index("DIN1"), f.log[3].entries[0].object);
  TEST_ASSERT_EQUAL_UINT8(1, f.log[3].entries[0].feature);
  TEST_ASSERT_EQUAL_UINT16(f.index("DOU4914"), f.log[3].entries[1].object);
  TEST_ASSERT_EQUAL_UINT8(0, f.log[3].entries[1].feature);
}

// clientRegister without a table: the client is dropped all the same, error:8, nothing kept (F-34).
void test_client_register_without_table_drops()
{
  Fixture f;
  TEST_ASSERT_TRUE(f.run("SYSTEM:clientRegister(\"10.0.0.1\",4344,3,nil)").answered());
  TEST_ASSERT_EQUAL_STRING("error:8", f.out);
  TEST_ASSERT_EQUAL_size_t(1, f.log.size());
  TEST_ASSERT_EQUAL_STRING("drop", f.log[0].what.c_str());
}

// No answer when the client cannot be kept (ClientMemory) or the report exceeds its bound (ReportTooLong, nothing
// kept); the bound counts the NUL: a 20-byte report needs report_max 21.
void test_client_register_no_answer()
{
  Fixture f;
  f.fail_keep = true;
  ReqAnswer a = f.run("SYSTEM:clientRegister(\"10.0.0.1\",4344,7,{{DIN1,0},{DIN1,1}})");
  TEST_ASSERT_EQUAL_INT(ei(NoAnswer::ClientMemory), ei(a.why));
  TEST_ASSERT_EQUAL_STRING("", f.out);
  f.fail_keep = false;
  f.log.clear();
  a = f.run("SYSTEM:clientRegister(\"10.0.0.1\",4344,7,{{DIN1,0},{DIN1,1}})", 20);
  TEST_ASSERT_EQUAL_INT(ei(NoAnswer::ReportTooLong), ei(a.why));
  for (const HostCall &c : f.log)
  {
    TEST_ASSERT_TRUE(c.what != "keep"); // a report over its bound keeps no client
  }
  a = f.run("SYSTEM:clientRegister(\"10.0.0.1\",4344,7,{{DIN1,0},{DIN1,1}})", 21);
  TEST_ASSERT_TRUE(a.answered());
  TEST_ASSERT_EQUAL_UINT16(20, a.len);
}

// The report renders an integral float above the int64 range as the saturated %lld (1e61, Z-588).
void test_client_report_long_float()
{
  Fixture f;
  TEST_ASSERT_TRUE(f.run("SYSTEM:clientRegister(\"a\",1,3,{{DOU4914,6}})").answered());
  TEST_ASSERT_EQUAL_STRING("clientReport:3:{9223372036854775807}", f.out);
}

// clientDestroy drops the client and answers the id as written.
void test_client_destroy()
{
  Fixture f;
  TEST_ASSERT_TRUE(f.run("SYSTEM:clientDestroy(\"10.77.11.196\",4344,31640)").answered());
  TEST_ASSERT_EQUAL_STRING("31640", f.out);
  TEST_ASSERT_EQUAL_size_t(1, f.log.size());
  TEST_ASSERT_EQUAL_STRING("drop", f.log[0].what.c_str());
  TEST_ASSERT_EQUAL_UINT32(31640, f.log[0].id);
}

// A failing host call is a Lua error: no answer (CallError); a failing nested get stops before the set.
void test_host_error_gives_no_answer()
{
  Fixture f;
  f.fail_get = true;
  TEST_ASSERT_EQUAL_INT(ei(NoAnswer::CallError), ei(f.run("DOU4914:get(0)").why));
  f.log.clear();
  TEST_ASSERT_EQUAL_INT(ei(NoAnswer::CallError), ei(f.run("DOU4914:set(0, DIN1:get(1))").why));
  TEST_ASSERT_EQUAL_size_t(1, f.log.size());
  TEST_ASSERT_EQUAL_INT(ei(NoAnswer::CallError), ei(f.run("SYSTEM:fetchValues({{DIN1,1}})").why));
  TEST_ASSERT_EQUAL_STRING("", f.out);
}

// The nested gets of an execute run left to right before the execute, which gets every argument.
void test_nested_get_order()
{
  Fixture f;
  TEST_ASSERT_TRUE(f.run("DOU4914:execute(2, DIN1:get(0), 5, DIN1:get(1))").answered());
  TEST_ASSERT_EQUAL_STRING("ok", f.out);
  TEST_ASSERT_EQUAL_size_t(3, f.log.size());
  TEST_ASSERT_EQUAL_UINT8(0, f.log[0].index);
  TEST_ASSERT_EQUAL_UINT8(1, f.log[1].index);
  TEST_ASSERT_EQUAL_STRING("execute", f.log[2].what.c_str());
  TEST_ASSERT_EQUAL_UINT8(3, f.log[2].argc);
}

// Without a checkAlive id from main.lua there is no answer (undefined global, F-31).
void test_check_alive_missing()
{
  Fixture f;
  f.p.check_alive[0] = '\0';
  TEST_ASSERT_EQUAL_INT(ei(NoAnswer::NoCheckAlive), ei(f.run("checkAlive()").why));
}

// getVar("x") answers nil with the OM helper in om.lua (Z-700); without it getVar is an undefined global: refused as a
// user call (no answer on the CLU, F-31).  An object name or a CLU global is refused as a user variable.
void test_get_var_needs_helper()
{
  Fixture f;
  TEST_ASSERT_TRUE(f.run("getVar(\"lampa\")").answered());
  TEST_ASSERT_EQUAL_STRING("nil", f.out);
  TEST_ASSERT_EQUAL_INT(ei(AnomalyKind::UserVariable), ei(f.refused("getVar(\"STO99999\")")));
  TEST_ASSERT_EQUAL_INT(ei(AnomalyKind::UserVariable), ei(f.refused("getVar(\"OnInit\")")));
  TEST_ASSERT_EQUAL_INT(ei(AnomalyKind::UserVariable), ei(f.refused("getVar(\"a\", 1)")));
  f.p.get_var = false;
  TEST_ASSERT_EQUAL_INT(ei(AnomalyKind::UserCall), ei(f.refused("getVar(\"lampa\")")));
}

// Parsed data of the call forms: object, index, arguments with their kinds.
void test_parsed_call_data()
{
  Fixture f;
  ReqCall call;
  TEST_ASSERT_TRUE(f.parse("DOU4914:execute(1, \"x\", DIN1:get(7), -2, 0.25)", call).ok);
  TEST_ASSERT_EQUAL_INT(ei(ReqForm::Execute), ei(call.form));
  TEST_ASSERT_EQUAL_UINT16(f.index("DOU4914"), call.object);
  TEST_ASSERT_EQUAL_UINT8(1, call.index);
  TEST_ASSERT_EQUAL_UINT8(4, call.argc);
  TEST_ASSERT_EQUAL_INT(ei(ArgKind::String), ei(call.args[0].kind));
  TEST_ASSERT_TRUE(call.args[0].text == "x");
  TEST_ASSERT_EQUAL_INT(ei(ArgKind::Get), ei(call.args[1].kind));
  TEST_ASSERT_EQUAL_UINT16(f.index("DIN1"), call.args[1].object);
  TEST_ASSERT_EQUAL_UINT8(7, call.args[1].feature);
  TEST_ASSERT_EQUAL_INT64(-2, call.args[2].integer);
  TEST_ASSERT_TRUE(call.args[3].kind == ArgKind::Float && call.args[3].number == 0.25);
  TEST_ASSERT_TRUE(f.parse("SYSTEM:fetchValues({{DIN1,1},{DOU4914,3}})", call).ok);
  TEST_ASSERT_EQUAL_INT(ei(ReqForm::FetchValues), ei(call.form));
  TEST_ASSERT_TRUE(call.has_list);
  TEST_ASSERT_EQUAL_UINT16(2, call.list.count);
  TEST_ASSERT_TRUE(f.parse("SYSTEM:clientDestroy(\"1.2.3.4\",4344,-1)", call).ok);
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, call.id);
  TEST_ASSERT_EQUAL_INT64(-1, call.id_value);
  TEST_ASSERT_TRUE(call.ip == "1.2.3.4");
}

// Four arguments after the index are kept, a fifth is refused; one trailing ';' is allowed, two are not, and a call
// cut short is a syntax error (Unsupported), not a user call.
void test_argument_limit_and_separators()
{
  Fixture f;
  ReqCall call;
  TEST_ASSERT_TRUE(
      f.parse("DOU4914:execute(2, DIN1:get(0), DIN1:get(1), DIN1:get(0), DIN1:get(1));", call).ok);
  TEST_ASSERT_EQUAL_UINT8(4, call.argc);
  TEST_ASSERT_EQUAL_INT(ei(AnomalyKind::Unsupported),
                        ei(f.refused("DOU4914:execute(2, DIN1:get(0), DIN1:get(1), DIN1:get(0), DIN1:get(1), 1)")));
  TEST_ASSERT_EQUAL_INT(ei(AnomalyKind::Unsupported), ei(f.refused("checkAlive();;")));
  TEST_ASSERT_EQUAL_INT(ei(AnomalyKind::Unsupported), ei(f.refused("foo(1")));
  TEST_ASSERT_EQUAL_INT(ei(AnomalyKind::UserCall), ei(f.refused("foo(1)")));
}

// An OM property view list longer than one token array (31 entries of the CLU object, docs/grenton-pomiary.md run
// 4): every entry is read and reported.
void test_long_client_list()
{
  Fixture f;
  std::string body = "SYSTEM:clientRegister(\"10.77.11.196\",4344,61623,{";
  std::string expect = "clientReport:61623:{";
  for (int i = 0; i < 31; ++i)
  {
    body += std::string(i == 0 ? "" : ",") + "{CLU220000001," + std::to_string(i == 0 ? 0 : 17) + "}";
    expect += std::string(i == 0 ? "" : ",") + (i == 0 ? "12345" : "\"5.15.24-2635\"");
  }
  body += "})";
  expect += "}";
  TEST_ASSERT_TRUE(f.run(body).answered());
  TEST_ASSERT_EQUAL_STRING(expect.c_str(), f.out);
  TEST_ASSERT_EQUAL_size_t(31, f.log.back().entries.size());
}

// A clientRegister(0,0,...) body after the CLU rewrite of client_source (F-34) parses with the sender's address.
void test_rewritten_client_register()
{
  Fixture f;
  const std::string raw = "clientRegister(0,0,77,{{DIN1,0}})";
  grenton::proto::ReqSource src;
  src.ip = 0x0A4D0BC4u;
  src.port = 4344;
  src.cipher_len = raw.size();
  std::vector<char> a(grenton::proto::req_body_buffer(raw.size()));
  std::vector<char> b(a.size());
  const std::string_view text = grenton::proto::substitute_req_body(raw, src, a.data(), b.data(), a.size());
  TEST_ASSERT_TRUE(f.run(std::string(text)).answered());
  TEST_ASSERT_EQUAL_STRING("clientReport:77:{0}", f.out);
  TEST_ASSERT_EQUAL_STRING("10.77.11.196", f.log.back().ip.c_str());
  TEST_ASSERT_EQUAL_UINT16(4344, f.log.back().port);
}

// A short comment ends at a lone CR as in the Lua 5.3 lexer: the statement after it runs (Z-865 A5-03).
void test_comment_ends_at_cr()
{
  Fixture f;
  TEST_ASSERT_TRUE(f.run("-- ping\rDOU4914:get(0)").answered());
  TEST_ASSERT_EQUAL_STRING("1", f.out);
}

// Lua blanks (LF, VT, FF) between tokens, a comment up to LF, a raw line break inside a string refused, a long
// comment refused.
void test_blanks_comments_and_strings()
{
  Fixture f;
  TEST_ASSERT_TRUE(f.run("-- ping\nDOU4914:get(\v0\f)\n").answered());
  TEST_ASSERT_EQUAL_STRING("1", f.out);
  TEST_ASSERT_EQUAL_INT(ei(AnomalyKind::Unsupported), ei(f.refused("\"a\nb\"")));
  TEST_ASSERT_EQUAL_INT(ei(AnomalyKind::Unsupported), ei(f.refused("\"a\rb\"")));
  TEST_ASSERT_EQUAL_INT(ei(AnomalyKind::Unsupported), ei(f.refused("--[[ x ]] checkAlive()")));
  TEST_ASSERT_TRUE(f.run("-- only a comment").answered());
  TEST_ASSERT_EQUAL_STRING("nil", f.out);
}

// format_value(): every kind, and -1 with an empty text when the buffer is too small.
void test_format_value()
{
  char out[8];
  Value v;
  TEST_ASSERT_EQUAL_INT(3, format_value(v, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("nil", out);
  v.kind = ArgKind::Boolean;
  v.integer = 1;
  TEST_ASSERT_EQUAL_INT(4, format_value(v, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("true", out);
  v.kind = ArgKind::Float;
  v.number = 2.005;
  TEST_ASSERT_EQUAL_INT(4, format_value(v, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("2.00", out);
  v.kind = ArgKind::String;
  v.text = "1234567";
  TEST_ASSERT_EQUAL_INT(7, format_value(v, out, sizeof out));
  v.text = "12345678";
  TEST_ASSERT_EQUAL_INT(-1, format_value(v, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
  v.kind = ArgKind::Integer;
  v.integer = 12345678;
  TEST_ASSERT_EQUAL_INT(-1, format_value(v, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
}

// ReqStats: a refused body counts under its kind, an accepted one as answered or under its reason.
void test_req_stats()
{
  Fixture f;
  ReqStats s;
  ReqCall call;
  count_parse(s, f.parse("foo()", call));
  count_parse(s, f.parse("TIM1:get(0)", call));
  count_parse(s, f.parse("checkAlive()", call));
  count_answer(s, f.run("checkAlive()"));
  f.p.check_alive[0] = '\0';
  count_answer(s, f.run("checkAlive()"));
  TEST_ASSERT_EQUAL_UINT32(1, s.refused[static_cast<std::size_t>(AnomalyKind::UserCall)]);
  TEST_ASSERT_EQUAL_UINT32(1, s.refused[static_cast<std::size_t>(AnomalyKind::VirtualObject)]);
  TEST_ASSERT_EQUAL_UINT32(0, s.refused[static_cast<std::size_t>(AnomalyKind::Unsupported)]);
  TEST_ASSERT_EQUAL_UINT32(1, s.answered);
  TEST_ASSERT_EQUAL_UINT32(1, s.unanswered[static_cast<std::size_t>(NoAnswer::NoCheckAlive)]);
}

// Scans `text` as user.lua in chunks of `chunk` bytes (0 = whole) and returns the result.
bool user_has_statements(const std::string &text, std::size_t chunk = 0)
{
  UserScriptScanner s;
  if (chunk == 0)
  {
    s.feed(text);
  }
  else
  {
    for (std::size_t at = 0; at < text.size(); at += chunk)
    {
      s.feed(std::string_view(text).substr(at, chunk));
    }
  }
  return s.finish();
}

// user.lua without statements: empty, blanks, `;`, short and long comments of any level, in one-byte chunks too.
void test_user_script_without_statements()
{
  for (const std::size_t chunk : {std::size_t{0}, std::size_t{1}})
  {
    TEST_ASSERT_FALSE(user_has_statements("", chunk));
    TEST_ASSERT_FALSE(user_has_statements(" \t\r\n\v\f;;\n", chunk));
    TEST_ASSERT_FALSE(user_has_statements("-- user scripts\r\n--\n-- x = 1\n", chunk));
    TEST_ASSERT_FALSE(user_has_statements("--[[ function a()\nend ]]\n", chunk));
    TEST_ASSERT_FALSE(user_has_statements("--[==[ ]] ]=] ]==]\n--[=x short\n", chunk));
    TEST_ASSERT_FALSE(user_has_statements("--[[]]--[[\n]]", chunk));
  }
}

// user.lua with statements: a function, an assignment after a comment, a lone '-', code after a closed long
// comment, an unclosed long comment (a Lua error on the CLU).
void test_user_script_with_statements()
{
  for (const std::size_t chunk : {std::size_t{0}, std::size_t{1}})
  {
    TEST_ASSERT_TRUE(user_has_statements("function a()\nend\n", chunk));
    TEST_ASSERT_TRUE(user_has_statements("-- x\nx = 1", chunk));
    TEST_ASSERT_TRUE(user_has_statements("-", chunk));
    TEST_ASSERT_TRUE(user_has_statements("-1", chunk));
    TEST_ASSERT_TRUE(user_has_statements("--[[ a ]] b", chunk));
    TEST_ASSERT_TRUE(user_has_statements("--[==[ ]] ]=]", chunk));
  }
}

// note_user_script(): one UserScript anomaly at the `require "user"` line of main.lua when user.lua has statements,
// none without statements or without the require, and a second call adds nothing.
void test_note_user_script()
{
  std::vector<Anomaly> list(4);
  Program p;
  Tables t;
  t.anomalies = list.data();
  t.anomaly_cap = 4;
  reset(p, t);
  std::vector<char> line(128);
  MainParser parser(p, line.data(), 128);
  parser.feed("\ncollectgarbage(\"collect\")\nrequire \"user\"\nrequire \"om\"\n");
  parser.finish();
  const std::uint16_t before = p.anomalies;
  note_user_script(p, true);
  note_user_script(p, true);
  TEST_ASSERT_EQUAL_UINT16(before + 1, p.anomalies);
  TEST_ASSERT_EQUAL_UINT16(1, count_of(p, AnomalyKind::UserScript));
  TEST_ASSERT_EQUAL_UINT16(3, list[before].line);
  TEST_ASSERT_EQUAL_INT(ei(File::Main), ei(list[before].file));

  reset(p, p.t);
  p.user_line = 3;
  note_user_script(p, false);
  TEST_ASSERT_EQUAL_UINT16(0, count_of(p, AnomalyKind::UserScript));
  reset(p, p.t);
  note_user_script(p, true); // main.lua without `require "user"`: no CLU runs user.lua either
  TEST_ASSERT_EQUAL_UINT16(0, count_of(p, AnomalyKind::UserScript));
}

// The discovery body with the allow-list `list`, the PAN switch `on` and the limit `limit` (generator text otherwise).
std::string names_body(const std::string &list, const char *on, const char *limit)
{
  using test_support::replaced;
  const std::string verbatim = test_support::clubridge_names_body();
  const std::size_t from = verbatim.find("ipairs(") + 7;
  const std::size_t to = verbatim.find(") do pan_allowed");
  std::string body = verbatim.substr(0, from) + list + verbatim.substr(to);
  body = replaced(body, "if true then", std::string("if ") + on + " then");
  return replaced(body, "> 500 do", std::string("> ") + limit + " do");
}

// A fixture with the Names objects: PAN0131, PAN9999, ROL_2 elements and the virtual THE1 next to the vector ones.
struct NamesFixture : Fixture
{
  NamesFixture()
  {
    add_object("PAN0131", ObjectKind::Element);
    add_object("PAN9999", ObjectKind::Element);
    add_object("ROL_2", ObjectKind::Element);
    add_object("THE1", ObjectKind::Virtual);
  }
};

// Names: every declared object of a wanted prefix in byte order (virtual ones too), the PAN allow-list when on, the
// limit; the verbatim generator body and the same body with CRLF line ends and extra blanks and comments.
void test_names_template()
{
  NamesFixture f;
  const std::string verbatim = test_support::clubridge_names_body();
  TEST_ASSERT_TRUE(f.run(verbatim).answered());
  TEST_ASSERT_EQUAL_STRING("names:DIN1,DOU4914,PAN0131,ROL_2,THE1", f.out);
  std::string crlf = test_support::replaced(verbatim, "\n", "  -- c\r\n\r\n\t");
  TEST_ASSERT_TRUE(f.run(crlf + " ;").answered());
  TEST_ASSERT_EQUAL_STRING("names:DIN1,DOU4914,PAN0131,ROL_2,THE1", f.out);
  const std::string list = "{\"PAN0131\";\"PAN1038\",}";
  TEST_ASSERT_TRUE(f.run(names_body(list, "false", "500")).answered());
  TEST_ASSERT_EQUAL_STRING("names:DIN1,DOU4914,PAN0131,PAN9999,ROL_2,THE1", f.out);
  TEST_ASSERT_TRUE(f.run(names_body(list, "true", "2")).answered());
  TEST_ASSERT_EQUAL_STRING("names:DIN1,DOU4914", f.out);
  TEST_ASSERT_TRUE(f.run(names_body(list, "true", "0")).answered());
  TEST_ASSERT_EQUAL_STRING("names:", f.out);
  TEST_ASSERT_TRUE(f.run(names_body("{}", "true", "500")).answered());
  TEST_ASSERT_EQUAL_STRING("names:DIN1,DOU4914,ROL_2,THE1", f.out);
  // Other prefix literals (CLU, the empty prefix of mm_1) and allow-list prefix CLU: the CLU objects need the
  // allow-list (none is in it), PAN is no longer filtered; lower case sorts after upper case (strcmp).
  std::string other =
      test_support::replaced(verbatim, "prefix == \"DIM\" or", "prefix == \"CLU\" or prefix == \"\" or");
  other = test_support::replaced(other, "wanted and prefix == \"PAN\"", "wanted and prefix == \"CLU\"");
  TEST_ASSERT_TRUE(f.run(other).answered());
  TEST_ASSERT_EQUAL_STRING("names:DIN1,DOU4914,PAN0131,PAN9999,ROL_2,THE1,mm_1", f.out);
}

// Names text of 2048 bytes or more is an empty value (F-32).
void test_names_answer_cap()
{
  Fixture f;
  std::vector<Object> many(120);
  Program p;
  Tables t;
  t.objects = many.data();
  t.object_cap = static_cast<std::uint16_t>(many.size());
  reset(p, t);
  for (int i = 0; i < 120; ++i)
  {
    std::snprintf(many[p.objects++].name, sizeof many[0].name, "DIN%019d", i); // 22 bytes, ",": 23 per name
  }
  ReqCall call;
  const std::string body = names_body("{}", "true", "88");
  f.body.assign(body.begin(), body.end());
  TEST_ASSERT_TRUE(parse_req(p, f.body.data(), f.body.size(), call).ok);
  ReqAnswer a = answer_req(p, call, f.host(), SIZE_MAX, f.out);
  TEST_ASSERT_TRUE(a.answered());
  TEST_ASSERT_EQUAL_UINT16(6 + 88 * 23 - 1, a.len); // 2029 bytes
  const std::string more = names_body("{}", "true", "89");
  f.body.assign(more.begin(), more.end());
  TEST_ASSERT_TRUE(parse_req(p, f.body.data(), f.body.size(), call).ok);
  a = answer_req(p, call, f.host(), SIZE_MAX, f.out);
  TEST_ASSERT_TRUE(a.answered());
  TEST_ASSERT_EQUAL_UINT16(0, a.len);
  TEST_ASSERT_EQUAL_STRING("", f.out);
}

// Health: the verbatim generator body (alive and 40 entries of names the vector program has not) answers the id and
// 40 times "?"; with CRLF and extra blanks the same; a failing get is "!" (pcall) and the body goes on.
void test_health_template()
{
  Fixture f;
  const std::string verbatim = test_support::clubridge_health_body();
  std::string expect = "health:0d1cef01";
  for (int i = 0; i < 40; ++i)
  {
    expect += "|?";
  }
  TEST_ASSERT_TRUE(f.run(verbatim).answered());
  TEST_ASSERT_EQUAL_STRING(expect.c_str(), f.out);
  TEST_ASSERT_TRUE(f.run(test_support::replaced(verbatim, "\n", " \r\n -- x\r\n")).answered());
  TEST_ASSERT_EQUAL_STRING(expect.c_str(), f.out);
  f.fail_get = true;
  const std::string q = test_support::replaced(verbatim, "{\"CLU1215045468\",2},", "{\"DIN1\",0},{\"DOU4914\",1},");
  TEST_ASSERT_TRUE(f.run(q).answered());
  TEST_ASSERT_EQUAL_STRING(("health:0d1cef01|!|!" + expect.substr(17)).c_str(), f.out);
  // Without a checkAlive of main.lua the alive text is "-".
  f.p.check_alive[0] = '\0';
  TEST_ASSERT_TRUE(f.run(verbatim).answered());
  TEST_ASSERT_EQUAL_STRING(("health:-" + expect.substr(15)).c_str(), f.out);
}

// Health text of 2048 bytes or more is an empty value; the fields stop at the cap.
void test_health_answer_cap()
{
  Fixture f;
  std::string body = test_support::clubridge_health_body();
  body = test_support::replaced(body, "{\"CLU1215045468\",2},", "{\"LONG\",0},{\"LONG\",0},");
  TEST_ASSERT_TRUE(f.run(body).answered());
  TEST_ASSERT_EQUAL_UINT16(0, f.run(body).len);
  TEST_ASSERT_EQUAL_STRING("", f.out);
}

// format_tostring(): Lua 5.3 tostring of every kind, ".0" on an integral float, -1 when it does not fit.
void test_format_tostring()
{
  char out[32];
  const auto text = [&out](const Value &v)
  {
    format_tostring(v, out, sizeof out);
    return std::string(out);
  };
  TEST_ASSERT_EQUAL_STRING("-7", text(Value{ArgKind::Integer, 0, kNone, -7, 0.0, {}}).c_str());
  TEST_ASSERT_EQUAL_STRING("24.0", text(Value{ArgKind::Float, 0, kNone, 0, 24.0, {}}).c_str());
  TEST_ASSERT_EQUAL_STRING("-0.0", text(Value{ArgKind::Float, 0, kNone, 0, -0.0, {}}).c_str());
  TEST_ASSERT_EQUAL_STRING("0.1", text(Value{ArgKind::Float, 0, kNone, 0, 0.1, {}}).c_str());
  const double inf = std::numeric_limits<double>::infinity();
  TEST_ASSERT_EQUAL_STRING("inf", text(Value{ArgKind::Float, 0, kNone, 0, inf, {}}).c_str());
  TEST_ASSERT_EQUAL_STRING("false", text(Value{ArgKind::Boolean, 0, kNone, 0, 0.0, {}}).c_str());
  TEST_ASSERT_EQUAL_STRING("x|y", text(Value{ArgKind::String, 0, kNone, 0, 0.0, "x|y"}).c_str());
  TEST_ASSERT_EQUAL_STRING("nil", text(Value{}).c_str());
  TEST_ASSERT_EQUAL_INT(-1, format_tostring(Value{ArgKind::Float, 0, kNone, 0, 24.0, {}}, out, 3));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_EQUAL_INT(-1, format_tostring(Value{ArgKind::Float, 0, kNone, 0, 24.0, {}}, out, 4));
  TEST_ASSERT_EQUAL_INT(-1, format_tostring(Value{}, out, 0));
}

// Template refusals (A-104): every change of the fixed text, a bad parameter or another shape is Unsupported; the
// old forms that open with '(' keep their answers.
void test_template_refusals()
{
  using test_support::replaced;
  NamesFixture f;
  const std::string names = test_support::clubridge_names_body();
  const std::string health = test_support::clubridge_health_body();
  const std::string bad[] = {
      replaced(names, "\"^[A-Z]+\"", "\"^[a-z]+\""),
      replaced(names, "local objects = {}", "local objs = {}"),
      replaced(names, "table.sort(objects)", ""),
      replaced(names, "if true then", "if 1 then"),
      replaced(names, "> 500 do", "> -1 do"),
      replaced(names, "> 500 do", "> 5.5 do"),
      replaced(names, "> 500 do", "> x do"),
      replaced(names, "prefix == \"PAN\" then", "prefix == \"\\80AN\" then"),
      replaced(names, "\"PAN0131\",", "\"PAN\\0490131\","),
      replaced(names, "\"PAN0131\",", "\"PAN0131\" \"x\","),
      replaced(names, "\"PAN0131\",", "PAN0131,"),
      replaced(names, "{\"PAN0131\",", "{,\"PAN0131\","),
      replaced(names, "or prefix == \"PAN\"", "or prefix == PAN"),
      replaced(names, "or prefix == \"PAN\"", "or prefix"),
      replaced(names, "or prefix == \"PAN\"", "and prefix == \"PAN\""),
      replaced(names, "local wanted = prefix", "local wanted = \"x\""),
      replaced(names, "prefix == \"PAN\" then", "prefix == PAN then"),
      replaced(names, "if true then", "if nil then"),
      replaced(names, "if true then", ""),
      replaced(names, "end)()", "end)() x"),
      replaced(names, "end)()", "end)();;"),
      replaced(names, "end)()", "end)"),
      replaced(names, "ipairs({", "ipairs(x{"),
      replaced(names, "ipairs({", "ipairs(nil, {"),
      replaced(names, "}) do pan_allowed", "} do pan_allowed"),
      replaced(names, "\"PAN6950\"}", "\"PAN6950\""),
      replaced(health, "{\"CLU1215045468\",2}", "{\"CLU1215045468\",256}"),
      replaced(health, "{\"CLU1215045468\",2}", "{\"CLU1215045468\"}"),
      replaced(health, "{\"CLU1215045468\",2}", "{\"CLU1215045468\",2 3}"),
      replaced(health, "{\"CLU1215045468\",2}", "{\"CLU1215045468\",2,,}"),
      replaced(health, "{\"CLU1215045468\",2}", "{CLU1215045468,2}"),
      replaced(health, "{\"CLU1215045468\",2}", "{\"CLU\\0491215045468\",2}"),
      replaced(health, "{\"CLU1215045468\",2}", "\"CLU1215045468\""),
      replaced(health, "local q = {", "local q = x{"),
      replaced(health, "local q = {", "local q {"),
      replaced(health, "\"checkAlive\"", "\"checkalive\""),
      replaced(health, "local alive = \"-\"", "local alive = \"+\""),
      replaced(health, "local out = {}", "local o = {}"),
      replaced(health, "o ~= nil", "o == nil"),
      replaced(health, "(string.gsub(alive, \"|\", \"/\")) .. \"|\"", "(string.gsub(alive, \"|\", \"-\")) .. \"|\""),
      replaced(health, ".. \"|\" .. table.concat", ".. \",\" .. table.concat"),
      replaced(health, ".. \"|\" .. table.concat(out, \"|\")", "x"),
      replaced(health, ".. \"|\" .. table.concat(out, \"|\")", ".."),
      replaced(health, "return \"health:\" .. (", "return \"health:\" .. x"),
      replaced(health, "return \"health:\" .. (", "return \"health:\" .. table.x"),
      replaced(health, "return \"health:\" ..", "return \"health:\""),
      replaced(health, "end)()", "end)(1)"),
      "(function() local x = 1 end)()",
      "(function() local",
      "(function(",
      "(function() return 1 + 2 + 3 + 4 + 5 + 6 + 7 + 8 + 9 + 10 + 11 + 12 + 13 + 14 + 15 + 16 + 17 + 18 end)()",
  };
  for (const std::string &body : bad)
  {
    TEST_ASSERT_EQUAL_INT_MESSAGE(ei(AnomalyKind::Unsupported), ei(f.refused(body)), body.c_str());
  }
  TEST_ASSERT_TRUE(f.run("(1+2)").answered());
  TEST_ASSERT_EQUAL_STRING("3", f.out);
  TEST_ASSERT_TRUE(f.run("(DIN1:get(1))").answered());
  TEST_ASSERT_EQUAL_STRING("1", f.out);
  TEST_ASSERT_EQUAL_INT(ei(AnomalyKind::Unsupported), ei(f.refused("(")));
  TEST_ASSERT_EQUAL_INT(ei(AnomalyKind::Unsupported), ei(f.refused("(\"a")));
  // The parsed health data: the alive block, the 40 entries, the return line.
  ReqCall call;
  TEST_ASSERT_TRUE(f.parse(health, call).ok);
  TEST_ASSERT_EQUAL_INT(ei(ReqForm::Health), ei(call.form));
  TEST_ASSERT_TRUE(call.alive);
  TEST_ASSERT_EQUAL_UINT16(40, call.query.count);
  TEST_ASSERT_EQUAL_INT(ei(HealthReturn::AliveFields), ei(call.health_return));
  TEST_ASSERT_TRUE(f.parse(names, call).ok);
  TEST_ASSERT_EQUAL_INT(ei(ReqForm::Names), ei(call.form));
  TEST_ASSERT_EQUAL_UINT16(10, call.allow.count);
  TEST_ASSERT_EQUAL_UINT16(12, call.prefixes.count);
  TEST_ASSERT_EQUAL_INT64(500, call.limit);
  // The readers end on an empty span.
  std::uint16_t cursor = 0;
  std::string_view s;
  std::uint8_t feature = 0;
  TEST_ASSERT_FALSE(template_string(ReqList{}, cursor, s));
  TEST_ASSERT_FALSE(template_query(ReqList{}, cursor, s, feature));
}

// Runs every test.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_vectors_answer);
  RUN_TEST(test_vectors_none);
  RUN_TEST(test_vectors_reject);
  RUN_TEST(test_body_length_cap);
  RUN_TEST(test_answer_length_cap);
  RUN_TEST(test_client_register_host_order);
  RUN_TEST(test_client_register_without_table_drops);
  RUN_TEST(test_client_register_no_answer);
  RUN_TEST(test_client_report_long_float);
  RUN_TEST(test_client_destroy);
  RUN_TEST(test_host_error_gives_no_answer);
  RUN_TEST(test_nested_get_order);
  RUN_TEST(test_check_alive_missing);
  RUN_TEST(test_get_var_needs_helper);
  RUN_TEST(test_parsed_call_data);
  RUN_TEST(test_argument_limit_and_separators);
  RUN_TEST(test_long_client_list);
  RUN_TEST(test_rewritten_client_register);
  RUN_TEST(test_blanks_comments_and_strings);
  RUN_TEST(test_comment_ends_at_cr);
  RUN_TEST(test_format_value);
  RUN_TEST(test_req_stats);
  RUN_TEST(test_user_script_without_statements);
  RUN_TEST(test_user_script_with_statements);
  RUN_TEST(test_note_user_script);
  RUN_TEST(test_names_template);
  RUN_TEST(test_names_answer_cap);
  RUN_TEST(test_health_template);
  RUN_TEST(test_health_answer_cap);
  RUN_TEST(test_format_tostring);
  RUN_TEST(test_template_refusals);
  return UNITY_END();
}

// Purpose: native tests of the Lua engine side of the CLU object / RemoteClu core: the shared vectors of
// test/native/support/clu_core_vectors.h run through a Vm with the production main.lua (CLU:set/get, OnInit, and
// CLUx:execute(0, body) through the remote-send callback, framed with the req: core the firmware uses), so the Lua
// path gives the same bytes as the Lua-free core in test_clu_core.  Single-threaded.
// Run: bash .claude/skills/openclu-coding/test.sh test_clu_core_lua

#include "clu_env.h"
#include "grenton_crypto.h"
#include "readable_value.h"
#include "remote_call.h"
#include "req_eval.h"

#include "../../support/clu_core_vectors.h"
#include "../../support/main_lua.h"
#include "../../support/registry.h"

#include <unity.h>

#include <cstdint>
#include <cstring>
#include <string>

namespace rc = grenton::runtime::remote_call;

namespace
{

// Plain text limit of the firmware's remote send (vm_host.cpp: kDatagram 2047).
constexpr std::size_t kPlainMax = grenton::proto::max_sealable_plain(2047);
static_assert(kPlainMax == 2031, "test_clu_core uses the same limit");

// One call seen by the remote-send callback.
struct SentCall
{
  std::uint32_t ip = 0;
  std::uint32_t session = 0;
  std::string body;
  int count = 0;
};

SentCall g_sent;

// Remote-send callback of the Vm (the firmware's is send_remote_req): records the call and reports it sent.
bool record_remote(std::uint32_t ip, std::uint32_t session, const char *body, void *)
{
  g_sent.ip = ip;
  g_sent.session = session;
  g_sent.body = body != nullptr ? body : "";
  g_sent.count += 1;
  return true;
}

// Evaluates `expr` in `vm` as req: session `session` and returns the answer text.
std::string eval(grenton::runtime::Vm &vm, const std::string &expr, std::uint32_t session = 0)
{
  char out[256] = {};
  vm.eval(expr, out, sizeof out, nullptr, 0, session);
  return out;
}

// Readable text of a number (F-32), as the core suite formats its values.
std::string readable(double number)
{
  char out[64] = {};
  const int len = grenton::runtime::format_readable_value(grenton::runtime::readable_number(number), out, sizeof out);
  TEST_ASSERT_TRUE(len >= 0);
  return out;
}

// Loads `om` as om.lua into `vm` (opened fresh); the test fails on a load error.
void load(grenton::runtime::Vm &vm, const char *om)
{
  TEST_ASSERT_TRUE(test_support::register_all_classes());
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
}

} // namespace

// Unity hook before every test.
void setUp()
{
  g_sent = SentCall{};
}

// Unity hook after every test.
void tearDown() {}

// The shared remote vectors through CLU2:execute(0, body): the callback gets the peer, the session in order and the
// body unchanged; framed by the req: core they give the vector text byte for byte; the session life is the same.
void test_lua_remote_vectors()
{
  grenton::runtime::Vm vm;
  vm.set_remote(&record_remote, nullptr);
  load(vm, "CLU2 = OBJECT:new(1, 167772161, \"CLU2\")\n");
  std::uint32_t req_session = 100;
  for (const test_support::RemoteVector &v : test_support::kRemoteVectors)
  {
    const int before = g_sent.count;
    eval(vm, std::string("CLU2:execute(0, [[") + v.body + "]])", req_session++);
    TEST_ASSERT_EQUAL_INT(before + 1, g_sent.count);
    TEST_ASSERT_EQUAL_UINT32(test_support::kRemotePeerIp, g_sent.ip);
    TEST_ASSERT_EQUAL_UINT32(v.session, g_sent.session);
    TEST_ASSERT_EQUAL_STRING(v.body, g_sent.body.c_str());
    char out[2047] = {};
    const rc::Framed framed =
        rc::frame_req(test_support::kRemoteOwnIp, g_sent.session, g_sent.body.c_str(), out, sizeof out, kPlainMax);
    TEST_ASSERT_TRUE(framed.fits);
    TEST_ASSERT_EQUAL_MEMORY(v.text, out, std::strlen(v.text) + 1);
    TEST_ASSERT_EQUAL_UINT32(v.life_ms, grenton::runtime::clu_env::remote_session_ms(g_sent.body.c_str()));
  }
}

// A RemoteClu method other than 0 sends nothing and answers nil.
void test_lua_remote_other_method_sends_nothing()
{
  grenton::runtime::Vm vm;
  vm.set_remote(&record_remote, nullptr);
  load(vm, "CLU2 = OBJECT:new(1, 167772161, \"CLU2\")\n");
  TEST_ASSERT_EQUAL_STRING("nil", eval(vm, "CLU2:execute(1, 'x')").c_str());
  TEST_ASSERT_EQUAL_INT(0, g_sent.count);
}

// The shared OnInit vectors through the Vm: OnInit of the CLU object runs once, 100 ms after the start stamp.
void test_lua_on_init_vectors()
{
  grenton::runtime::Vm vm;
  load(vm, "n = 0\n"
           "CLU = OBJECT:new(0, 1, \"CLU\")\n"
           "function OnInit() n = n + 1 end\n"
           "CLU:add_event(0, OnInit)\n");
  int runs = 0;
  for (const test_support::OnInitVector &v : test_support::kOnInitVectors)
  {
    vm.advance(v.now_ms);
    runs += v.runs ? 1 : 0;
    TEST_ASSERT_EQUAL_STRING_MESSAGE(std::to_string(runs).c_str(), eval(vm, "n").c_str(),
                                     std::to_string(v.now_ms).c_str());
  }
}

// The shared feature vectors through CLU:set / CLU:get: the same reply and the same text read afterwards.
void test_lua_clu_feature_vectors()
{
  grenton::runtime::Vm vm;
  load(vm, "CLU = OBJECT:new(0, 1, \"CLU\")\n");
  for (const test_support::CluFeatureVector &v : test_support::kCluFeatureVectors)
  {
    const std::string feature = std::to_string(v.feature);
    const std::string what = feature + " <- " + readable(v.arg);
    const std::string reply = eval(vm, "CLU:set(" + feature + ", " + readable(v.arg) + ")");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(v.reply_one ? "1" : "nil", reply.c_str(), what.c_str());
    TEST_ASSERT_EQUAL_STRING_MESSAGE(readable(v.read).c_str(), eval(vm, "CLU:get(" + feature + ")").c_str(),
                                     what.c_str());
  }
}

// Runs the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_lua_remote_vectors);
  RUN_TEST(test_lua_remote_other_method_sends_nothing);
  RUN_TEST(test_lua_on_init_vectors);
  RUN_TEST(test_lua_clu_feature_vectors);
  return UNITY_END();
}

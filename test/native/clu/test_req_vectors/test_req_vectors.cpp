// The shared req: vectors (test/native/support/req_vectors.txt) against the Lua engine: every "answer" vector answers
// exactly its text and every "none" vector gets no answer, with the objects of the file as plain Lua tables (get
// returns the listed value, set nothing, execute the listed result) next to the production main.lua.  The same file
// runs against the static engine in test_static_req, so both engines answer alike (LITE plan row 9, A-104).
// Run: bash .claude/skills/openclu-coding/test.sh test_req_vectors

#include "req_eval.h"
#include "../../support/main_lua.h"
#include "../../support/registry.h"
#include "../../support/req_vectors.h"

#include "req_answer.h"

#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <string>

namespace
{

// The answer buffer of both engines is the CLU's (F-32).
static_assert(grenton::static_script::kReqAnswerCap == grenton::runtime::kReqResultCap,
              "static and Lua engines must use the same req: answer buffer");

grenton::runtime::Vm vm;
test_support::VectorSet vectors;

// Lua table constructor `{[i] = <expression>, ...}` of one index map.
std::string lua_table(const std::map<int, std::string> &items)
{
  std::string out = "{";
  for (const auto &[index, value] : items)
  {
    out += "[" + std::to_string(index) + "] = " + value + ", ";
  }
  return out + "}";
}

// om.lua of the vector objects: the user variables with the OM helpers, a `fake` constructor and one global table
// per object.
std::string vector_om()
{
  std::string om = test_support::vector_vars_om(vectors) +
                   "function fake(v, r)\n"
                   "  local o = {v = v, r = r}\n"
                   "  function o:get(i) return self.v[i] end\n"
                   "  function o:set(i, x) end\n"
                   "  function o:execute(i, ...) return self.r[i] end\n"
                   "  return o\n"
                   "end\n";
  for (const test_support::VecObject &o : vectors.objects)
  {
    std::map<int, std::string> values = o.values;
    for (const auto &[index, text] : o.reps)
    {
      values[index] = "string.rep(\"" + std::string(1, text[0]) + "\", " + std::to_string(text.size()) + ")";
    }
    om += o.name + " = fake(" + lua_table(values) + ", " + lua_table(o.results) + ")\n";
  }
  return om;
}

// Evaluates `v.body` with the client report bound of the vector.
grenton::runtime::ReqReply eval_vector(const test_support::Vector &v, char *out, std::size_t cap)
{
  vm.set_client_report_max(v.report_max != 0 ? v.report_max : SIZE_MAX);
  return vm.eval(v.body, out, cap, nullptr, 0);
}

} // namespace

void setUp() {}
void tearDown() {}

// The file has its vectors and the checkAlive id of the production main.lua the Lua side runs.
void test_vector_file_loaded()
{
  TEST_ASSERT_TRUE(vectors.vectors.size() >= 80);
  TEST_ASSERT_EQUAL_STRING("0d1cef01", vectors.alive.c_str());
}

// Every "answer" vector: a Value answer with exactly the expected text.
void test_lua_engine_answers()
{
  int checked = 0;
  for (const test_support::Vector &v : vectors.vectors)
  {
    if (v.kind != test_support::VecKind::Answer)
    {
      continue;
    }
    static char out[grenton::runtime::kReqResultCap];
    const grenton::runtime::ReqReply reply = eval_vector(v, out, sizeof out);
    char msg[64];
    std::snprintf(msg, sizeof msg, "req_vectors.txt line %d", v.line);
    TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind),
                                  msg);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(v.expect.c_str(), out, msg);
    ++checked;
  }
  TEST_ASSERT_TRUE(checked >= 60);
}

// Every "none" vector: no answer (compile error, runtime error or too long, F-31).
void test_lua_engine_gives_no_answer()
{
  int checked = 0;
  for (const test_support::Vector &v : vectors.vectors)
  {
    if (v.kind != test_support::VecKind::None)
    {
      continue;
    }
    static char out[grenton::runtime::kReqResultCap];
    const grenton::runtime::ReqReply reply = eval_vector(v, out, sizeof out);
    char msg[64];
    std::snprintf(msg, sizeof msg, "req_vectors.txt line %d", v.line);
    TEST_ASSERT_NOT_EQUAL_MESSAGE(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind),
                                  msg);
    ++checked;
  }
  TEST_ASSERT_TRUE(checked >= 5);
}

// Loads the vectors and the project once, then runs every test.
int main()
{
  vectors = test_support::load_req_vectors();
  if (!test_support::register_all_classes() || !vm.open(nullptr, nullptr))
  {
    return 1;
  }
  const std::string om = vector_om();
  if (!test_support::load_scripts(vm, "", 0, om.c_str(), om.size()))
  {
    std::printf("load failed: %s\n", vm.load_error());
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_vector_file_loaded);
  RUN_TEST(test_lua_engine_answers);
  RUN_TEST(test_lua_engine_gives_no_answer);
  return UNITY_END();
}

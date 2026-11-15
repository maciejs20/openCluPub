// Tests of the CLU body rewrites of req:/resp: frames (lib/proto/grenton_proto/client_source.h, F-34): exact texts
// of the four rules (UDPs_NewMessage_unsafe, 5.15.24 N:144700-144760), their order, the decimal session, the CLU
// truncation caps, no match.
// Run: bash .claude/skills/openclu-coding/test.sh test_client_source

#include <unity.h>

#include <cstring>
#include <string>
#include <string_view>

#include "client_source.h"

using grenton::proto::ReqSource;
using grenton::proto::substitute_req_body;

namespace
{

constexpr std::uint32_t kIp = 0x0A4D0C64; // 10.77.12.100
constexpr std::uint16_t kPort = 4344;
char s_a[4200];
char s_b[4200];

// Sender 10.77.12.100:4344, session 0x1f (31), ciphertext of `cipher_len` bytes.
ReqSource source(std::size_t cipher_len = 2000)
{
  ReqSource src;
  src.ip = kIp;
  src.port = kPort;
  src.session = 0x1f;
  src.cipher_len = cipher_len;
  return src;
}

// Runs the rewrite with the full buffers and returns the result as a string.
std::string rewrite(std::string_view body, std::size_t cipher_len = 2000)
{
  return std::string(substitute_req_body(body, source(cipher_len), s_a, s_b, sizeof s_a));
}

} // namespace

// Unity hooks: nothing to set up.
void setUp()
{
}

// Unity hooks: nothing to tear down.
void tearDown()
{
}

// "clientRegister(0,0," becomes the sender's address; the comma behind 0,0 is consumed.
void test_register_rewritten()
{
  TEST_ASSERT_EQUAL_STRING("SYSTEM:clientRegister(\"10.77.12.100\",4344,7,{{DOU8676,0}})",
                           rewrite("SYSTEM:clientRegister(0,0,7,{{DOU8676,0}})").c_str());
}

// "clientDestroy(0,0," is rewritten the same way (skip 18).
void test_destroy_rewritten()
{
  TEST_ASSERT_EQUAL_STRING("SYSTEM:clientDestroy(\"10.77.12.100\",4344,7)",
                           rewrite("SYSTEM:clientDestroy(0,0,7)").c_str());
}

// Text before the match is dropped, as the CLU builds the new body from the match on.
void test_prefix_dropped()
{
  TEST_ASSERT_EQUAL_STRING("SYSTEM:clientRegister(\"10.77.12.100\",4344,1,{})",
                           rewrite("x=1;clientRegister(0,0,1,{})").c_str());
}

// A body without a pattern comes back as the same view (no copy).
void test_no_match()
{
  const std::string_view body = "SYSTEM:clientRegister(\"1.2.3.4\",1,1,{})";
  const std::string_view out = substitute_req_body(body, source(), s_a, s_b, sizeof s_a);
  TEST_ASSERT_EQUAL_PTR(body.data(), out.data());
  TEST_ASSERT_EQUAL(body.size(), out.size());
}

// Body ending right after "0,0": the CLU reads the zeroed tail of its buffer, so the rest is empty.
void test_short_rest()
{
  TEST_ASSERT_EQUAL_STRING("SYSTEM:clientRegister(\"10.77.12.100\",4344,", rewrite("clientRegister(0,0").c_str());
}

// mqttRegister( and mqttDestroy( get the frame session in decimal right after the parenthesis.
void test_mqtt_rules()
{
  TEST_ASSERT_EQUAL_STRING("SYSTEM:mqttRegister(31,\"u\",{})", rewrite("SYSTEM:mqttRegister(\"u\",{})").c_str());
  TEST_ASSERT_EQUAL_STRING("SYSTEM:mqttDestroy(31,\"u\")", rewrite("mqttDestroy(\"u\")").c_str());
}

// CLU order: mqttRegister, clientRegister, clientDestroy, mqttDestroy, each on the result of the previous one.
void test_rule_order()
{
  // clientRegister runs on the mqttRegister result: the text before "clientRegister(0,0" is dropped.
  TEST_ASSERT_EQUAL_STRING("SYSTEM:clientRegister(\"10.77.12.100\",4344,x)",
                           rewrite("mqttRegister(a);clientRegister(0,0,x)").c_str());
  // mqttDestroy runs last on the clientDestroy result.
  TEST_ASSERT_EQUAL_STRING("SYSTEM:mqttDestroy(31,u)", rewrite("clientDestroy(0,0,mqttDestroy(u)").c_str());
}

// A result longer than the CLU buffer (ciphertext length + 65 / + 80) is cut, never rejected.
void test_truncated_at_clu_cap()
{
  // mqtt cap: 16 + 65 = 81 bytes, so 80 characters stay.
  const std::string long_body = "mqttRegister(" + std::string(200, 'x');
  const std::string mqtt = rewrite(long_body, 16);
  TEST_ASSERT_EQUAL(80u, mqtt.size());
  TEST_ASSERT_EQUAL_STRING_LEN("SYSTEM:mqttRegister(31,xxx", mqtt.c_str(), 26);
  // client cap: 16 + 80 = 96 bytes, so 95 characters stay.
  const std::string client = rewrite("clientRegister(0,0," + std::string(200, 'y'), 16);
  TEST_ASSERT_EQUAL(95u, client.size());
  // Exactly at the cap: "SYSTEM:clientDestroy(\"10.77.12.100\",4344," is 41 characters; 95 - 41 = 54 of the rest.
  const std::string fits = rewrite("clientDestroy(0,0," + std::string(54, 'z'), 16);
  TEST_ASSERT_EQUAL(95u, fits.size());
  TEST_ASSERT_EQUAL('z', fits.back());
}

// Without buffers the body is returned unchanged.
void test_no_buffers()
{
  const std::string_view body = "clientRegister(0,0,1,{})";
  TEST_ASSERT_EQUAL_PTR(body.data(), substitute_req_body(body, source(), nullptr, s_b, sizeof s_b).data());
  TEST_ASSERT_EQUAL_PTR(body.data(), substitute_req_body(body, source(), s_a, s_b, 0).data());
}

// Runs the tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_register_rewritten);
  RUN_TEST(test_destroy_rewritten);
  RUN_TEST(test_prefix_dropped);
  RUN_TEST(test_no_match);
  RUN_TEST(test_short_rest);
  RUN_TEST(test_mqtt_rules);
  RUN_TEST(test_rule_order);
  RUN_TEST(test_truncated_at_clu_cap);
  RUN_TEST(test_no_buffers);
  return UNITY_END();
}

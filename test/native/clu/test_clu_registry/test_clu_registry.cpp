// Tests of lib/clu/clu_registry: the extra registrations of register_all (each function at most once, a null entry
// skipped, a null list refused, a refusing function stops the call, the record of done extras holds 12), the
// registry that registers no built-in class by itself (the CLU set comes from clu_builtin), and the declared CLU
// address read back after a script load.  One process per suite: the registry state is kept between
// the tests in the order of main().
// Run: bash .claude/skills/openclu-coding/test.sh test_clu_registry

#include <unity.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "class_catalog.h"
#include "clu/clu.h"
#include "clu_registry.h"
#include "../../support/main_lua.h"

namespace
{

// Calls of each fake extra registration function.
int s_calls[14] = {};

// Fake extra registration `N`: counts its call and accepts it.
template <int N> bool accept_extra()
{
  s_calls[N] += 1;
  return true;
}

// Fake extra registration that counts its call and refuses it (catalogue full).
bool refuse_extra()
{
  s_calls[13] += 1;
  return false;
}

} // namespace

// Unity hook: the call counters start at 0 in every test.
void setUp()
{
  std::memset(s_calls, 0, sizeof s_calls);
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// A null list with n > 0 is refused before anything is registered; a null list with n = 0 is an empty list.
void test_null_extra_list()
{
  TEST_ASSERT_FALSE(clu_registry::register_all(clu_registry::Identity::GateModbus, nullptr, 1));
  TEST_ASSERT_TRUE(clu_registry::register_all(clu_registry::Identity::GateModbus, nullptr, 0));
}

// GATE identity: only the extras run; a null entry is skipped; a second call does not repeat a done extra.
void test_gate_extras_once()
{
  const clu_registry::Registration extra[] = {&accept_extra<0>, nullptr, &accept_extra<1>};
  TEST_ASSERT_TRUE(clu_registry::register_all(clu_registry::Identity::GateModbus, extra, 3));
  TEST_ASSERT_EQUAL_INT(1, s_calls[0]);
  TEST_ASSERT_EQUAL_INT(1, s_calls[1]);
  TEST_ASSERT_TRUE(clu_registry::register_all(clu_registry::Identity::GateModbus, extra, 3));
  TEST_ASSERT_EQUAL_INT(1, s_calls[0]);
  TEST_ASSERT_EQUAL_INT(1, s_calls[1]);
}

// A refusing extra makes the call false and is not recorded as done: a later call tries it again.
void test_refusing_extra_not_recorded()
{
  const clu_registry::Registration extra[] = {&refuse_extra, &accept_extra<2>};
  TEST_ASSERT_FALSE(clu_registry::register_all(clu_registry::Identity::GateModbus, extra, 2));
  TEST_ASSERT_EQUAL_INT(1, s_calls[13]);
  TEST_ASSERT_EQUAL_INT(0, s_calls[2]);
  TEST_ASSERT_FALSE(clu_registry::register_all(clu_registry::Identity::GateModbus, extra, 2));
  TEST_ASSERT_EQUAL_INT(2, s_calls[13]);
}

// The record of done extras holds 12 functions (the GATE ALARM list has 10): with two already done
// (test_gate_extras_once) ten more fit and the 13th distinct one is refused without being called.
void test_extra_record_bounded()
{
  const clu_registry::Registration extra[] = {&accept_extra<2>, &accept_extra<3>, &accept_extra<4>, &accept_extra<5>,
                                              &accept_extra<6>, &accept_extra<7>, &accept_extra<8>, &accept_extra<9>,
                                              &accept_extra<10>, &accept_extra<11>};
  TEST_ASSERT_TRUE(clu_registry::register_all(clu_registry::Identity::GateModbus, extra, 10));
  for (int i = 2; i <= 11; ++i)
  {
    TEST_ASSERT_EQUAL_INT(1, s_calls[i]);
  }
  const clu_registry::Registration thirteenth[] = {&accept_extra<12>};
  TEST_ASSERT_FALSE(clu_registry::register_all(clu_registry::Identity::GateModbus, thirteenth, 1));
  TEST_ASSERT_EQUAL_INT(0, s_calls[12]);
}

// The registry registers no built-in class by itself: after the GATE registrations OBJECT:new of the CLU object
// (class 0) gives nil, and the CLU identity with an empty list still registers none (clu_builtin brings them).
void test_gate_identity_registers_no_builtin()
{
  TEST_ASSERT_NULL(grenton::runtime::find_class(0));
  TEST_ASSERT_TRUE(clu_registry::register_all(clu_registry::Identity::Clu, nullptr, 0));
  TEST_ASSERT_NULL(grenton::runtime::find_class(0));
}

// The address of OBJECT:new(0, ip, ...) of the loaded script is read back; reset clears it.  The CLU class enters
// the catalogue directly (the registry record is full after test_extra_record_bounded).
void test_declared_clu_ip()
{
  TEST_ASSERT_TRUE(clu_objects::clu::register_plugin());
  clu_registry::reset_declared_clu_ip();
  TEST_ASSERT_EQUAL_UINT32(0u, clu_registry::declared_clu_ip_u32());
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  const char *script = "CLU = OBJECT:new(0, 0x0A4D0C64, \"CLU1\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, script, std::strlen(script), nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_HEX32(0x0A4D0C64u, clu_registry::declared_clu_ip_u32());
  clu_registry::reset_declared_clu_ip();
  TEST_ASSERT_EQUAL_UINT32(0u, clu_registry::declared_clu_ip_u32());
}

// Runs the tests in the order the registry state needs.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_null_extra_list);
  RUN_TEST(test_gate_extras_once);
  RUN_TEST(test_refusing_extra_not_recorded);
  RUN_TEST(test_extra_record_bounded);
  RUN_TEST(test_gate_identity_registers_no_builtin);
  RUN_TEST(test_declared_clu_ip);
  return UNITY_END();
}

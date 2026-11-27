// Purpose: host tests of the HTTP route count of an openClu image (lib/core/core_route_count route_count.h, R-3),
// run on the PC: pio test -e native -f native/core/test_route_count.  Each gated group gets its own count, so a
// wrong gate shows as a wrong bit in the total.
#include <unity.h>

#include "route_count.h"

using route_count::Gates;
using route_count::Groups;
using route_count::total;

namespace
{

// Group counts with distinct sums per gate (the firmware counts are uint8_t).
Groups bits()
{
  Groups g;
  g.status = 1;
  g.auth = 1;
  g.config = 1;
  g.power = 1;
  g.system = 1;
  g.selftest = 1;
  g.coredump = 1;
  g.memory = 1;
  g.assets = 1; // the nine groups every image has: 9
  g.ota = 16;
  g.ota_assets = 32;
  g.grenton = 64;
  g.plugins = 128;
  g.onewire = 200;
  g.mqtt = 100;
  g.screen = 50;
  g.tfbus = 20;
  g.gate_alarm = 10;
  g.wifi_setup = 2;
  g.ws_push = 4;
  g.notify = 8;
  return g;
}

} // namespace

// Nothing to set up.
void setUp()
{
}

// Nothing to clean up.
void tearDown()
{
}

// No gate: only the groups every image has.
void test_no_gates_counts_base_groups()
{
  TEST_ASSERT_EQUAL_UINT(9u, total(bits(), Gates{}));
}

// R-3: a gatealarm image (CLU on, 1-Wire off) does not count the 1-Wire routes.
void test_clu_without_onewire_skips_onewire()
{
  Gates on;
  on.clu = true;
  on.gate_alarm = true;
  TEST_ASSERT_EQUAL_UINT(9u + 64u + 128u + 10u, total(bits(), on));
}

// CLU with 1-Wire counts the 1-Wire routes; 1-Wire without CLU does not.
void test_onewire_needs_clu()
{
  Gates on;
  on.onewire = true;
  TEST_ASSERT_EQUAL_UINT(9u, total(bits(), on));
  on.clu = true;
  TEST_ASSERT_EQUAL_UINT(9u + 64u + 128u + 200u, total(bits(), on));
}

// R-3: the notifier routes count with the notify feature.
void test_notify_counted()
{
  Gates on;
  on.notify = true;
  TEST_ASSERT_EQUAL_UINT(9u + 8u, total(bits(), on));
}

// MQTT needs CLU; OTA assets need OTA.
void test_mqtt_needs_clu_and_assets_need_ota()
{
  Gates on;
  on.mqtt = true;
  on.assets = true;
  TEST_ASSERT_EQUAL_UINT(9u, total(bits(), on));
  on.clu = true;
  on.ota = true;
  TEST_ASSERT_EQUAL_UINT(9u + 64u + 128u + 100u + 16u + 32u, total(bits(), on));
}

// The remaining single gates each add their own group.
void test_single_gates()
{
  Gates on;
  on.display = true;
  on.tfbus_slave = true;
  on.wifi = true;
  on.ws_push = true;
  TEST_ASSERT_EQUAL_UINT(9u + 50u + 20u + 2u + 4u, total(bits(), on));
}

// Runs the route count tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_no_gates_counts_base_groups);
  RUN_TEST(test_clu_without_onewire_skips_onewire);
  RUN_TEST(test_onewire_needs_clu);
  RUN_TEST(test_notify_counted);
  RUN_TEST(test_mqtt_needs_clu_and_assets_need_ota);
  RUN_TEST(test_single_gates);
  return UNITY_END();
}

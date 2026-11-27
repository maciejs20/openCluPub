// Native tests of the self-test decisions (lib/diag/diag_selftest_plan): the optional checks per board and the Ethernet
// verdict with its detail text.
// Run: bash .claude/skills/openclu-coding/test.sh test_selftest_plan
#include <unity.h>

#include <cstdio>
#include <cstring>

#include "selftest_plan.h"

using board_model::Features;
using board_model::NetIf;
using board_model::NetKind;
using net_phy::LinkHint;
using net_uplink::LinkFault;
using net_uplink::LinkState;
using selftest_plan::EthInput;
using selftest_plan::Plan;
using selftest_plan::Verdict;

void setUp() {}
void tearDown() {}

namespace
{

// Features with only the given display, Wi-Fi and Ethernet switches set.
Features features(bool display, bool wifi, bool ethernet)
{
  Features f{};
  f.display = display;
  f.wifi = wifi;
  f.ethernet = ethernet;
  return f;
}

// Ethernet snapshot of an up link at 100 Mb/s full duplex with no link losses and no PHY read.
EthInput eth_up()
{
  return EthInput{LinkState::Up, LinkFault::None, true, "10.77.11.48", 100, true, 0, false, LinkHint::Up};
}

} // namespace

// KC868-A8 LITE: Ethernet RMII plus a Wi-Fi radio with the feature off, no display, no PSRAM.
void test_plan_kc868_ethernet_only()
{
  const NetIf netifs[] = {{NetKind::EthRmii}, {NetKind::WifiNative}};
  const Plan p = selftest_plan::plan(features(false, false, true), 0, netifs, 2);
  TEST_ASSERT_FALSE(p.psram);
  TEST_ASSERT_FALSE(p.screen);
  TEST_ASSERT_FALSE(p.wifi);
  TEST_ASSERT_TRUE(p.ethernet);
}

// Waveshare S3 LCD 4.3: display, Wi-Fi, PSRAM, no Ethernet.
void test_plan_lcd43_display_wifi()
{
  const NetIf netifs[] = {{NetKind::WifiNative}};
  const Plan p = selftest_plan::plan(features(true, true, false), 8u << 20, netifs, 1);
  TEST_ASSERT_TRUE(p.psram);
  TEST_ASSERT_TRUE(p.screen);
  TEST_ASSERT_TRUE(p.wifi);
  TEST_ASSERT_FALSE(p.ethernet);
}

// ESP32-S3 DevKit: Wi-Fi without a display; a hosted radio counts as Wi-Fi.
void test_plan_devkit_and_hosted_wifi()
{
  const NetIf native[] = {{NetKind::WifiNative}};
  Plan p = selftest_plan::plan(features(false, true, false), 8u << 20, native, 1);
  TEST_ASSERT_FALSE(p.screen);
  TEST_ASSERT_TRUE(p.wifi);
  TEST_ASSERT_FALSE(p.ethernet);
  const NetIf hosted[] = {{NetKind::WifiHosted}};
  p = selftest_plan::plan(features(false, true, false), 0, hosted, 1);
  TEST_ASSERT_TRUE(p.wifi);
}

// A feature without its interface, an interface without its feature and no interfaces: no network check.
void test_plan_feature_needs_interface()
{
  const NetIf w5500[] = {{NetKind::EthSpiW5500}};
  Plan p = selftest_plan::plan(features(false, true, true), 0, w5500, 1);
  TEST_ASSERT_FALSE(p.wifi);
  TEST_ASSERT_FALSE(p.ethernet);
  p = selftest_plan::plan(features(false, true, true), 0, nullptr, 0);
  TEST_ASSERT_FALSE(p.wifi);
  TEST_ASSERT_FALSE(p.ethernet);
}

// Ethernet by driver (Z-790): a W5500 counts with eth_spi, an RMII interface only without it.
void test_plan_ethernet_by_driver()
{
  const NetIf w5500[] = {{NetKind::EthSpiW5500}};
  const NetIf rmii[] = {{NetKind::EthRmii}};
  Features spi = features(false, false, true);
  spi.eth_spi = true;
  TEST_ASSERT_TRUE(selftest_plan::plan(spi, 0, w5500, 1).ethernet);
  TEST_ASSERT_FALSE(selftest_plan::plan(spi, 0, rmii, 1).ethernet);
  TEST_ASSERT_TRUE(selftest_plan::plan(features(false, false, true), 0, rmii, 1).ethernet);
}

// Up without losses: pass with address, speed, duplex and the loss count.
void test_eth_up_pass()
{
  char out[96];
  TEST_ASSERT_EQUAL(Verdict::Pass, selftest_plan::ethernet_check(eth_up(), out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("10.77.11.48, 100 Mb/s full, zaniki łącza: 0", out);
  EthInput in = eth_up();
  in.full_duplex = false;
  in.speed_mbps = 10;
  in.ip = nullptr;
  TEST_ASSERT_EQUAL(Verdict::Pass, selftest_plan::ethernet_check(in, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(", 10 Mb/s half, zaniki łącza: 0", out);
}

// One link loss (the boundary kEthLinkDownsWarn) warns; the PHY state is appended when read.
void test_eth_up_with_losses_warns()
{
  char out[96];
  EthInput in = eth_up();
  in.link_downs = selftest_plan::kEthLinkDownsWarn;
  in.phy_read = true;
  TEST_ASSERT_EQUAL(Verdict::Warn, selftest_plan::ethernet_check(in, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("10.77.11.48, 100 Mb/s full, zaniki łącza: 1, PHY: łącze", out);
}

// Fault, no address, connecting, down and unused states.
void test_eth_states()
{
  char out[96];
  EthInput in = eth_up();
  in.fault = LinkFault::PhyNotFound;
  TEST_ASSERT_EQUAL(Verdict::Fail, selftest_plan::ethernet_check(in, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("PHY nie odpowiada, zaniki łącza: 0", out);
  in = eth_up();
  in.state = LinkState::NoIp;
  TEST_ASSERT_EQUAL(Verdict::Warn, selftest_plan::ethernet_check(in, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("łącze bez adresu IP, zaniki łącza: 0", out);
  in.state = LinkState::Connecting;
  TEST_ASSERT_EQUAL(Verdict::Warn, selftest_plan::ethernet_check(in, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("łączenie, zaniki łącza: 0", out);
  in.state = LinkState::Down;
  in.link_downs = 3;
  in.phy_read = true;
  in.phy_hint = LinkHint::NoEnergy;
  TEST_ASSERT_EQUAL(Verdict::Warn, selftest_plan::ethernet_check(in, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("brak łącza, zaniki łącza: 3, PHY: brak sygnału w kablu", out);
  in.state = LinkState::Unused;
  in.phy_read = false;
  TEST_ASSERT_EQUAL(Verdict::Warn, selftest_plan::ethernet_check(in, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("brak łącza, zaniki łącza: 3", out);
}

// Every PHY state has its own Polish name; an unknown value gives "?".
void test_eth_phy_names()
{
  const LinkHint hints[] = {LinkHint::Up,         LinkHint::Reset,       LinkHint::PowerDown,
                            LinkHint::Isolated,   LinkHint::Loopback,    LinkHint::RemoteFault,
                            LinkHint::NoEnergy,   LinkHint::ParallelFault, LinkHint::SignalNoLink};
  const char *names[] = {"łącze",         "reset",
                         "wyłączony",     "odizolowany",
                         "pętla zwrotna", "błąd po stronie przełącznika",
                         "brak sygnału w kablu", "błąd wykrywania trybu", "sygnał bez łącza"};
  char out[128];
  char expected[128];
  EthInput in = eth_up();
  in.phy_read = true;
  for (size_t i = 0; i < sizeof hints / sizeof hints[0]; ++i)
  {
    in.phy_hint = hints[i];
    selftest_plan::ethernet_check(in, out, sizeof out);
    std::snprintf(expected, sizeof expected, "10.77.11.48, 100 Mb/s full, zaniki łącza: 0, PHY: %s", names[i]);
    TEST_ASSERT_EQUAL_STRING(expected, out);
  }
  in.phy_hint = static_cast<LinkHint>(200);
  selftest_plan::ethernet_check(in, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("10.77.11.48, 100 Mb/s full, zaniki łącza: 0, PHY: ?", out);
}

// Small buffers: no output buffer fails, a short one is truncated with its NUL kept and the suffixes skipped.
void test_eth_small_buffers()
{
  char out[12];
  TEST_ASSERT_EQUAL(Verdict::Fail, selftest_plan::ethernet_check(eth_up(), nullptr, 8));
  TEST_ASSERT_EQUAL(Verdict::Fail, selftest_plan::ethernet_check(eth_up(), out, 0));
  EthInput in = eth_up();
  in.phy_read = true;
  TEST_ASSERT_EQUAL(Verdict::Pass, selftest_plan::ethernet_check(in, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("10.77.11.48", out);
  char mid[40];
  TEST_ASSERT_EQUAL(Verdict::Pass, selftest_plan::ethernet_check(in, mid, sizeof mid));
  TEST_ASSERT_EQUAL(sizeof mid - 1, strlen(mid));
}

// Runs the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_plan_kc868_ethernet_only);
  RUN_TEST(test_plan_lcd43_display_wifi);
  RUN_TEST(test_plan_devkit_and_hosted_wifi);
  RUN_TEST(test_plan_feature_needs_interface);
  RUN_TEST(test_plan_ethernet_by_driver);
  RUN_TEST(test_eth_up_pass);
  RUN_TEST(test_eth_up_with_losses_warns);
  RUN_TEST(test_eth_states);
  RUN_TEST(test_eth_phy_names);
  RUN_TEST(test_eth_small_buffers);
  return UNITY_END();
}

// Native tests of the settings contract (lib/core/settings_contract): openClu's settings meet the concept, and the
// concept refuses a struct by field name and by field type, while accepting another product's struct; the portal
// fields belong only to PortalSettings (platform 0.16.0, a build with PLATFORM_STARTUP_PORTAL, Z-932).
// bash .claude/skills/openclu-coding/test.sh test_settings_contract
#include <unity.h>

#include <cstdint>

#include "settings_contract.h"
#include "settings_model.h"

using settings_contract::PlatformSettings;
using settings_contract::PortalSettings;

namespace other
{

// Result of the other product's effective_ip().
struct Ip
{
  bool dhcp;
  char addr[16];
  char mask[16];
  char gw[16];
};

// Settings of another product: the contract fields in another order, with one of its own in front.
struct Good
{
  char homekit_code[9];
  char mqtt_url[8];
  char portal_token[8];
  char portal_url[8];
  bool portal_enabled;
  char ntp_server[8];
  uint32_t time_zone;
  char ip_dns2[16];
  char ip_dns1[16];
  char ip_gw[16];
  char ip_mask[16];
  char ip_addr[16];
  char ip_mode[8];
  char ap_mode[8];
  char net_uplink[8];
  char wifi_pass[8];
  char wifi_ssid[8];
  char hostname[8];
};
Ip effective_ip(const Good &);
void copy_network_fields(Good &, const Good &);

// The same without `portal_url`.
struct NoPortalUrl
{
  char mqtt_url[8], portal_token[8], ntp_server[8], ip_dns2[16], ip_dns1[16], ip_gw[16], ip_mask[16], ip_addr[16];
  char ip_mode[8], ap_mode[8], net_uplink[8], wifi_pass[8], wifi_ssid[8], hostname[8];
  bool portal_enabled;
  uint32_t time_zone;
};
Ip effective_ip(const NoPortalUrl &);
void copy_network_fields(NoPortalUrl &, const NoPortalUrl &);

// The same without `ntp_server`.
struct NoNtpServer
{
  char mqtt_url[8], portal_token[8], portal_url[8], ip_dns2[16], ip_dns1[16], ip_gw[16], ip_mask[16], ip_addr[16];
  char ip_mode[8], ap_mode[8], net_uplink[8], wifi_pass[8], wifi_ssid[8], hostname[8];
  bool portal_enabled;
  uint32_t time_zone;
};
Ip effective_ip(const NoNtpServer &);
void copy_network_fields(NoNtpServer &, const NoNtpServer &);

// The same with `hostname` as a pointer, which sizeof in the shared code would read wrongly.
struct PointerHostname
{
  char mqtt_url[8], portal_token[8], portal_url[8], ntp_server[8], ip_dns2[16], ip_dns1[16], ip_gw[16], ip_mask[16];
  char ip_addr[16], ip_mode[8], ap_mode[8], net_uplink[8], wifi_pass[8], wifi_ssid[8];
  const char *hostname;
  bool portal_enabled;
  uint32_t time_zone;
};
Ip effective_ip(const PointerHostname &);
void copy_network_fields(PointerHostname &, const PointerHostname &);

// All fields, without the functions.
struct NoFunctions
{
  char mqtt_url[8], portal_token[8], portal_url[8], ntp_server[8], ip_dns2[16], ip_dns1[16], ip_gw[16], ip_mask[16];
  char ip_addr[16], ip_mode[8], ap_mode[8], net_uplink[8], wifi_pass[8], wifi_ssid[8], hostname[8];
  bool portal_enabled;
  uint32_t time_zone;
};

} // namespace other

// Resets nothing: the concepts have no state.
void setUp()
{
}

// Nothing to remove.
void tearDown()
{
}

// openClu's own settings meet the contract the shared code relies on.
void test_panel_settings_meet_the_contract()
{
  TEST_ASSERT_TRUE(PlatformSettings<settings::Settings>);
}

// Another product's struct passes with its fields in any order.
void test_other_product_order_is_free()
{
  TEST_ASSERT_TRUE(PlatformSettings<other::Good>);
}

// A missing field is refused.
void test_missing_field_is_refused()
{
  TEST_ASSERT_FALSE(PlatformSettings<other::NoNtpServer>);
}

// A struct without a portal field meets the platform contract but not the portal one, which a build with the
// startupPortal registration checks; openClu's settings meet both.
void test_portal_fields_only_in_portal_contract()
{
  TEST_ASSERT_TRUE(PlatformSettings<other::NoPortalUrl>);
  TEST_ASSERT_FALSE(PortalSettings<other::NoPortalUrl>);
  TEST_ASSERT_TRUE(PortalSettings<other::Good>);
  TEST_ASSERT_TRUE(PortalSettings<settings::Settings>);
}

// A text field must be an array.
void test_pointer_text_field_is_refused()
{
  TEST_ASSERT_FALSE(PlatformSettings<other::PointerHostname>);
}

// The functions belong to the contract too.
void test_missing_functions_are_refused()
{
  TEST_ASSERT_FALSE(PlatformSettings<other::NoFunctions>);
}

// Runs the tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_panel_settings_meet_the_contract);
  RUN_TEST(test_other_product_order_is_free);
  RUN_TEST(test_missing_field_is_refused);
  RUN_TEST(test_portal_fields_only_in_portal_contract);
  RUN_TEST(test_pointer_text_field_is_refused);
  RUN_TEST(test_missing_functions_are_refused);
  return UNITY_END();
}

// Native tests of the shared board facts (lib/core/board_base): the lookups run over any product's board spec that
// meets the PlatformSpec concept, and the concepts accept and refuse by field name. The spec here is a minimal other
// product, not openClu's BoardSpec (the openClu specs are covered by test_board_spec).
// bash .claude/skills/openclu-coding/test.sh test_board_base
#include <unity.h>

#include <cstdint>

#include "board_base.h"
#include "board_types.h"

using namespace board_model;

namespace
{

// Features of another product: the fields of the concept in another order, with one of its own in front.
struct OtherFeatures
{
  bool homekit, mqtt_tls, rtc, psram, usb_console, eth_spi, ethernet, wifi;
};

// The same without `rtc`.
struct NoRtcFeatures
{
  bool wifi, ethernet, eth_spi, usb_console, psram, mqtt_tls;
};

// Variant of another product: only the common fields.
struct OtherVariant : VariantBase
{
};

// Minimal board spec of another product, without BoardDef and ClassSpec.
struct OtherSpec
{
  Chip chip;
  const BoardPin *pins;
  uint8_t pin_count;
  const NetIf *netifs;
  uint8_t netif_count;
  const OtherVariant *variants;
  uint8_t variant_count;
  OtherFeatures features;
};

// The spec with features of the wrong shape.
struct NoRtcSpec
{
  Chip chip;
  const BoardPin *pins;
  uint8_t pin_count;
  const NetIf *netifs;
  uint8_t netif_count;
  const OtherVariant *variants;
  uint8_t variant_count;
  NoRtcFeatures features;
};

static_assert(PlatformFeatures<OtherFeatures>);
static_assert(!PlatformFeatures<NoRtcFeatures>);
static_assert(PlatformSpec<OtherSpec>);
static_assert(!PlatformSpec<NoRtcSpec>);
static_assert(PlatformFeatures<Features>);
static_assert(PlatformSpec<BoardSpec>);

constexpr BoardPin kPins[] = {
  { 43, Role::Uart0Tx, kCapNone, false, "", "" },
  { 44, Role::Uart0Rx, kCapNone, false, "", "" },
  { 10, Role::LcdData, kCapNone, false, "", "", 3 },
};
constexpr BoardPin kPinsTxOnly[] = {
  { 43, Role::Uart0Tx, kCapNone, false, "", "" },
};
constexpr NetIf kWifi[] = { { NetKind::WifiNative } };
constexpr NetIf kEth[] = { { NetKind::WifiNative }, { NetKind::EthRmii } };
constexpr OtherVariant kVariants[] = { { { "n4", 4u << 20, 0, PsramType::None, true, 1u << 20, 1u << 20 } } };
constexpr OtherFeatures kWifiOnly{ false, false, false, false, false, false, false, true };
constexpr OtherFeatures kEthOn{ false, false, false, false, false, false, true, false };
constexpr OtherFeatures kBoth{ false, false, false, false, false, false, true, true };
constexpr OtherFeatures kUsb{ false, false, false, false, true, false, false, false };

template <uint8_t P, uint8_t N>
// Returns the spec with `pins` and network interfaces `netifs` under features `f`.
constexpr OtherSpec make_spec(const BoardPin (&pins)[P], const NetIf (&netifs)[N], OtherFeatures f)
{
  return OtherSpec{ Chip::Esp32S3, pins, P, netifs, N, kVariants, 1, f };
}

constexpr OtherSpec kSpec = make_spec(kPins, kWifi, kWifiOnly);

} // namespace

// Resets nothing: every test reads constants.
void setUp() {}

// Nothing to remove.
void tearDown() {}

// pin_of() finds role and line, and answers 0xFF for an absent role and for another line of a present role.
void test_pin_of_finds_role_and_line()
{
  static_assert(pin_of(kSpec, Role::Uart0Rx) == 44);
  TEST_ASSERT_EQUAL_UINT8(43, pin_of(kSpec, Role::Uart0Tx));
  TEST_ASSERT_EQUAL_UINT8(10, pin_of(kSpec, Role::LcdData, 3));
  TEST_ASSERT_EQUAL_UINT8(0xFF, pin_of(kSpec, Role::LcdData));
  TEST_ASSERT_EQUAL_UINT8(0xFF, pin_of(kSpec, Role::Button));
}

// console_of(): both UART0 pins give Uart0, one gives None, usb_console wins over the pins.
void test_console_of_each_kind()
{
  static_assert(console_of(kSpec) == Console::Uart0);
  static_assert(console_of(make_spec(kPinsTxOnly, kWifi, kWifiOnly)) == Console::None);
  static_assert(console_of(make_spec(kPins, kWifi, kUsb)) == Console::UsbJtag);
  TEST_ASSERT_TRUE(console_of(kSpec) == Console::Uart0);
}

// net_offer() of a Wi-Fi board: uplink wifi, AP fallback and off.
void test_net_offer_wifi_board()
{
  const NetOffer o = net_offer(kSpec);
  TEST_ASSERT_FALSE(o.eth);
  TEST_ASSERT_TRUE(o.wifi);
  TEST_ASSERT_TRUE(o.ap_fallback);
  TEST_ASSERT_FALSE(o.ap_service);
  TEST_ASSERT_TRUE(o.ap_off);
}

// net_offer() of an Ethernet board: Ethernet wins over Wi-Fi, AP only in service mode.
void test_net_offer_ethernet_board()
{
  const NetOffer o = net_offer(make_spec(kPins, kEth, kBoth));
  TEST_ASSERT_TRUE(o.eth);
  TEST_ASSERT_FALSE(o.wifi);
  TEST_ASSERT_FALSE(o.ap_fallback);
  TEST_ASSERT_TRUE(o.ap_service);
  TEST_ASSERT_FALSE(o.ap_off);
}

// net_offer(): an Ethernet interface with the feature off does not count; the feature without an interface neither.
void test_net_offer_ethernet_needs_feature_and_interface()
{
  TEST_ASSERT_FALSE(net_offer(make_spec(kPins, kEth, kWifiOnly)).eth);
  TEST_ASSERT_TRUE(net_offer(make_spec(kPins, kEth, kWifiOnly)).wifi);
  TEST_ASSERT_FALSE(net_offer(make_spec(kPins, kWifi, kEthOn)).eth);
  TEST_ASSERT_FALSE(net_offer(make_spec(kPins, kWifi, kEthOn)).wifi);
}

// A openClu variant keeps its flat initializer: the common fields come from VariantBase in their order, then its own.
void test_variant_flat_initializer_fills_base_and_own_fields()
{
  constexpr Variant v{ "n16", 16u << 20, 8u << 20, PsramType::Octal, true, 1, 2, 3, 4, Firmware::Tfbus };
  TEST_ASSERT_EQUAL_STRING("n16", v.id);
  TEST_ASSERT_EQUAL_UINT32(16u << 20, v.flash_bytes);
  TEST_ASSERT_EQUAL_UINT32(8u << 20, v.psram_bytes);
  TEST_ASSERT_TRUE(v.psram == PsramType::Octal);
  TEST_ASSERT_TRUE(v.ota);
  TEST_ASSERT_EQUAL_UINT32(1, v.app_slot_bytes);
  TEST_ASSERT_EQUAL_UINT32(2, v.fs_bytes);
  TEST_ASSERT_EQUAL_UINT32(3, v.tftp_file_bytes);
  TEST_ASSERT_EQUAL_UINT32(4, v.tftp_store_bytes);
  TEST_ASSERT_TRUE(v.firmware == Firmware::Tfbus);
}

// Runs the tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_pin_of_finds_role_and_line);
  RUN_TEST(test_console_of_each_kind);
  RUN_TEST(test_net_offer_wifi_board);
  RUN_TEST(test_net_offer_ethernet_board);
  RUN_TEST(test_net_offer_ethernet_needs_feature_and_interface);
  RUN_TEST(test_variant_flat_initializer_fills_base_and_own_fields);
  return UNITY_END();
}

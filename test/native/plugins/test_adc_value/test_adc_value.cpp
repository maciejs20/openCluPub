// Purpose: host tests of the ADC value channel model of lib/plugins/plugins_model (adc_value.h), run on the PC:
// pio test -e native.  Covers the ANALOG_DIN calibration table of both input groups at its bin edges and full scale,
// the rounding half away from zero, the quantisation onto the module's 10-bit grid at its edges, the terminal voltage
// of a direct pin and of a scaled channel, the range rule (range_mismatch) and the bindable ports.
#include <unity.h>

#include "adc_value.h"

using namespace plugins;

void setUp() {}
void tearDown() {}

// The table of analog-din.md 3.1 for AIN1–4 at v = 0, 1, 50, 51, 100, 101, 1000 and the full scale 1005.
void test_calibration_ten()
{
  const int64_t v[] = {0, 1, 50, 51, 100, 101, 1000};
  const int32_t expect[] = {0, 4, 53, 53, 104, 102, 1005};
  for (unsigned i = 0; i < sizeof v / sizeof v[0]; ++i)
  {
    TEST_ASSERT_EQUAL_INT32(expect[i], ain_calibrate(v[i], 1, AinGroup::Ten));
  }
  TEST_ASSERT_EQUAL_INT32(1005, ain_module_value(kAinRawMax, AinGroup::Ten));
}

// The table for AIN5–6 at the same points; full scale 505 (only with the truncated v = 500, see the header).
void test_calibration_five()
{
  const int64_t v[] = {0, 1, 50, 51, 100, 101, 500};
  const int32_t expect[] = {0, 3, 52, 53, 103, 102, 505};
  for (unsigned i = 0; i < sizeof v / sizeof v[0]; ++i)
  {
    TEST_ASSERT_EQUAL_INT32(expect[i], ain_calibrate(v[i], 1, AinGroup::Five));
  }
  TEST_ASSERT_EQUAL_INT32(505, ain_module_value(kAinRawMax, AinGroup::Five));
  TEST_ASSERT_EQUAL_INT32(0, ain_module_value(0, AinGroup::Five));
  // A code above 10 bits is clamped.
  TEST_ASSERT_EQUAL_INT32(505, ain_module_value(4095, AinGroup::Five));
}

// A result exactly between two units goes away from zero: v = 1.5 -> 4.5 -> 5 (AIN1–4), 3.5 -> 4 (AIN5–6).
void test_rounding_half_away_from_zero()
{
  TEST_ASSERT_EQUAL_INT32(5, ain_calibrate(3, 2, AinGroup::Ten));
  TEST_ASSERT_EQUAL_INT32(4, ain_calibrate(3, 2, AinGroup::Five));
  // Just under the half rounds down: v = 1.49 -> 4.49 -> 4.
  TEST_ASSERT_EQUAL_INT32(4, ain_calibrate(149, 100, AinGroup::Ten));
  TEST_ASSERT_EQUAL_INT32(0, ain_calibrate(-3, 2, AinGroup::Ten));
}

// Quantisation edges: the first code at 10 mV (AIN1–4) / 5 mV (AIN5–6), the top clamped to 1023.
void test_quantise_edges()
{
  TEST_ASSERT_EQUAL_UINT16(0, ain_quantise(0, AinGroup::Ten));
  TEST_ASSERT_EQUAL_UINT16(0, ain_quantise(9, AinGroup::Ten));
  TEST_ASSERT_EQUAL_UINT16(1, ain_quantise(10, AinGroup::Ten));
  TEST_ASSERT_EQUAL_UINT16(1023, ain_quantise(10050, AinGroup::Ten));
  TEST_ASSERT_EQUAL_UINT16(1023, ain_quantise(30000, AinGroup::Ten));
  TEST_ASSERT_EQUAL_UINT16(0, ain_quantise(4, AinGroup::Five));
  TEST_ASSERT_EQUAL_UINT16(1, ain_quantise(5, AinGroup::Five));
  TEST_ASSERT_EQUAL_UINT16(1022, ain_quantise(5005, AinGroup::Five));
  TEST_ASSERT_EQUAL_UINT16(1023, ain_quantise(5006, AinGroup::Five));
}

// Scale 0 = the pin voltage itself; scale 5000 = 5 V at 3.3 V on the pin; the whole chain on both groups.
void test_scale_direct_and_5000()
{
  TEST_ASSERT_EQUAL_UINT32(1650, adc_terminal_mv(1650, 0));
  TEST_ASSERT_EQUAL_UINT32(2500, adc_terminal_mv(1650, 5000));
  TEST_ASSERT_EQUAL_UINT32(5000, adc_terminal_mv(3300, 5000));
  TEST_ASSERT_EQUAL_INT32(166, adc_value_hundredths(1650, 0, AinGroup::Five));
  TEST_ASSERT_EQUAL_INT32(332, adc_value_hundredths(3300, 0, AinGroup::Five));
  TEST_ASSERT_EQUAL_INT32(331, adc_value_hundredths(3300, 0, AinGroup::Ten));
  TEST_ASSERT_EQUAL_INT32(251, adc_value_hundredths(1650, 5000, AinGroup::Five));
  TEST_ASSERT_EQUAL_INT32(504, adc_value_hundredths(3300, 5000, AinGroup::Five));
  TEST_ASSERT_EQUAL_INT32(1004, adc_value_hundredths(3300, 10000, AinGroup::Ten));
  TEST_ASSERT_EQUAL_INT32(0, adc_value_hundredths(0, 0, AinGroup::Ten));
  TEST_ASSERT_EQUAL_UINT32(3300, adc_channel_range_mv(0));
  TEST_ASSERT_EQUAL_UINT32(5000, adc_channel_range_mv(5000));
}

// range_mismatch: R > F or 2·R < F, at both edges of both groups.
void test_range_mismatch_rule()
{
  TEST_ASSERT_TRUE(ain_range_mismatch(3300, AinGroup::Ten));
  TEST_ASSERT_FALSE(ain_range_mismatch(3300, AinGroup::Five));
  TEST_ASSERT_TRUE(ain_range_mismatch(5000, AinGroup::Ten));
  TEST_ASSERT_TRUE(ain_range_mismatch(5024, AinGroup::Ten));
  TEST_ASSERT_FALSE(ain_range_mismatch(5025, AinGroup::Ten));
  TEST_ASSERT_FALSE(ain_range_mismatch(10050, AinGroup::Ten));
  TEST_ASSERT_TRUE(ain_range_mismatch(10051, AinGroup::Ten));
  TEST_ASSERT_TRUE(ain_range_mismatch(2524, AinGroup::Five));
  TEST_ASSERT_FALSE(ain_range_mismatch(2525, AinGroup::Five));
  TEST_ASSERT_FALSE(ain_range_mismatch(5050, AinGroup::Five));
  TEST_ASSERT_TRUE(ain_range_mismatch(5051, AinGroup::Five));
  // The fit mask over AIN1–6: 3.3 V and 5 V only AIN5–6, 10 V only AIN1–4, 5.04 V both groups, 20 V none.
  TEST_ASSERT_EQUAL_UINT8(0x30, ain_fit_mask(3300));
  TEST_ASSERT_EQUAL_UINT8(0x30, ain_fit_mask(5000));
  TEST_ASSERT_EQUAL_UINT8(0x0F, ain_fit_mask(10000));
  TEST_ASSERT_EQUAL_UINT8(0x3F, ain_fit_mask(5040));
  TEST_ASSERT_EQUAL_UINT8(0x00, ain_fit_mask(20000));
}

// Bindable: ANALOG_DIN ain0..ain5 only; groups and nominal ranges; the binding issue with its ranges.
void test_ports_and_binding_issue()
{
  AinPort p = ain_port("ANALOG_DIN", "ain0");
  TEST_ASSERT_TRUE(p.bindable);
  TEST_ASSERT_EQUAL_UINT8(0, p.ain);
  p = ain_port("ANALOG_DIN", "ain5");
  TEST_ASSERT_TRUE(p.bindable);
  TEST_ASSERT_EQUAL_UINT8(5, p.ain);
  TEST_ASSERT_FALSE(ain_port("ANALOG_DIN", "ain6").bindable);
  TEST_ASSERT_FALSE(ain_port("ANALOG_DIN", "aout0").bindable);
  TEST_ASSERT_FALSE(ain_port("ANALOG_DIN", "ain10").bindable);
  TEST_ASSERT_FALSE(ain_port("IO_MODULE_DIN_8", "din0").bindable);
  TEST_ASSERT_FALSE(ain_port(nullptr, "ain0").bindable);
  TEST_ASSERT_FALSE(ain_port("ANALOG_DIN", nullptr).bindable);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AinGroup::Ten), static_cast<int>(ain_group(3)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AinGroup::Five), static_cast<int>(ain_group(4)));
  TEST_ASSERT_EQUAL_UINT8(10, ain_nominal_v(AinGroup::Ten));
  TEST_ASSERT_EQUAL_UINT8(5, ain_nominal_v(AinGroup::Five));

  AinBindingRange r;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BindingIssue::RangeMismatch),
                        static_cast<int>(adc_value_binding_issue("ANALOG_DIN", "ain0", 5000, r)));
  TEST_ASSERT_EQUAL_UINT8(10, r.port_v);
  TEST_ASSERT_EQUAL_UINT32(5000, r.channel_mv);
  AinBindingRange ok;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BindingIssue::None),
                        static_cast<int>(adc_value_binding_issue("ANALOG_DIN", "ain4", 5000, ok)));
  TEST_ASSERT_EQUAL_UINT8(0, ok.port_v);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BindingIssue::KindMismatch),
                        static_cast<int>(adc_value_binding_issue("ANALOG_DIN", "ain6", 0, ok)));
  TEST_ASSERT_EQUAL_STRING("range_mismatch", binding_issue_name(BindingIssue::RangeMismatch));
  TEST_ASSERT_TRUE(binding_compatible(ChannelKind::AnalogValue, PortDir::Value));
  TEST_ASSERT_FALSE(binding_compatible(ChannelKind::AnalogValue, PortDir::In));
  TEST_ASSERT_FALSE(binding_compatible(ChannelKind::AnalogValue, PortDir::Out));
}

// Runs every test of this file.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_calibration_ten);
  RUN_TEST(test_calibration_five);
  RUN_TEST(test_rounding_half_away_from_zero);
  RUN_TEST(test_quantise_edges);
  RUN_TEST(test_scale_direct_and_5000);
  RUN_TEST(test_range_mismatch_rule);
  RUN_TEST(test_ports_and_binding_issue);
  return UNITY_END();
}

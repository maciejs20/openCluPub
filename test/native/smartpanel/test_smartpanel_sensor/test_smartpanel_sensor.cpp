// Tests for the PANELSENSTEMP / PANELSENSLIGHT pure logic (smartpanel_sensor.h/cpp) and the CLU number
// conversions it uses (clu_convert.h): setter / getter conversions with IEEE float vectors, the lSensClass report
// rule (range flag, event 4, threshold, float argument) and the SmartPanel module stage (period, average,
// calibration clamp, module threshold, light clamp).  Vectors: build/spec-smartpanel-objects.md S1-S4.
// Run: bash .claude/skills/openclu-coding/test.sh test_smartpanel_sensor

#include "clu_convert.h"
#include "smartpanel_sensor.h"

#include <unity.h>

#include <cmath>
#include <cstdint>

using smartpanel::SensorCluState;
using smartpanel::SensorEventId;
using smartpanel::SensorModuleState;
using smartpanel::SensorReportPlan;

// Unity hooks: nothing to set up.
void setUp()
{
}

// Unity hooks: nothing to tear down.
void tearDown()
{
}

namespace
{

// Checks that `plan` holds exactly the events `ids` (count `n`).
void expect_events(const SensorReportPlan &plan, const SensorEventId *ids, std::uint8_t n)
{
  TEST_ASSERT_EQUAL_UINT8(n, plan.count);
  for (std::uint8_t i = 0; i < n; ++i)
  {
    TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(ids[i]), static_cast<std::uint8_t>(plan.steps[i].event));
  }
}

// Argument of the OnValueChange step of `plan` (NaN when there is none).
double change_arg(const SensorReportPlan &plan)
{
  for (std::uint8_t i = 0; i < plan.count; ++i)
  {
    if (plan.steps[i].event == SensorEventId::ValueChange)
    {
      return plan.steps[i].arg;
    }
  }
  return std::nan("");
}

// Runs `ticks` module ticks with a constant sample; returns the tick number (1-based) of the first report, or 0.
int first_report_tick(SensorModuleState &m, std::uint16_t sample, std::uint32_t sensitivity, std::uint32_t threshold,
                      int ticks, std::uint16_t &value)
{
  for (int t = 1; t <= ticks; ++t)
  {
    const smartpanel::SensorModuleTick r = smartpanel::sensor_module_tick(m, sample, sensitivity, threshold);
    if (r.report)
    {
      value = r.value;
      return t;
    }
  }
  return 0;
}

} // namespace

// clu_d2iz: truncation toward zero, saturation, NaN -> 0.
void test_d2iz_truncates_and_saturates()
{
  TEST_ASSERT_EQUAL_INT32(1500, smartpanel::clu_d2iz(1500.9));
  TEST_ASSERT_EQUAL_INT32(-5, smartpanel::clu_d2iz(-5.7));
  TEST_ASSERT_EQUAL_INT32(INT32_MAX, smartpanel::clu_d2iz(1e12));
  TEST_ASSERT_EQUAL_INT32(INT32_MIN, smartpanel::clu_d2iz(-1e12));
  TEST_ASSERT_EQUAL_INT32(0, smartpanel::clu_d2iz(std::nan("")));
}

// clu_d2uiz: negative / NaN -> 0, 2^32 and above -> UINT32_MAX.
void test_d2uiz_negative_zero_and_saturates()
{
  TEST_ASSERT_EQUAL_UINT32(7u, smartpanel::clu_d2uiz(7.9));
  TEST_ASSERT_EQUAL_UINT32(0u, smartpanel::clu_d2uiz(-1.0));
  TEST_ASSERT_EQUAL_UINT32(0u, smartpanel::clu_d2uiz(std::nan("")));
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, smartpanel::clu_d2uiz(4294967296.0));
  TEST_ASSERT_EQUAL_UINT32(4294967295u, smartpanel::clu_d2uiz(4294967295.5));
}

// clu_f2u32 / clu_f2s32 follow vcvt (truncating, saturating).
void test_float_conversions()
{
  TEST_ASSERT_EQUAL_UINT32(0u, smartpanel::clu_f2u32(-3.0f));
  TEST_ASSERT_EQUAL_UINT32(12u, smartpanel::clu_f2u32(12.99f));
  TEST_ASSERT_EQUAL_INT32(-33, smartpanel::clu_f2s32(-33.3f));
}

// clu_tenths_to_number rounds through float: 213 -> 21.299999237060547.
void test_tenths_to_number_float_rounding()
{
  TEST_ASSERT_TRUE(smartpanel::clu_tenths_to_number(213u) == 21.299999237060547);
  TEST_ASSERT_TRUE(smartpanel::clu_tenths_to_number(235u) == 23.5);
}

// clu_atoi_u8: a null text reads as 0.
void test_clu_atoi_u8_null()
{
  TEST_ASSERT_EQUAL_UINT8(0u, smartpanel::clu_atoi_u8(nullptr));
}

// clu_atoi_u8: atoi then the low byte; text stops at the first non-digit.
void test_atoi_u8()
{
  TEST_ASSERT_EQUAL_UINT8(5u, smartpanel::clu_atoi_u8("5"));
  TEST_ASSERT_EQUAL_UINT8(1u, smartpanel::clu_atoi_u8("257"));
  TEST_ASSERT_EQUAL_UINT8(0u, smartpanel::clu_atoi_u8("abc"));
  TEST_ASSERT_EQUAL_UINT8(255u, smartpanel::clu_atoi_u8("-1"));
  TEST_ASSERT_EQUAL_UINT8(12u, smartpanel::clu_atoi_u8(" 12x"));
  TEST_ASSERT_EQUAL_UINT8(255u, smartpanel::clu_atoi_u8("99999999999")); // strtol saturation (hipoteza Z-207)
}

// S1: fresh CLU fields give the CLU defaults through the getters.
void test_defaults_like_clu()
{
  const SensorCluState s;
  TEST_ASSERT_TRUE(smartpanel::sensor_tenths_get(s.threshold) == 1.0);
  TEST_ASSERT_EQUAL_UINT32(100u, s.sensitivity);
  TEST_ASSERT_TRUE(smartpanel::sensor_tenths_get(s.min_value) == 0.0);
  TEST_ASSERT_TRUE(smartpanel::sensor_tenths_get(s.max_value) == 6000.0);
  TEST_ASSERT_TRUE(smartpanel::clu_tenths_to_number(s.calib_threshold) == 0.10000000149011612);
  TEST_ASSERT_TRUE(smartpanel::sensor_calibration_get(s.calibration) == 0.0);
  TEST_ASSERT_EQUAL_UINT16(0u, s.height);
  TEST_ASSERT_TRUE(smartpanel::sensor_tenths_get(s.value) == 0.0);
}

// S2: Threshold set uses a float multiply.
void test_threshold_set_float_vectors()
{
  using smartpanel::sensor_tenths_from_set;
  using smartpanel::sensor_tenths_get;
  TEST_ASSERT_TRUE(sensor_tenths_get(sensor_tenths_from_set(0.1)) == 0.10000000149011612);
  TEST_ASSERT_TRUE(sensor_tenths_get(sensor_tenths_from_set(0.7)) == 0.699999988079071);
  TEST_ASSERT_TRUE(sensor_tenths_get(sensor_tenths_from_set(23.45)) == 23.399999618530273);
  TEST_ASSERT_TRUE(sensor_tenths_get(sensor_tenths_from_set(-1.0)) == 0.0);
}

// S2: Sensitivity clamps 100 / 25500 in the CLU order.
void test_sensitivity_set()
{
  TEST_ASSERT_EQUAL_UINT32(100u, smartpanel::sensor_sensitivity_from_set(50));
  TEST_ASSERT_EQUAL_UINT32(25599u, smartpanel::sensor_sensitivity_from_set(25599));
  TEST_ASSERT_EQUAL_UINT32(25500u, smartpanel::sensor_sensitivity_from_set(25600));
  TEST_ASSERT_EQUAL_UINT32(100u, smartpanel::sensor_sensitivity_from_set(-7));
}

// S2: Calibration set (double multiply, clamp) and the module byte.
void test_calibration_set_get_module()
{
  using smartpanel::sensor_calibration_from_set;
  using smartpanel::sensor_calibration_get;
  using smartpanel::sensor_module_calibration;
  const float a = sensor_calibration_from_set(1.55);
  TEST_ASSERT_TRUE(sensor_calibration_get(a) == 1.5499999523162842);
  TEST_ASSERT_EQUAL_INT8(15, sensor_module_calibration(a));
  const float b = sensor_calibration_from_set(12);
  TEST_ASSERT_TRUE(sensor_calibration_get(b) == 10.0);
  TEST_ASSERT_EQUAL_INT8(100, sensor_module_calibration(b));
  const float c = sensor_calibration_from_set(-3.33);
  TEST_ASSERT_TRUE(sensor_calibration_get(c) == -3.3299999237060547);
  TEST_ASSERT_EQUAL_INT8(-33, sensor_module_calibration(c));
  TEST_ASSERT_TRUE(sensor_calibration_get(sensor_calibration_from_set(-50)) == -10.0);
}

// S2: hidden height (u16) and CalibTreshold store-if-nonzero.
void test_height_and_calib_threshold()
{
  TEST_ASSERT_EQUAL_UINT16(65531u, smartpanel::sensor_height_from_set(-5));
  SensorCluState s;
  smartpanel::sensor_set_calib_threshold(s, 0);
  TEST_ASSERT_EQUAL_UINT32(0u, s.calib_threshold);
  smartpanel::sensor_set_calib_threshold(s, 3);
  TEST_ASSERT_EQUAL_UINT32(0u, s.calib_threshold); // stuck at 0 like the CLU
}

// S3: the report sequence of the spec with Threshold 10, Min 0, Max 6000.
void test_clu_report_sequence()
{
  SensorCluState s;
  using E = SensorEventId;
  SensorReportPlan p = smartpanel::sensor_clu_report(s, 0);
  TEST_ASSERT_EQUAL_UINT8(0u, p.count); // same as stored
  p = smartpanel::sensor_clu_report(s, 235);
  const E a[] = {E::ValueChange, E::ValueRise};
  expect_events(p, a, 2);
  TEST_ASSERT_TRUE(change_arg(p) == 23.5);
  TEST_ASSERT_EQUAL_UINT32(235u, s.prev);
  p = smartpanel::sensor_clu_report(s, 240);
  TEST_ASSERT_EQUAL_UINT8(0u, p.count);
  TEST_ASSERT_EQUAL_UINT32(240u, s.value);
  TEST_ASSERT_EQUAL_UINT32(235u, s.prev);
  p = smartpanel::sensor_clu_report(s, 250);
  expect_events(p, a, 2);
  TEST_ASSERT_TRUE(change_arg(p) == 25.0);
  s.max_value = 300;
  p = smartpanel::sensor_clu_report(s, 310);
  const E b[] = {E::OutOfRange, E::ValueChange, E::ValueRise};
  expect_events(p, b, 3);
  TEST_ASSERT_TRUE(change_arg(p) == 31.0);
  p = smartpanel::sensor_clu_report(s, 320);
  expect_events(p, b, 3);
  p = smartpanel::sensor_clu_report(s, 315);
  const E c[] = {E::OutOfRange};
  expect_events(p, c, 1);
  p = smartpanel::sensor_clu_report(s, 290);
  const E d[] = {E::InRange, E::ValueChange, E::ValueLower};
  expect_events(p, d, 3);
  TEST_ASSERT_TRUE(change_arg(p) == 29.0);
  p = smartpanel::sensor_clu_report(s, 290);
  TEST_ASSERT_EQUAL_UINT8(0u, p.count);
  s.min_value = 100;
  p = smartpanel::sensor_clu_report(s, 50);
  const E e[] = {E::OutOfRange, E::ValueChange, E::ValueLower};
  expect_events(p, e, 3);
  TEST_ASSERT_TRUE(change_arg(p) == 5.0);
}

// S3: Threshold 0 raises OnValueChange for every change; a first small report raises nothing but sets Value.
void test_clu_report_threshold_zero_and_first_small()
{
  SensorCluState s;
  s.threshold = 0;
  SensorReportPlan p = smartpanel::sensor_clu_report(s, 1);
  TEST_ASSERT_EQUAL_UINT8(2u, p.count);
  p = smartpanel::sensor_clu_report(s, 2);
  TEST_ASSERT_EQUAL_UINT8(2u, p.count);
  SensorCluState f;
  p = smartpanel::sensor_clu_report(f, 5);
  TEST_ASSERT_EQUAL_UINT8(0u, p.count);
  TEST_ASSERT_TRUE(smartpanel::sensor_tenths_get(f.value) == 0.5);
  SensorCluState g;
  p = smartpanel::sensor_clu_report(g, 213);
  TEST_ASSERT_TRUE(change_arg(p) == 21.299999237060547);
}

// S4: Sensitivity 100 -> a report decision every 3 ticks with the mean of 2 samples.
void test_module_period_100()
{
  SensorModuleState m;
  std::uint16_t v = 0;
  TEST_ASSERT_EQUAL_INT(3, first_report_tick(m, 235, 100, 10, 10, v));
  TEST_ASSERT_EQUAL_UINT16(235u, v);
  // Next period: two samples 235 and 255 -> mean 245, |245 - 235| >= 10 on tick 3.
  smartpanel::sensor_module_tick(m, 235, 100, 10);
  smartpanel::sensor_module_tick(m, 255, 100, 10);
  const smartpanel::SensorModuleTick r = smartpanel::sensor_module_tick(m, 999, 100, 10);
  TEST_ASSERT_TRUE(r.report);
  TEST_ASSERT_EQUAL_UINT16(245u, r.value);
}

// S4: Sensitivity 1000 -> 11 samples, report on tick 12.
void test_module_period_1000()
{
  SensorModuleState m;
  std::uint16_t v = 0;
  TEST_ASSERT_EQUAL_INT(12, first_report_tick(m, 210, 1000, 10, 20, v));
  TEST_ASSERT_EQUAL_UINT16(210u, v);
}

// S4: calibration -30 on 2.0 °C clamps to 0; light 150 % -> 1000.
void test_module_samples_clamp()
{
  TEST_ASSERT_EQUAL_UINT16(0u, smartpanel::sensor_temp_sample(2.0, -30));
  TEST_ASSERT_EQUAL_UINT16(235u, smartpanel::sensor_temp_sample(23.5, 0));
  TEST_ASSERT_EQUAL_UINT16(255u, smartpanel::sensor_temp_sample(23.5, 20));
  TEST_ASSERT_EQUAL_UINT16(1000u, smartpanel::sensor_light_sample(150.0));
  TEST_ASSERT_EQUAL_UINT16(0u, smartpanel::sensor_light_sample(-5.0));
}

// S4: module threshold 10: 23.4 then 23.9 gives no report until the change reaches 1.0.
void test_module_threshold()
{
  SensorModuleState m;
  std::uint16_t v = 0;
  TEST_ASSERT_EQUAL_INT(3, first_report_tick(m, 234, 100, 10, 3, v));
  TEST_ASSERT_EQUAL_INT(0, first_report_tick(m, 239, 100, 10, 9, v));
  TEST_ASSERT_EQUAL_INT(3, first_report_tick(m, 244, 100, 10, 3, v));
  TEST_ASSERT_EQUAL_UINT16(244u, v);
}

// Unity runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_d2iz_truncates_and_saturates);
  RUN_TEST(test_d2uiz_negative_zero_and_saturates);
  RUN_TEST(test_float_conversions);
  RUN_TEST(test_tenths_to_number_float_rounding);
  RUN_TEST(test_atoi_u8);
  RUN_TEST(test_defaults_like_clu);
  RUN_TEST(test_threshold_set_float_vectors);
  RUN_TEST(test_sensitivity_set);
  RUN_TEST(test_calibration_set_get_module);
  RUN_TEST(test_height_and_calib_threshold);
  RUN_TEST(test_clu_report_sequence);
  RUN_TEST(test_clu_report_threshold_zero_and_first_small);
  RUN_TEST(test_module_period_100);
  RUN_TEST(test_module_period_1000);
  RUN_TEST(test_module_samples_clamp);
  RUN_TEST(test_module_threshold);
  RUN_TEST(test_clu_atoi_u8_null);
  return UNITY_END();
}

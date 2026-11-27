// Native tests of module_logic feature_tables.h: every row copied from the OM interface XML matches the generated
// kFw0Obj*Features row of lib/clu/clu_xml_tables field by field (index, name, type, unit, range, get, set), and the
// rows the XML lacks are exactly the hidden class features documented in the header.
// Run: bash .claude/skills/openclu-coding/test.sh modules/test_feature_tables

#include <unity.h>

#include <cstddef>
#include <cstring>
#include <initializer_list>

#include "feature_tables.h"

namespace
{

namespace gen = grenton::gen;
namespace tb = module_logic::tables;

// Equal texts, both null counted as equal.
bool same_text(const char *a, const char *b)
{
  if (a == nullptr || b == nullptr)
  {
    return a == b;
  }
  return std::strcmp(a, b) == 0;
}

// The row of `index` in a table, or nullptr.
const gen::XmlFeature *find_row(const gen::XmlFeature *rows, std::size_t n, int index)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    if (rows[i].index == index)
    {
      return &rows[i];
    }
  }
  return nullptr;
}

// Asserts that every XML row has an identical copy and that the remaining copied rows are exactly `extras`.
void check_table(const gen::XmlFeature *copy, std::size_t copy_n, const gen::XmlFeature *xml, std::size_t xml_n,
                 std::initializer_list<int> extras)
{
  for (std::size_t i = 0; i < xml_n; ++i)
  {
    const gen::XmlFeature &x = xml[i];
    const gen::XmlFeature *c = find_row(copy, copy_n, x.index);
    TEST_ASSERT_NOT_NULL_MESSAGE(c, x.name);
    TEST_ASSERT_TRUE_MESSAGE(same_text(c->name, x.name), x.name);
    TEST_ASSERT_TRUE_MESSAGE(same_text(c->value_type, x.value_type), x.name);
    TEST_ASSERT_TRUE_MESSAGE(same_text(c->unit, x.unit), x.name);
    TEST_ASSERT_TRUE_MESSAGE(same_text(c->range, x.range), x.name);
    TEST_ASSERT_EQUAL_MESSAGE(x.can_get, c->can_get, x.name);
    TEST_ASSERT_EQUAL_MESSAGE(x.can_set, c->can_set, x.name);
  }
  TEST_ASSERT_EQUAL(xml_n + extras.size(), copy_n);
  for (const int e : extras)
  {
    TEST_ASSERT_NOT_NULL(find_row(copy, copy_n, e));
    TEST_ASSERT_NULL(find_row(xml, xml_n, e));
  }
}

} // namespace

// Unity hooks (no shared state).
void setUp() {}
void tearDown() {}

// DOUT: IO8 XML rows plus hidden 3, 4, 5, 7, 8.
void test_dout_rows_match_xml()
{
  check_table(tb::kDoutFeatures, tb::kDoutFeatureCount, tb::xml_io8::kFw0Obj0Features,
              tb::xml_io8::kFw0Obj0FeaturesCount, {3, 4, 5, 7, 8});
}

// DIN: IO8 XML rows plus hidden 7 InputType.
void test_din_rows_match_xml()
{
  check_table(tb::kDinFeatures, tb::kDinFeatureCount, tb::xml_io8::kFw0Obj1Features,
              tb::xml_io8::kFw0Obj1FeaturesCount, {7});
}

// DIN of DIGITAL_INPUT_MINI_FM: the same table against the MINI XML rows.
void test_mini_din_rows_match_xml()
{
  check_table(tb::kDinFeatures, tb::kDinFeatureCount, tb::xml_mini::kFw0Obj0Features,
              tb::xml_mini::kFw0Obj0FeaturesCount, {7});
}

// AnalogIN: ANALOG_DIN XML rows plus hidden 7, 8.
void test_ain_rows_match_xml()
{
  check_table(tb::kAinFeatures, tb::kAinFeatureCount, tb::xml_ana::kFw0Obj1Features,
              tb::xml_ana::kFw0Obj1FeaturesCount, {7, 8});
}

// AnalogOUT: ANALOG_DIN XML rows plus hidden 6, 7.
void test_aout_rows_match_xml()
{
  check_table(tb::kAoutFeatures, tb::kAoutFeatureCount, tb::xml_ana::kFw0Obj0Features,
              tb::xml_ana::kFw0Obj0FeaturesCount, {6, 7});
}

// IO8 PowerSupplyVoltage: XML rows plus hidden 2, 4, 7, 8.
void test_io8_voltage_rows_match_xml()
{
  check_table(tb::kIo8VoltageFeatures, tb::kIo8VoltageFeatureCount, tb::xml_io8::kFw0Obj2Features,
              tb::xml_io8::kFw0Obj2FeaturesCount, {2, 4, 7, 8});
}

// MINI PowerSupplyVoltage: XML rows plus hidden 2, 4, 7, 8.
void test_mini_voltage_rows_match_xml()
{
  check_table(tb::kMiniVoltageFeatures, tb::kMiniVoltageFeatureCount, tb::xml_mini::kFw0Obj1Features,
              tb::xml_mini::kFw0Obj1FeaturesCount, {2, 4, 7, 8});
}

// Module object: no XML (D-16 exception); the one row is Connected, index 0, read-only.
void test_module_row_has_no_xml()
{
  TEST_ASSERT_EQUAL(1u, tb::kModuleFeatureCount);
  TEST_ASSERT_EQUAL(0, tb::kModuleFeatures[0].index);
  TEST_ASSERT_EQUAL_STRING("Connected", tb::kModuleFeatures[0].name);
  TEST_ASSERT_TRUE(tb::kModuleFeatures[0].can_get);
  TEST_ASSERT_FALSE(tb::kModuleFeatures[0].can_set);
}

// Runs the feature table tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_dout_rows_match_xml);
  RUN_TEST(test_din_rows_match_xml);
  RUN_TEST(test_mini_din_rows_match_xml);
  RUN_TEST(test_ain_rows_match_xml);
  RUN_TEST(test_aout_rows_match_xml);
  RUN_TEST(test_io8_voltage_rows_match_xml);
  RUN_TEST(test_mini_voltage_rows_match_xml);
  RUN_TEST(test_module_row_has_no_xml);
  return UNITY_END();
}

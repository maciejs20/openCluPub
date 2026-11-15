// Tests for the committed open SmartPanel icon set (lib/smartpanel/smartpanel_oled/src/panel_icons.h, Z-529).
// Covers: every one of the 138 SmartPanel icon names exists with its original size and has lit pixels;
// the on/off icon pairs differ; unknown and null names are not found.
//
// No hardware, OS or network dependencies.
// Run: bash .claude/skills/openclu-coding/test.sh test_smartpanel_icons

#include "panel_icons.h"

#include <unity.h>

#include <cstdint>
#include <cstring>

namespace
{

// One expected icon: name and original SmartPanel 7.0.6 size.
struct Expected
{
  const char *name;
  std::uint8_t width;
  std::uint8_t height;
};

// The 138 names and sizes of the original SmartPanel icon set.
constexpr Expected kExpected[] = {
  {"a1", 12, 12}, {"a2", 12, 12}, {"ac1", 12, 12}, {"ac2", 12, 12}, {"acm", 23, 14}, {"ah1", 11, 11},
  {"ah2", 11, 11}, {"aircold", 64, 32}, {"airwarm", 64, 32}, {"airwmcd", 64, 32}, {"alarm", 64, 32},
  {"alarmgo", 64, 32}, {"alarmset", 64, 32}, {"arrdown", 64, 32}, {"arrdowns", 16, 16}, {"arrlefts", 16, 16},
  {"arrodown", 64, 32}, {"arroleft", 64, 32}, {"arrorigh", 64, 32}, {"arroup", 64, 32}, {"arrright", 16, 16},
  {"arrup", 64, 32}, {"arrups", 16, 16}, {"arrupsm", 16, 16}, {"automat", 64, 32}, {"autot", 40, 32},
  {"back", 64, 32}, {"bar1", 12, 12}, {"bar2", 12, 12}, {"bar3", 12, 12}, {"bar4", 12, 12},
  {"brekfast", 64, 32}, {"brektime", 64, 32}, {"chektime", 64, 32}, {"cold", 64, 32}, {"concierg", 64, 32},
  {"dontdist", 64, 32}, {"doorbel", 64, 32}, {"down", 123, 64}, {"drink1", 64, 32}, {"drink2", 64, 32},
  {"economic", 64, 32}, {"elevato1", 64, 32}, {"elevato2", 64, 32}, {"fan", 64, 32}, {"fan0s", 48, 16},
  {"fan1", 64, 32}, {"fan1s", 48, 16}, {"fan2", 64, 32}, {"fan2s", 48, 16}, {"fan3", 28, 26}, {"fan3s", 48, 16},
  {"fan4", 28, 26}, {"fanautos", 48, 16}, {"fire", 64, 32}, {"grclosed", 64, 32}, {"gropen", 64, 32},
  {"gtclosed", 64, 32}, {"gtopen", 64, 32}, {"gym", 64, 32}, {"heart", 19, 18}, {"heatoff", 64, 32},
  {"heaton", 64, 32}, {"lamp1off", 64, 32}, {"lamp1on", 64, 32}, {"lamp2off", 64, 32}, {"lamp2on", 64, 32},
  {"lamp3off", 64, 32}, {"lamp3on", 64, 32}, {"laundry", 64, 32}, {"led_off", 64, 32}, {"led_on", 64, 32},
  {"left", 128, 64}, {"locked", 64, 32}, {"longp", 43, 26}, {"luggtrol", 64, 32}, {"menu", 128, 64},
  {"minminus", 16, 16}, {"minus", 64, 32}, {"movies", 64, 32}, {"moviet", 64, 32}, {"music", 64, 32},
  {"next", 64, 32}, {"onoff", 64, 32}, {"path_s", 64, 32}, {"pause", 64, 32}, {"play", 64, 32}, {"plus", 64, 32},
  {"presence", 64, 32}, {"previous", 64, 32}, {"right", 128, 64}, {"roll1", 64, 32}, {"roll2", 64, 32},
  {"rollc", 64, 32}, {"rollcin", 64, 32}, {"rollcout", 64, 32}, {"rolldown", 64, 32}, {"rollmid", 64, 32},
  {"rollo", 64, 32}, {"rolloin", 64, 32}, {"rolloout", 64, 32}, {"rollup", 64, 32}, {"rwinc", 64, 32},
  {"rwinop", 64, 32}, {"safe", 64, 32}, {"sauna", 64, 32}, {"sauna2", 64, 32}, {"sday", 64, 32},
  {"sdefault", 64, 32}, {"servclea", 64, 32}, {"servlaun", 64, 32}, {"shclosed", 64, 32}, {"shgroup", 64, 32},
  {"shopen", 64, 32}, {"sleep", 64, 32}, {"smile", 64, 32}, {"smood", 64, 32}, {"smovie", 64, 32},
  {"snight", 64, 32}, {"socket", 64, 32}, {"sparty", 64, 32}, {"sproff", 64, 32}, {"spron", 64, 32},
  {"stoppaus", 64, 32}, {"sun", 64, 32}, {"taxi", 64, 32}, {"temp", 64, 32}, {"tempcold", 64, 32},
  {"tempt", 12, 16}, {"tempwarm", 64, 32}, {"unlocked", 64, 32}, {"up", 128, 64}, {"warning", 64, 32},
  {"water", 64, 32}, {"winclose", 64, 32}, {"wind", 64, 32}, {"wingroup", 64, 32}, {"winopen", 64, 32},
};

// On/off (closed/open) pairs whose bitmaps must differ.
constexpr const char *kPairs[][2] = {
  {"lamp1on", "lamp1off"}, {"lamp2on", "lamp2off"}, {"lamp3on", "lamp3off"}, {"led_on", "led_off"},
  {"heaton", "heatoff"}, {"spron", "sproff"}, {"locked", "unlocked"}, {"grclosed", "gropen"},
  {"gtclosed", "gtopen"}, {"shclosed", "shopen"}, {"winclose", "winopen"}, {"rwinc", "rwinop"},
};

// Returns the number of lit pixels in `bmp` (padding bits after the width are not counted).
int lit_pixels(const smartpanel_oled::IconBitmap &bmp)
{
  int count = 0;
  for (int y = 0; y < bmp.height; ++y)
  {
    for (int x = 0; x < bmp.width; ++x)
    {
      if ((bmp.data[y * bmp.bpr + x / 8] >> (7 - x % 8)) & 1)
      {
        ++count;
      }
    }
  }
  return count;
}

} // namespace

// Unity framework: called before each test.
void setUp() {}

// Unity framework: called after each test.
void tearDown() {}

// The expected list itself has exactly 138 names.
void test_expected_count_is_138()
{
  TEST_ASSERT_EQUAL(138, static_cast<int>(sizeof(kExpected) / sizeof(kExpected[0])));
  TEST_ASSERT_EQUAL(138, static_cast<int>(sizeof(smartpanel_oled::kPanelIconEntries) /
                                          sizeof(smartpanel_oled::kPanelIconEntries[0])));
}

// Every name is found with its original width, height, bytes per row, and at least one lit pixel.
void test_every_icon_has_original_size_and_ink()
{
  const smartpanel_oled::PanelIconTable table;
  for (const Expected &e : kExpected)
  {
    smartpanel_oled::IconBitmap bmp{};
    TEST_ASSERT_TRUE_MESSAGE(table.find(e.name, bmp), e.name);
    TEST_ASSERT_EQUAL_MESSAGE(e.width, bmp.width, e.name);
    TEST_ASSERT_EQUAL_MESSAGE(e.height, bmp.height, e.name);
    TEST_ASSERT_EQUAL_MESSAGE((e.width + 7) / 8, bmp.bpr, e.name);
    TEST_ASSERT_TRUE_MESSAGE(lit_pixels(bmp) > 0, e.name);
  }
}

// Each on/off pair has two different bitmaps of the same size.
void test_on_off_pairs_differ()
{
  const smartpanel_oled::PanelIconTable table;
  for (const auto &pair : kPairs)
  {
    smartpanel_oled::IconBitmap on{};
    smartpanel_oled::IconBitmap off{};
    TEST_ASSERT_TRUE_MESSAGE(table.find(pair[0], on), pair[0]);
    TEST_ASSERT_TRUE_MESSAGE(table.find(pair[1], off), pair[1]);
    TEST_ASSERT_EQUAL(on.height * on.bpr, off.height * off.bpr);
    TEST_ASSERT_TRUE_MESSAGE(std::memcmp(on.data, off.data, on.height * on.bpr) != 0, pair[0]);
  }
}

// Unknown, empty and null names are not found.
void test_unknown_name_not_found()
{
  const smartpanel_oled::PanelIconTable table;
  smartpanel_oled::IconBitmap bmp{};
  TEST_ASSERT_FALSE(table.find("nosuchicon", bmp));
  TEST_ASSERT_FALSE(table.find("", bmp));
  TEST_ASSERT_FALSE(table.find(nullptr, bmp));
}

// Unity entry point: runs all icon tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_expected_count_is_138);
  RUN_TEST(test_every_icon_has_original_size_and_ink);
  RUN_TEST(test_on_off_pairs_differ);
  RUN_TEST(test_unknown_name_not_found);
  return UNITY_END();
}

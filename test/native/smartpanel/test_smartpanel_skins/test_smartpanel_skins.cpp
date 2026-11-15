// Tests for smartpanel_skins library (lib/smartpanel/smartpanel_skins/).
// Covers: skin table completeness, skin_for_id() look-up, default fallback,
// plain-colour skins have no image_id, image skins have an image_id, separator look per skin.
//
// No hardware, OS or network dependencies.
// Run: bash .claude/skills/openclu-coding/test.sh test_smartpanel_skins

#include "smartpanel_skins.h"

#include <unity.h>

#include <cstring>

// Unity framework: called before each test.
void setUp() {}

// Unity framework: called after each test.
void tearDown() {}

// Table has exactly kSkinCount entries (7) and they are sorted by id.
void test_skin_table_sorted()
{
  for (int i = 1; i < smartpanel_skins::kSkinCount; ++i)
  {
    TEST_ASSERT_TRUE_MESSAGE(
        std::strcmp(smartpanel_skins::kSkins[i - 1].id, smartpanel_skins::kSkins[i].id) < 0,
        "kSkins must be sorted by id");
  }
}

// Every skin has a non-empty id and display_name.
void test_skin_table_non_empty_fields()
{
  for (int i = 0; i < smartpanel_skins::kSkinCount; ++i)
  {
    TEST_ASSERT_NOT_NULL_MESSAGE(smartpanel_skins::kSkins[i].id, "id must not be null");
    TEST_ASSERT_NOT_NULL_MESSAGE(smartpanel_skins::kSkins[i].display_name, "display_name must not be null");
    TEST_ASSERT_MESSAGE(smartpanel_skins::kSkins[i].id[0] != '\0', "id must not be empty");
    TEST_ASSERT_MESSAGE(smartpanel_skins::kSkins[i].display_name[0] != '\0', "display_name must not be empty");
  }
}

// Default skin (index kDefaultSkinIndex) must be "leather".
void test_default_skin_is_leather()
{
  TEST_ASSERT_EQUAL_STRING("leather", smartpanel_skins::kSkins[smartpanel_skins::kDefaultSkinIndex].id);
}

// skin_for_id(nullptr) → default (leather).
void test_skin_for_id_null_returns_default()
{
  const smartpanel_skins::SkinSpec *s = smartpanel_skins::skin_for_id(nullptr);
  TEST_ASSERT_NOT_NULL(s);
  TEST_ASSERT_EQUAL_STRING("leather", s->id);
}

// skin_for_id("") → default (leather).
void test_skin_for_id_empty_returns_default()
{
  const smartpanel_skins::SkinSpec *s = smartpanel_skins::skin_for_id("");
  TEST_ASSERT_NOT_NULL(s);
  TEST_ASSERT_EQUAL_STRING("leather", s->id);
}

// skin_for_id("unknown") → default (leather).
void test_skin_for_id_unknown_returns_default()
{
  const smartpanel_skins::SkinSpec *s = smartpanel_skins::skin_for_id("unknown-skin-id");
  TEST_ASSERT_NOT_NULL(s);
  TEST_ASSERT_EQUAL_STRING("leather", s->id);
}

// skin_for_id("leather") → the leather entry.
void test_skin_for_id_leather()
{
  const smartpanel_skins::SkinSpec *s = smartpanel_skins::skin_for_id("leather");
  TEST_ASSERT_NOT_NULL(s);
  TEST_ASSERT_EQUAL_STRING("leather", s->id);
  TEST_ASSERT_NOT_NULL(s->image_id);  // leather has an image background
}

// skin_for_id("dark-wood") → the dark-wood entry.
void test_skin_for_id_dark_wood()
{
  const smartpanel_skins::SkinSpec *s = smartpanel_skins::skin_for_id("dark-wood");
  TEST_ASSERT_NOT_NULL(s);
  TEST_ASSERT_EQUAL_STRING("dark-wood", s->id);
  TEST_ASSERT_NOT_NULL(s->image_id);
}

// skin_for_id("light-wood") (removed in 0.3.3) → the default (leather).
void test_skin_for_id_light_wood_falls_back()
{
  const smartpanel_skins::SkinSpec *s = smartpanel_skins::skin_for_id("light-wood");
  TEST_ASSERT_NOT_NULL(s);
  TEST_ASSERT_EQUAL_STRING("leather", s->id);
}

// The new image skins of 0.3.3 (carbon, concrete, titanium) are found and have an image named like the id.
void test_skin_for_id_new_image_skins()
{
  const char *ids[] = { "carbon", "concrete", "titanium" };
  for (const char *id : ids)
  {
    const smartpanel_skins::SkinSpec *s = smartpanel_skins::skin_for_id(id);
    TEST_ASSERT_NOT_NULL(s);
    TEST_ASSERT_EQUAL_STRING(id, s->id);
    TEST_ASSERT_NOT_NULL(s->image_id);
    TEST_ASSERT_EQUAL_STRING(id, s->image_id);
  }
}

// Black skin: no image (plain colour), bg_color is 0x000000.
void test_skin_black_is_plain_colour()
{
  const smartpanel_skins::SkinSpec *s = smartpanel_skins::skin_for_id("black");
  TEST_ASSERT_NOT_NULL(s);
  TEST_ASSERT_EQUAL_STRING("black", s->id);
  TEST_ASSERT_NULL(s->image_id);            // plain colour: no image
  TEST_ASSERT_EQUAL_UINT32(0x000000u, s->bg_color);
}

// White skin: no image (plain colour), bg_color is 0xffffff.
void test_skin_white_is_plain_colour()
{
  const smartpanel_skins::SkinSpec *s = smartpanel_skins::skin_for_id("white");
  TEST_ASSERT_NOT_NULL(s);
  TEST_ASSERT_EQUAL_STRING("white", s->id);
  TEST_ASSERT_NULL(s->image_id);            // plain colour: no image
  TEST_ASSERT_EQUAL_UINT32(0xffffffu, s->bg_color);
}

// All 7 skins are findable by name and the table holds exactly these ids, in this order.
void test_all_skins_findable()
{
  const char *ids[] = { "black", "carbon", "concrete", "dark-wood", "leather", "titanium", "white" };
  TEST_ASSERT_EQUAL_INT(7, smartpanel_skins::kSkinCount);
  for (int i = 0; i < 7; ++i)
  {
    const smartpanel_skins::SkinSpec *s = smartpanel_skins::skin_for_id(ids[i]);
    TEST_ASSERT_NOT_NULL(s);
    TEST_ASSERT_EQUAL_STRING(ids[i], s->id);
    TEST_ASSERT_EQUAL_STRING(ids[i], smartpanel_skins::kSkins[i].id);
  }
}

// Separators (operator 2026-10-16): every skin has a 2 px centre line and 3 px of shade per side (8 px in total,
// inside the requested 6..8 px) with a visible, partly transparent shade.
void test_separator_width_every_skin()
{
  for (int i = 0; i < smartpanel_skins::kSkinCount; ++i)
  {
    const smartpanel_skins::SkinSpec &s = smartpanel_skins::kSkins[i];
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(2, s.sep_line_w, s.id);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(3, s.sep_shade_w, s.id);
    const int total = s.sep_line_w + 2 * s.sep_shade_w;
    TEST_ASSERT_TRUE_MESSAGE(total >= 6 && total <= 8, s.id);
    TEST_ASSERT_TRUE_MESSAGE(s.sep_shade_opa > 0 && s.sep_shade_opa < 255, s.id);
  }
}

// Image skins share the dark groove with a black shade at 128/255; black and white have their own colours.
void test_separator_colours()
{
  const char *photo[] = { "carbon", "concrete", "dark-wood", "leather", "titanium" };
  for (const char *id : photo)
  {
    const smartpanel_skins::SkinSpec *s = smartpanel_skins::skin_for_id(id);
    TEST_ASSERT_EQUAL_HEX32(0x0b0806u, s->separator);
    TEST_ASSERT_EQUAL_HEX32(0x000000u, s->sep_shade);
    TEST_ASSERT_EQUAL_UINT8(128, s->sep_shade_opa);
  }
  const smartpanel_skins::SkinSpec *black = smartpanel_skins::skin_for_id("black");
  TEST_ASSERT_EQUAL_HEX32(0x262626u, black->separator);
  TEST_ASSERT_EQUAL_HEX32(0x303030u, black->sep_shade);
  TEST_ASSERT_EQUAL_UINT8(96, black->sep_shade_opa);
  const smartpanel_skins::SkinSpec *white = smartpanel_skins::skin_for_id("white");
  TEST_ASSERT_EQUAL_HEX32(0xb4b4b4u, white->separator);
  TEST_ASSERT_EQUAL_HEX32(0x000000u, white->sep_shade);
  TEST_ASSERT_EQUAL_UINT8(40, white->sep_shade_opa);
}

// ===========================================================================
// Main
// ===========================================================================
int main(int /*argc*/, char ** /*argv*/)
{
  UNITY_BEGIN();

  RUN_TEST(test_skin_table_sorted);
  RUN_TEST(test_skin_table_non_empty_fields);
  RUN_TEST(test_default_skin_is_leather);
  RUN_TEST(test_skin_for_id_null_returns_default);
  RUN_TEST(test_skin_for_id_empty_returns_default);
  RUN_TEST(test_skin_for_id_unknown_returns_default);
  RUN_TEST(test_skin_for_id_leather);
  RUN_TEST(test_skin_for_id_dark_wood);
  RUN_TEST(test_skin_for_id_light_wood_falls_back);
  RUN_TEST(test_skin_for_id_new_image_skins);
  RUN_TEST(test_skin_black_is_plain_colour);
  RUN_TEST(test_skin_white_is_plain_colour);
  RUN_TEST(test_all_skins_findable);
  RUN_TEST(test_separator_width_every_skin);
  RUN_TEST(test_separator_colours);

  return UNITY_END();
}

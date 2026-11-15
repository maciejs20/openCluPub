#pragma once

// Panel skin definitions: id, display name, background image id or plain colour,
// OLED frame colour, LED-off colour, location-LED colour.
//
// Skins are read-only data (no allocation); look-up by string id is O(n)
// over the small kSkinCount table.
//
// Available skins: carbon, concrete, dark-wood, leather, titanium (image backgrounds made by
//                  scripts/gen/skin_textures.py: carbon is a procedural weave, the others come from CC0 photo
//                  textures), black, white (plain colour backgrounds).
//
// Default skin: leather (an unknown id, e.g. "light-wood" removed in 0.3.3, falls back to it).
//
// Background images are entries "skin/<image_id>" of the assets flash partition (assets/gen/skin_<id>.jpg from
// scripts/gen/smartpanel_skins.py, packed by scripts/build/build_assets.py, D-47); plain-colour skins use
// image_id == nullptr.
//
// Separators: every skin carries its own centre line and side shade (dark on the image skins, a soft grey on black
// and white); smartpanel_ui::separator_bands() lays them out.
//
// Colour encoding: packed 0xRRGGBB (24-bit RGB) for all colour fields.
// Used by the SmartPanel UI layer; LVGL takes lv_color_t separately.
//
// Thread safety: all functions are read-only; callable from any task.

#include <cstddef>
#include <cstdint>

namespace smartpanel_skins
{

// Packed RGB colour: 0xRRGGBB.
using Color24 = std::uint32_t;

// Descriptor of one skin.
struct SkinSpec
{
  const char *id;           // unique string id, lower-case with dashes (e.g. "dark-wood")
  const char *display_name; // Polish display name for the UI (e.g. "Ciemne drewno")
  const char *image_id;     // asset entry "skin/<image_id>"; nullptr for plain colour
  Color24     bg_color;     // background fill colour (image_id == nullptr, or its image is not in the assets)
  Color24     oled_frame;   // colour of the frame drawn around the OLED display
  Color24     led_off;      // colour of a button LED when it is off (dim glow)
  Color24     led_location; // colour of the location LED when on (dim white/grey, Z-120 hypothesis)
  Color24     led_green;    // bright green colour (Z-120 hypothesis)
  Color24     led_red;      // bright red colour (Z-120 hypothesis)
  Color24     led_press;    // press flash, brighter than led_green (operator 2026-10-12, hypothesis Z-139)
  Color24     separator;    // separator centre line colour (Z-120 hypothesis)
  // Separator look (operator 2026-10-16: wider fields between the buttons, slightly shaded on both sides):
  // centre line `sep_line_w` px, then on each side `sep_shade_w` px of `sep_shade` fading from `sep_shade_opa`
  // (0..255) at the line to transparent.
  std::uint8_t sep_line_w;
  std::uint8_t sep_shade_w;
  Color24      sep_shade;
  std::uint8_t sep_shade_opa;
};

// Total number of built-in skins.
constexpr int kSkinCount = 7;

// The built-in skin table (defined in smartpanel_skins.cpp).
// Sorted alphabetically by id.
extern const SkinSpec kSkins[kSkinCount];

// Returns a pointer to the SkinSpec for `id`, or the default (leather) when
// `id` is nullptr, empty, or not found.
// Does not allocate; O(n) scan over kSkinCount entries.
const SkinSpec *skin_for_id(const char *id);

// Index of the default skin (leather) in kSkins.
constexpr int kDefaultSkinIndex = 4; // "leather" in alphabetical order

} // namespace smartpanel_skins

// Panel skin definitions table and look-up.
//
// Skin colour values for the image-based skins (carbon, concrete, dark-wood, leather, titanium)
// are sampled from the product photo (docs/firmware/smartpanel-zdjecie.png, 2026-10-11).
// The images themselves are CC0 photo textures (assets/skins/<id>/LICENSE-CC0.txt) and, for carbon, a procedural
// weave (assets/skins/carbon/ORIGIN.txt). No text is drawn on
// the skin: the OLED content sits on the black OLED area inside its frame, so the photo frame, LED and
// separator colours fit every image skin, light (concrete, titanium) and dark alike.
// The photo shows a dark-grey device body; OLED frame dark grey, LED-off very dim,
// location LED white.  Exact values are a hypothesis until confirmed by the operator.
//
// Black and White skins use plain fill colours; their frame/LED colours also
// follow the photo as a starting hypothesis (Z-120: confirm colours with operator).
//
// Thread safety: read-only; callable from any task.

#include "smartpanel_skins.h"

#include <cstring>

namespace smartpanel_skins
{

// Skin colour palette constants.
// Source: product photo analysis (hypothesis, Z-120).
// OLED frame: dark grey visible around the 128×64 OLED module.
// LED-off: nearly black – the LED glow at minimum brightness.
// LED-on: white – location LEDs at full brightness per the photo.
namespace col
{
  // Image-based skin shared colours (sampled from the photo, hypothesis Z-120).
  constexpr Color24 kOledFramePhoto  = 0x2a2d2bu; // dark grey from photo edge area
  constexpr Color24 kLedOffPhoto     = 0x0d0e0eu; // near-black LED-off glow
  // Location LED: dim green (hypothesis Z-140, operator checks on the device).
  // 0x007000: green channel 0x70 = 50% of led_green (0xe0). Replaces 0x003800 (~22%).
  constexpr Color24 kLedLocPhoto     = 0x007000u; // dim green, ~50% of led_green
  // Press flash for every skin: full green, so it stands out from led_green (0xe0) and the dim location
  // glow (0x70); a 0xe0 flash over 0x70 was not noticed on the device (operator 2026-10-12, Z-139).
  constexpr Color24 kLedPress        = 0x00ff00u;
  constexpr Color24 kLedGreenPhoto   = 0x00e000u; // bright green
  constexpr Color24 kLedRedPhoto     = 0xe00000u; // bright red
  constexpr Color24 kSeparatorPhoto  = 0x0b0806u; // dark gap groove drawn over the open textures (no gap in them)
  // Separator geometry and side shade (operator 2026-10-16: wider, slightly shaded on both sides; values chosen on
  // the preview sheet of scripts/gen/skin_textures.py, which reads them from here). Total width 2 + 2 x 3 = 8 px.
  constexpr std::uint8_t kSepLineW   = 2;   // centre line, every skin
  constexpr std::uint8_t kSepShadeW  = 3;   // visible shade per side, every skin
  constexpr Color24 kSepShadePhoto   = 0x000000u; // image skins: black shade over the texture
  constexpr std::uint8_t kSepShadeOpaPhoto = 128; // ~50 % at the line

  // Black skin colours.
  constexpr Color24 kBlackBg         = 0x000000;  // solid black background
  constexpr Color24 kBlackFrame      = 0x2a2d2bu; // same frame as photo
  constexpr Color24 kBlackLedOff     = 0x0d0e0eu;
  // Location LED: dim green (hypothesis Z-140).
  constexpr Color24 kBlackLedLoc     = 0x007000u; // dim green, ~50% of led_green
  constexpr Color24 kBlackLedGreen   = 0x00e000u;
  constexpr Color24 kBlackLedRed     = 0xe00000u;
  constexpr Color24 kBlackSeparator  = 0x262626u; // dark grey centre line (visible on black, not loud)
  constexpr Color24 kBlackSepShade   = 0x303030u; // grey glow on both sides (a dark shade would not show on black)
  constexpr std::uint8_t kBlackSepShadeOpa = 96;

  // White skin colours.
  constexpr Color24 kWhiteBg         = 0xffffff;  // solid white background
  constexpr Color24 kWhiteFrame      = 0x2a2d2bu; // same frame as Black (photo values, Z-120)
  constexpr Color24 kWhiteLedOff     = 0x0d0e0eu; // same LED-off as Black (Z-120)
  // Location LED: dim green (hypothesis Z-140).
  constexpr Color24 kWhiteLedLoc     = 0x007000u; // dim green, ~50% of led_green
  constexpr Color24 kWhiteLedGreen   = 0x00e000u;
  constexpr Color24 kWhiteLedRed     = 0xe00000u;
  constexpr Color24 kWhiteSeparator  = 0xb4b4b4u; // grey centre line
  constexpr Color24 kWhiteSepShade   = 0x000000u; // faint dark shade on both sides
  constexpr std::uint8_t kWhiteSepShadeOpa = 40;
} // namespace col

// Built-in skins – sorted alphabetically by id.
// kDefaultSkinIndex (4) must point at "leather".
const SkinSpec kSkins[kSkinCount] = {
  {
    "black",
    "Czarny",
    nullptr,             // plain colour – no image
    col::kBlackBg,
    col::kBlackFrame,
    col::kBlackLedOff,
    col::kBlackLedLoc,
    col::kBlackLedGreen,
    col::kBlackLedRed,
    col::kLedPress,
    col::kBlackSeparator,
    col::kSepLineW,
    col::kSepShadeW,
    col::kBlackSepShade,
    col::kBlackSepShadeOpa,
  },
  {
    "carbon",
    "Włókno węglowe",
    "carbon",
    0x000000,
    col::kOledFramePhoto,
    col::kLedOffPhoto,
    col::kLedLocPhoto,
    col::kLedGreenPhoto,
    col::kLedRedPhoto,
    col::kLedPress,
    col::kSeparatorPhoto,
    col::kSepLineW,
    col::kSepShadeW,
    col::kSepShadePhoto,
    col::kSepShadeOpaPhoto,
  },
  {
    "concrete",
    "Beton",
    "concrete",
    0x000000,
    col::kOledFramePhoto,
    col::kLedOffPhoto,
    col::kLedLocPhoto,
    col::kLedGreenPhoto,
    col::kLedRedPhoto,
    col::kLedPress,
    col::kSeparatorPhoto,
    col::kSepLineW,
    col::kSepShadeW,
    col::kSepShadePhoto,
    col::kSepShadeOpaPhoto,
  },
  {
    "dark-wood",
    "Ciemne drewno",
    "dark-wood",         // asset entry "skin/<image_id>" (D-47)
    0x000000,            // bg_color only when the image is not in the assets
    col::kOledFramePhoto,
    col::kLedOffPhoto,
    col::kLedLocPhoto,
    col::kLedGreenPhoto,
    col::kLedRedPhoto,
    col::kLedPress,
    col::kSeparatorPhoto,
    col::kSepLineW,
    col::kSepShadeW,
    col::kSepShadePhoto,
    col::kSepShadeOpaPhoto,
  },
  {
    "leather",           // DEFAULT – kDefaultSkinIndex = 4
    "Skóra",
    "leather",
    0x000000,
    col::kOledFramePhoto,
    col::kLedOffPhoto,
    col::kLedLocPhoto,
    col::kLedGreenPhoto,
    col::kLedRedPhoto,
    col::kLedPress,
    col::kSeparatorPhoto,
    col::kSepLineW,
    col::kSepShadeW,
    col::kSepShadePhoto,
    col::kSepShadeOpaPhoto,
  },
  {
    "titanium",
    "Tytan",
    "titanium",
    0x000000,
    col::kOledFramePhoto,
    col::kLedOffPhoto,
    col::kLedLocPhoto,
    col::kLedGreenPhoto,
    col::kLedRedPhoto,
    col::kLedPress,
    col::kSeparatorPhoto,
    col::kSepLineW,
    col::kSepShadeW,
    col::kSepShadePhoto,
    col::kSepShadeOpaPhoto,
  },
  {
    "white",
    "Biały",
    nullptr,             // plain colour – no image
    col::kWhiteBg,
    col::kWhiteFrame,
    col::kWhiteLedOff,
    col::kWhiteLedLoc,
    col::kWhiteLedGreen,
    col::kWhiteLedRed,
    col::kLedPress,
    col::kWhiteSeparator,
    col::kSepLineW,
    col::kSepShadeW,
    col::kWhiteSepShade,
    col::kWhiteSepShadeOpa,
  },
};

// Returns the SkinSpec for `id`, or &kSkins[kDefaultSkinIndex] (leather) on miss.
// O(n) linear scan over the small kSkinCount table.
const SkinSpec *skin_for_id(const char *id)
{
  if (id == nullptr || *id == '\0')
  {
    return &kSkins[kDefaultSkinIndex];
  }
  for (int i = 0; i < kSkinCount; ++i)
  {
    if (std::strcmp(id, kSkins[i].id) == 0)
    {
      return &kSkins[i];
    }
  }
  // Unknown id: return the default skin.
  return &kSkins[kDefaultSkinIndex];
}

} // namespace smartpanel_skins

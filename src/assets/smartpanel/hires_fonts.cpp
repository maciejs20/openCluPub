// Hi-res OLED fonts from the asset partition (hires_fonts.h): looks up "font/hires1".."font/hires3" and hands
// each blob to smartpanel_oled::set_hires_font_data(), which accepts only the size generated with the glyph
// descriptors of this firmware, and clears them again before an upload rewrites the partition.

#include "assets/smartpanel/hires_fonts.h"

#include <cstring>

#include "assets/assets.h"
#include "core/log.h"
#include "oled_fonts_hires.h"

namespace assets
{
namespace
{

constexpr const char *kTag = "assets";

// Copies `name` into `first_bad` when it is still empty.
void note_bad(char (&first_bad)[asset_image::kNameBytes], const char *name)
{
  if (first_bad[0] == '\0')
  {
    std::strncpy(first_bad, name, sizeof first_bad - 1);
  }
}

} // namespace

// One size after the other; a size that is not registered keeps the low-res fallback of the canvas.
int register_hires_fonts(char (&first_bad)[asset_image::kNameBytes])
{
  int ready = 0;
  for (int size = 1; size <= kHiResFontSizes; ++size)
  {
    const char *name = smartpanel_oled::hires_font_asset(size);
    const std::uint8_t *data = nullptr;
    std::size_t bytes = 0;
    if (!find(name, data, bytes))
    {
      LOGE(kTag, "font %s missing or damaged: low-res text for size %d", name, size);
      note_bad(first_bad, name);
      continue;
    }
    if (!smartpanel_oled::set_hires_font_data(size, data, bytes))
    {
      LOGE(kTag, "font %s has %u B, firmware expects %u B: low-res text for size %d", name,
           static_cast<unsigned>(bytes), static_cast<unsigned>(smartpanel_oled::hires_font_data_size(size)), size);
      note_bad(first_bad, name);
      continue;
    }
    ++ready;
  }
  return ready;
}

// A null blob clears a size (always accepted by smartpanel_oled).
void clear_hires_fonts()
{
  for (int size = 1; size <= kHiResFontSizes; ++size)
  {
    smartpanel_oled::set_hires_font_data(size, nullptr, 0);
  }
}

} // namespace assets
